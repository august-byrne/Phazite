// SPDX-License-Identifier: AGPL-3.0-or-later
// The Devices view (src/ui/mixer/DevicesView.h; roadmap step 2.5), driven as the user would: the selected track's devices
// stacked in its column, the one clicked shown whole beside it (an editor for Phazite's own, a container's macros beside
// its device's, a plug-in's key knobs), which track it shows as the selection changes or a device's name is clicked in the
// mixer, the master's devices, and the track's modulators as chips whose editors pop out; and every built-in device whole
// in the dock at the default window size, without scrolling.
#include "AppScreen.h"
#include "EditorScreens.h"
#include "EnginePlayback.h"
#include "InstrumentFiles.h"
#include "TestClips.h"
#include "TestDeviceValues.h"
#include "TestEngine.h"
#include "TestPlugin.h"
#include "UiTestHelpers.h"
#include "devices/dynamics/Compressor.h"
#include "devices/sampler/Sampler.h"
#include "model/arrangement/PlaylistModel.h"
#include "model/arrangement/internal/Tracks.h"
#include "model/automation/AutomationModel.h"
#include "model/base/internal/Devices.h"
#include "model/base/internal/Schema.h"
#include "model/commands/CommandRegistry.h"
#include "model/commands/internal/Undo.h"
#include "model/devices/DeviceHandle.h"
#include "model/devices/internal/DeviceHandle.h"
#include "model/devices/internal/Parameters.h"
#include "model/mixer/ContainerModel.h"
#include "model/mixer/MixerModel.h"
#include "model/mixer/internal/Mixer.h"
#include "model/modulation/ModulationModel.h"
#include "model/project/ProjectContext.h"
#include "model/project/internal/Project.h"
#include "model/project/internal/ProjectContext.h"
#include "player/devices/PlayedDevice.h"
#include "ui/components/DisplayTicker.h"
#include "ui/components/ModulatorDrag.h"
#include "ui/components/PowerSwitch.h"
#include "ui/devices/CompressorEditor.h"
#include "ui/devices/DeviceEditorBase.h"
#include "ui/devices/DeviceLayout.h"
#include "ui/devices/DeviceMenus.h"
#include "ui/devices/DynamicsCurve.h"
#include "ui/devices/EqEditor.h"
#include "ui/devices/LevelHistoryView.h"
#include "ui/devices/ModulatorEditor.h"
#include "ui/devices/SidechainMenus.h"
#include "ui/devices/SynthEditor.h"
#include "ui/devices/TunerEditor.h"
#include "ui/input/CommandBridge.h"
#include "ui/input/LibraryDrag.h"
#include "ui/mixer/ChannelStrip.h"
#include "ui/mixer/ContainerEditor.h"
#include "ui/mixer/DevicesView.h"
#include "ui/mixer/MixerView.h"
#include "ui/mixer/ModulatorSlots.h"
#include "ui/mixer/StripParts.h"
#include "ui/playlist/TrackHeader.h"
#include "ui/theme/LookAndFeel.h"
#include "ui/theme/TrackHue.h"

#include <algorithm>
#include <functional>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace
{
using phazite::DeviceID;
using phazite::TrackID;

// Whether a font's height is one of the scale's four sizes (TextSize).
bool isTextStep (float height)
{
    namespace ui = phazite::ui;

    for (const auto step : { ui::TextSize::small, ui::TextSize::body, ui::TextSize::title, ui::TextSize::heading })
        if (juce::exactlyEqual (height, step))
            return true;

    return false;
}

// Whether a font's height is one the Tuner's dial draws its note or its octave at now, which grow with the dial in whole
// steps of the heading's size (TunerTint::noteSize at the least): those exactly, and only in the Tuner's editor.
bool isTunerNoteSize (const phazite::ui::DeviceEditorBase& editor, float height)
{
    const auto* tuner = dynamic_cast<const phazite::ui::TunerEditor*> (&editor);
    return tuner != nullptr && (juce::exactlyEqual (height, tuner->getNoteSize()) || juce::exactlyEqual (height, tuner->getOctaveSize()));
}

// The editors of a kind in a panel.
template <typename Editor>
int countEditors (juce::Component& panel)
{
    return phazite::test::findAll<Editor> (panel).size();
}

// A drag with the mouse, as the user makes one: pressed, moved in steps, and let go.
void drag (phazite::test::Mouse& mouse, juce::Point<int> from, juce::Point<int> to)
{
    mouse.press (from);

    for (int step = 1; step <= 4; ++step)
        mouse.dragTo (from + (to - from) * step / 4);

    mouse.release();
}

// The knobs that show in a component, by their titles.
juce::StringArray showingKnobs (juce::Component& component)
{
    juce::StringArray titles;

    for (auto* knob : phazite::test::findAll<phazite::ui::Knob> (component))
        if (knob->isShowing())
            titles.add (knob->getTitle());

    return titles;
}

// How many of a component's pixels, as it paints with what is in it, are the accent's colour at any opacity: a selected
// device's wash and outline in the Devices view's column, or its wash in a mixer strip.
int countAccentPixels (juce::Component& component)
{
    const auto accent = phazite::ui::getPalette (component).accent;
    juce::Image image (juce::Image::ARGB, component.getWidth(), component.getHeight(), true, juce::SoftwareImageType());

    {
        juce::Graphics g (image);
        component.paintEntireComponent (g, false);
    }

    auto count = 0;

    for (int y = 0; y < image.getHeight(); ++y)
        for (int x = 0; x < image.getWidth(); ++x)
            if (const auto pixel = image.getPixelAt (x, y); pixel.getAlpha() > 40
                                                            && std::abs (pixel.getRed() - accent.getRed())
                                                                       + std::abs (pixel.getGreen() - accent.getGreen())
                                                                       + std::abs (pixel.getBlue() - accent.getBlue())
                                                                   < 24)
                ++count;

    return count;
}

// A device's name in its panel's header (the panel has the same title, for screen readers).
juce::Component* findNameButton (juce::Component& panel, const juce::String& name)
{
    for (auto* button : phazite::test::findAll<juce::TextButton> (panel))
        if (button->getTitle() == name)
            return button;

    return nullptr;
}

// A container's chains, as the Devices view shows them beside the column with its macros, or nullptr.
phazite::ui::ContainerEditor* findChains (phazite::ui::DevicesView& view)
{
    auto* shown = view.getShownBody();
    return shown != nullptr ? phazite::test::findAll<phazite::ui::ContainerEditor> (*shown).getFirst() : nullptr;
}

// A click on a device's name in its chain's card, as the user makes one.
void clickDeviceInChains (phazite::ui::DevicesView& view, DeviceID device, const juce::String& name)
{
    auto* chains = findChains (view);
    REQUIRE (chains != nullptr);
    auto* line = chains->findDevice (device);
    REQUIRE (line != nullptr);
    auto* button = findNameButton (*line, name);
    REQUIRE (button != nullptr);
    phazite::test::Mouse mouse (*button);
    mouse.click (button->getLocalBounds().getCentre());
}

// A project context's devices' windows as the app shows them, while this lives, without any on the screen: which ones show.
struct ShownWindows final : phazite::DeviceWindowHost
{
    explicit ShownWindows (phazite::ProjectContext& c)
        : context (c)
    {
        phazite::setDeviceWindows (context, this);
    }

    ~ShownWindows() override { phazite::setDeviceWindows (context, nullptr); }

    void show (DeviceID id) override { open.insert (id); }
    bool isOpen (DeviceID id) const override { return open.contains (id); }
    void close (DeviceID id) override { open.erase (id); }

    phazite::ProjectContext& context;
    std::set<DeviceID> open;
};

// An open project with two tracks: A, with an EQ, a compressor and a plug-in, and B, with a reverb. "device.show" does
// what the app's does: it shows the selected device in the view.
struct Screen
{
    Screen()
    {
        phazite::ensureTracks (*song, 2);
        setSong (context, song.get());

        for (const auto* type : { "phaziteEq", "phaziteCompressor", "PhaziteTestEffect" })
            phazite::addEffect (context, track (0), find (type));

        phazite::addEffect (context, track (1), find ("phaziteReverb"));

        // (The plug-in loads in the background, as one added does: waited for.)
        REQUIRE (phazite::test::dispatchMessagesUntil (
            [this]
            {
                const auto slots = phazite::getEffects (context, track (0));
                return std::none_of (slots.begin(), slots.end(), [] (const phazite::DeviceSlot& slot) { return slot.loading; });
            }));

        registry.add ({ .id = "device.show",
                        .name = "Show Device",
                        .perform = [this]
                        {
                            if (const auto devices = context.getSongSelection().getDevices(); ! devices.empty())
                                view.showDevice (devices.front());
                        } });

        context.getSongSelection().selectOnly (track (0));
        song->getHistory().clear();
        phazite::test::dispatchPendingMessages();
    }

    ~Screen() { setSong (context, nullptr); }

    TrackID track (int index) const { return phazite::getTrackIDs (*song)[(size_t) index]; }

    phazite::DeviceType find (const char* type) const
    {
        for (const auto& each : phazite::getDeviceTypes (context))
            if (each.identity.identifier == juce::String (type))
                return each;

        FAIL ("no such device");
        return {};
    }

    std::vector<DeviceID> effects (int index) const
    {
        std::vector<DeviceID> ids;

        for (const auto& effect : phazite::getEffects (context, track (index)))
            ids.push_back (effect.id);

        return ids;
    }

    phazite::test::TestPlugin testPlugin; // before the song that holds one, and gone after it
    phazite::Song::Ptr song = phazite::createSong();
    phazite::ProjectContext context { phazite::test::getEngineContext() };
    phazite::CommandRegistry registry;
    phazite::ui::CommandBridge commands { registry };
    phazite::ui::DevicesView view { commands, context };
    phazite::test::TestWindow window { view, 1600, 380 };
};

// Every component in a view, each held so as to tell whether it is still there.
std::vector<juce::Component::SafePointer<juce::Component>> holdEverything (juce::Component& view)
{
    std::vector<juce::Component::SafePointer<juce::Component>> held;

    for (auto* each : phazite::test::findAll<juce::Component> (view))
        held.emplace_back (each);

    return held;
}

// How many components in a view weren't there when they were held: made since (one made where another went counts too).
int countMade (const std::vector<juce::Component::SafePointer<juce::Component>>& held, juce::Component& view)
{
    auto made = 0;

    for (auto* each : phazite::test::findAll<juce::Component> (view))
        if (std::none_of (held.begin(), held.end(), [each] (const auto& one) { return one.getComponent() == each; }))
            ++made;

    return made;
}
} // namespace

TEST_CASE ("The Devices tab stacks the selected track's effects in the column, as FL Studio's mixer slots; the one clicked shows beside it")
{
    Screen screen;
    auto& view = screen.view;
    REQUIRE (view.getChannel() == std::optional (screen.track (0)));

    const auto effects = screen.effects (0);
    REQUIRE (effects.size() == 3);
    auto* eq = view.findPanel (effects[0]);
    auto* compressor = view.findPanel (effects[1]);
    auto* plugin = view.findPanel (effects[2]);
    REQUIRE (eq != nullptr);
    REQUIRE (compressor != nullptr);
    REQUIRE (plugin != nullptr);

    // One under another as the sound goes, in the narrow column at the left; the rest of the view for the one that shows.
    CHECK (eq->getScreenY() < compressor->getScreenY());
    CHECK (compressor->getScreenY() < plugin->getScreenY());
    CHECK (eq->getScreenX() == plugin->getScreenX());
    CHECK (eq->getWidth() < 170);

    // The compressor, added last but the plug-in, shows beside the column, as wide as the rest of the view; a click on the
    // EQ's name shows the EQ in its place, and selects it.
    REQUIRE (view.isOpen (effects[1]));
    auto* body = view.getShownBody();
    REQUIRE (dynamic_cast<phazite::ui::CompressorEditor*> (body) != nullptr);
    CHECK (body->getScreenX() > eq->getScreenX() + eq->getWidth());
    CHECK (body->getWidth() > 1000);
    auto* eqName = findNameButton (*eq, "EQ");
    REQUIRE (eqName != nullptr);
    phazite::test::Mouse eqMouse (*eqName);
    eqMouse.click (eqName->getLocalBounds().getCentre());
    CHECK (view.isOpen (effects[0]));
    CHECK_FALSE (view.isOpen (effects[1]));
    CHECK (dynamic_cast<phazite::ui::EqEditor*> (view.getShownBody()) != nullptr);
    CHECK (screen.context.getSongSelection().getDevices() == std::vector { effects[0] });

    // Ctrl adds another to the selection, and shows nothing else.
    auto* compressorName = findNameButton (*compressor, "Compressor");
    REQUIRE (compressorName != nullptr);
    phazite::test::Mouse compressorMouse (*compressorName);
    compressorMouse.click (compressorName->getLocalBounds().getCentre(), juce::ModifierKeys::commandModifier);
    CHECK (screen.context.getSongSelection().getDevices() == std::vector { effects[0], effects[1] });
    CHECK (view.isOpen (effects[0]));

    // The one that shows has its window's button under its line: Phazite's own opens in a window, a plug-in its own.
    CHECK (phazite::test::findComponentWithTitle (*eq, "Open in a window") != nullptr);
    CHECK (phazite::test::findComponentWithTitle (*plugin, "Open its window") != nullptr);
    CHECK (phazite::test::findComponentWithTitle (*plugin, "Open in a window") == nullptr);
    const auto slots = phazite::getEffects (screen.context, screen.track (0));
    CHECK (slots[0].popsOut);
    CHECK_FALSE (slots[0].windowOpen);
    CHECK_FALSE (slots[2].popsOut);
    CHECK (phazite::test::findComponentWithTitle (view, "Choose instrument") == nullptr); // no notes to play

    // Turning one off by its green switch, as a track's mute switch looks.
    auto* power = phazite::test::findComponentWithTitle (*compressor, "On");
    REQUIRE (power != nullptr);
    CHECK (dynamic_cast<phazite::ui::PowerSwitch*> (power) != nullptr);
    phazite::test::Mouse powerMouse (*power);
    powerMouse.click (power->getLocalBounds().getCentre());
    CHECK_FALSE (phazite::getEffects (screen.context, screen.track (0))[1].isOn);
    CHECK (phazite::describeUndo (screen.song.get()).isNotEmpty());
    phazite::test::checkChildrenApart (*compressor);

    // Showing the plug-in shows its key knobs beside the column (the rest are in its window).
    view.showDevice (effects[2]);
    CHECK (view.isOpen (effects[2]));
    REQUIRE (view.getShownBody() != nullptr);
    CHECK_FALSE (showingKnobs (*view.getShownBody()).isEmpty()); // its mix is in its slot

    // An effect just added shows, the lines of the others kept.
    phazite::addEffect (screen.context, screen.track (0), screen.find ("phaziteDelay"));
    phazite::test::dispatchPendingMessages();
    const auto delay = phazite::getEffects (screen.context, screen.track (0)).back().id;
    CHECK (view.isOpen (delay));
    CHECK_FALSE (view.isOpen (effects[2]));
    CHECK (view.findPanel (effects[0]) == eq);

    // Removed, another device shows in its place, the first that isn't a plug-in: the dock isn't left empty.
    phazite::removeDevice (screen.context, delay);
    phazite::test::dispatchPendingMessages();
    CHECK (view.isOpen (effects[0]));
}

TEST_CASE ("A plug-in shown while it still loads shows its key knobs once it has loaded, in a container too")
{
    // They were made as it was shown, when it had none yet, and not again until another device had been shown.
    Screen screen;
    auto& view = screen.view;
    const auto showsKnobs = [&view] { return view.getShownBody() != nullptr && ! showingKnobs (*view.getShownBody()).isEmpty(); };
    phazite::addEffect (screen.context, screen.track (1), screen.find ("PhaziteTestEffect"));
    const auto plugin = phazite::getEffects (screen.context, screen.track (1)).back();
    REQUIRE (plugin.loading);
    view.showDevice (plugin.id);
    REQUIRE (view.isOpen (plugin.id));
    CHECK_FALSE (showsKnobs());
    CHECK (phazite::test::dispatchMessagesUntil (showsKnobs));

    // In a container, beside its macros.
    const auto container = phazite::groupIntoContainer (screen.context, { plugin.id });
    REQUIRE (container.isValid());
    REQUIRE (phazite::test::dispatchMessagesUntil ([&] { return view.findPanel (container) != nullptr; }));
    phazite::addEffectToContainer (screen.context, container, screen.find ("PhaziteTestEffect"));
    const auto inside = phazite::getContainerDevices (screen.context, container).back();
    REQUIRE (inside.id != plugin.id);
    REQUIRE (inside.loading);
    view.showDevice (inside.id);
    REQUIRE (view.isOpen (inside.id));
    CHECK_FALSE (showsKnobs());
    CHECK (phazite::test::dispatchMessagesUntil (showsKnobs));
}

TEST_CASE ("Effects Ctrl- or Shift-clicked are selected together and drawn so, in the column and in a mixer strip, to be grouped")
{
    // The owner (2026-11-08): grouping effects into a container starts with selecting them, which has to show.
    Screen screen;
    auto& view = screen.view;
    auto& selection = screen.context.getSongSelection();
    const auto effects = screen.effects (0);
    const auto slots = phazite::getEffects (screen.context, screen.track (0));
    REQUIRE (effects.size() == 3);

    // A click on an effect's name in the column, with keys held, as the user makes it; and how much of its line is drawn in
    // the accent's colour.
    const auto clickInColumn = [&] (size_t index, juce::ModifierKeys mods)
    {
        auto* name = findNameButton (*view.findPanel (effects[index]), slots[index].name);
        REQUIRE (name != nullptr);
        phazite::test::Mouse mouse (*name);
        mouse.click (name->getLocalBounds().getCentre(), mods);
        phazite::test::dispatchPendingMessages();
    };
    const auto litInColumn = [&] (size_t index) { return countAccentPixels (*view.findPanel (effects[index])); };
    const auto outlined = view.findPanel (effects[1])->getWidth(); // as many pixels as the outline's top edge: fewer than all of it

    // The EQ clicked alone: selected, and the others not; as they are then, unselected.
    clickInColumn (0, {});
    REQUIRE (selection.getDevices() == std::vector { effects[0] });
    const auto compressorUnselected = litInColumn (1), pluginUnselected = litInColumn (2);

    // Shift adds the compressor, Ctrl the plug-in: each outlined in the accent, the EQ still too.
    clickInColumn (1, juce::ModifierKeys::shiftModifier);
    CHECK (selection.getDevices() == std::vector { effects[0], effects[1] });
    CHECK (litInColumn (1) > compressorUnselected + outlined);
    CHECK (litInColumn (2) < pluginUnselected + outlined / 4); // (the pointer's wash shifts a knob's edges a little)
    clickInColumn (2, juce::ModifierKeys::commandModifier);
    CHECK (selection.getDevices() == std::vector { effects[0], effects[1], effects[2] });
    CHECK (litInColumn (2) > pluginUnselected + outlined);

    // Ctrl takes one out again, and its outline goes; the EQ's, taken out and put back, goes and comes back.
    clickInColumn (2, juce::ModifierKeys::commandModifier);
    CHECK (selection.getDevices() == std::vector { effects[0], effects[1] });
    CHECK (litInColumn (2) < pluginUnselected + outlined / 4);
    const auto eqSelected = litInColumn (0);
    clickInColumn (0, juce::ModifierKeys::commandModifier);
    CHECK (selection.getDevices() == std::vector { effects[1] });
    CHECK (litInColumn (0) < eqSelected - outlined);
    clickInColumn (0, juce::ModifierKeys::commandModifier);
    CHECK (litInColumn (0) > eqSelected - outlined / 4);

    // A plain click on the EQ, which shows already, selects it alone; the compressor, untouched, is asked to repaint, so that
    // the screen shows its outline go.
    screen.window.takeRepaintedArea();
    clickInColumn (0, {});
    CHECK (selection.getDevices() == std::vector { effects[0] });
    auto* compressorPanel = view.findPanel (effects[1]);
    CHECK (screen.window.takeRepaintedArea().containsRectangle (
        screen.window.getLocalArea (compressorPanel, compressorPanel->getLocalBounds())));
    CHECK (litInColumn (1) < compressorUnselected + outlined / 4);

    // In the track's mixer strip too: its slots washed in the accent while selected, Ctrl and Shift adding to the selection
    // there, which the column shows as well.
    phazite::ui::ChannelStrip strip { screen.commands, screen.context };
    phazite::test::TestWindow stripWindow { strip, phazite::ui::ChannelStrip::width, 700 };
    strip.setTrack (screen.track (0));
    phazite::test::dispatchPendingMessages();
    const auto slotInStrip = [&] (size_t index) -> juce::Component&
    {
        auto* name = phazite::test::findComponentWithTitle (strip, slots[index].name);
        REQUIRE (name != nullptr);
        REQUIRE (name->getParentComponent() != nullptr);
        return *name->getParentComponent();
    };
    const auto clickInStrip = [&] (size_t index, juce::ModifierKeys mods)
    {
        auto* name = phazite::test::findComponentWithTitle (slotInStrip (index), slots[index].name);
        phazite::test::Mouse mouse (*name);
        mouse.click (name->getLocalBounds().getCentre(), mods);
        phazite::test::dispatchPendingMessages();
    };

    // The EQ, selected from the column, washed there; Ctrl takes it out, and none is. The wash lies over the slot's button.
    std::vector<juce::Image> unselectedInStrip;
    const auto pictureOf = [&slotInStrip] (size_t index)
    { return slotInStrip (index).createComponentSnapshot (slotInStrip (index).getLocalBounds()); };
    const auto isWashed = [&pictureOf] (size_t index, const juce::Image& unselected)
    {
        const auto now = pictureOf (index);
        auto changed = 0;

        for (int y = 0; y < now.getHeight(); ++y)
            for (int x = 0; x < now.getWidth(); ++x)
                changed += now.getPixelAt (x, y) != unselected.getPixelAt (x, y) ? 1 : 0;

        return changed > now.getWidth() * now.getHeight() / 2;
    };
    const auto eqWhileSelected = pictureOf (0);
    clickInStrip (0, juce::ModifierKeys::commandModifier);
    REQUIRE (selection.getDevices().empty());

    for (size_t index = 0; index < effects.size(); ++index)
        unselectedInStrip.push_back (pictureOf (index));

    CHECK (isWashed (0, eqWhileSelected));

    // A plain click selects the compressor, Ctrl adds the EQ and Shift the plug-in: each washed, and outlined in the column.
    clickInStrip (1, {});
    clickInStrip (0, juce::ModifierKeys::commandModifier);
    clickInStrip (2, juce::ModifierKeys::shiftModifier);
    CHECK (selection.getDevices() == std::vector { effects[1], effects[0], effects[2] });

    for (size_t index = 0; index < effects.size(); ++index)
    {
        CAPTURE (index);
        CHECK (isWashed (index, unselectedInStrip[index]));
    }

    CHECK (litInColumn (2) > pluginUnselected + outlined);

    // And so selected, they group into one container, in their order.
    REQUIRE (phazite::canGroupIntoContainer (screen.context, selection.getDevices()));
    const auto container = phazite::groupIntoContainer (screen.context, selection.getDevices());
    REQUIRE (container.isValid());
    std::vector<DeviceID> inside;

    for (const auto& device : phazite::getContainerDevices (screen.context, container))
        inside.push_back (device.id);

    CHECK (inside == effects);
}

TEST_CASE ("An effect's slot has what every effect has along its line, its name, mix and switch; the one that shows, its Presets under it")
{
    // The owner (2026-11-06): stacked as FL Studio's mixer slots, in place of a row of cards that grew narrower as it grew.
    Screen screen;
    auto& view = screen.view;
    const auto effects = screen.effects (0);
    REQUIRE (effects.size() == 3);
    REQUIRE (view.isOpen (effects[1])); // the compressor, added last but the plug-in
    std::optional<int> switchesX;

    for (const auto& effect : effects)
    {
        auto* slot = view.findPanel (effect);
        REQUIRE (slot != nullptr);
        CAPTURE (slot->getTitle());

        // No editor, picture or key knob in the column: its mix alone.
        CHECK (countEditors<phazite::ui::EqEditor> (*slot) == 0);
        CHECK (countEditors<phazite::ui::CompressorEditor> (*slot) == 0);
        CHECK (showingKnobs (*slot) == juce::StringArray { "Mix" });

        // Along one line: the name, the mix, and the switch last, at the line's right end (the owner, 2026-12-21: at the
        // right end of every element), in one column down the list.
        auto* power = phazite::test::findComponentWithTitle (*slot, "On");
        auto* name = findNameButton (*slot, slot->getTitle());
        auto* mix = phazite::test::findComponentWithTitle (*slot, "Mix");
        REQUIRE (power != nullptr);
        REQUIRE (name != nullptr);
        REQUIRE (mix != nullptr);
        CHECK (name->getRight() <= mix->getX());
        CHECK (mix->getRight() <= power->getX());
        CHECK (power->getRight() >= slot->getWidth() - phazite::ui::Space::xs);
        CHECK (std::abs (power->getBounds().getCentreY() - name->getBounds().getCentreY()) <= 1);
        CHECK (power->getX() == switchesX.value_or (power->getX()));
        switchesX = power->getX();
        phazite::test::checkChildrenApart (*slot);

        // The keys' focus, and a screen reader, in the same order: the name, the mix, the switch.
        const auto order = juce::KeyboardFocusTraverser().getAllComponents (slot);
        const auto indexOf = [&order] (const juce::Component* component)
        { return (int) (std::find (order.begin(), order.end(), component) - order.begin()); };
        CHECK (indexOf (name) < indexOf (mix));
        CHECK (indexOf (mix) < indexOf (power));
        CHECK (indexOf (power) < (int) order.size());

        // Its Presets under its line, while it shows only.
        auto* presets = phazite::test::findComponentWithTitle (*slot, "Presets");
        REQUIRE (presets != nullptr);
        CHECK (presets->isVisible() == view.isOpen (effect));

        if (view.isOpen (effect))
            CHECK (presets->getY() >= name->getBottom());
    }

    // The compressor's sidechain isn't chosen under its line, which has its Presets and window's button alone: its editor has
    // its sidechain (the owner, 2026-11-10: a button here "takes up space and looks cluttered").
    auto* compressor = view.findPanel (effects[1]);
    CHECK (phazite::test::findComponentWithTitle (*compressor, "Sidechain") == nullptr);

    // In a column too narrow for its name, the name gives way, never the switch: the switch keeps its size at the line's right
    // end, the name ends before the mix.
    {
        auto* power = phazite::test::findComponentWithTitle (*compressor, "On");
        auto* name = findNameButton (*compressor, compressor->getTitle());
        auto* mix = phazite::test::findComponentWithTitle (*compressor, "Mix");
        REQUIRE (power != nullptr);
        REQUIRE (name != nullptr);
        REQUIRE (mix != nullptr);
        const auto wide = power->getBounds();
        compressor->setSize (wide.getWidth() * 3, compressor->getHeight());
        CHECK (power->getWidth() == wide.getWidth());
        CHECK (power->getHeight() == wide.getHeight());
        CHECK (power->getRight() == compressor->getWidth() - phazite::ui::Space::xs);
        CHECK (mix->getRight() <= power->getX());
        CHECK (name->getRight() <= mix->getX());
        CHECK (name->getWidth() > 0);
        CHECK (name->getWidth()
               < juce::GlyphArrangement::getStringWidthInt (juce::Font (juce::FontOptions (phazite::ui::TextSize::body)), "Compressor"));
    }
}

TEST_CASE ("A modulator dragged by its grip lights every knob it can modulate as the drag starts, until it is let go")
{
    Screen screen;
    auto& view = screen.view;
    juce::Component* group = phazite::test::findAll<phazite::ui::ModulatorSlots> (view).getFirst(); // under its heading
    REQUIRE (group != nullptr);
    const auto lfo = phazite::addModulator (screen.context, screen.track (0), phazite::ModulatorType::lfo);
    REQUIRE (phazite::test::dispatchMessagesUntil ([&] { return phazite::test::findComponentWithTitle (*group, "LFO 1") != nullptr; }));

    // Its grip carries a chip with its name, right of and below the pointer.
    auto* grip = dynamic_cast<phazite::ui::strip::ModulatorGrip*> (phazite::test::findComponentWithTitle (*group, "Drag to modulate"));
    REQUIRE (grip != nullptr);
    CHECK (grip->chipText == juce::String ("LFO 1"));
    const auto chip = grip->makeDragImage();
    CHECK (chip.getScaledBounds().getWidth() > 2.0 * phazite::ui::ModulatorDragTint::chipOffsetX);
    CHECK (chip.getScaledBounds().getHeight() > phazite::ui::ModulatorDragTint::chipHeight);

    // A knob of the other track's reverb, in a window of its own, as a device's window would show it.
    phazite::ui::Knob otherKnob { "Mix", 1.0 };
    phazite::ui::ParameterAttachment otherAttachment { otherKnob };
    otherAttachment.setParameter (phazite::getParameter (screen.context, { screen.effects (1)[0], "mix" }));
    phazite::test::TestWindow otherWindow { otherKnob, 64, 64 };

    const auto countLit = [&view]
    {
        const auto knobs = phazite::test::findAll<phazite::ui::Knob> (view);
        return std::count_if (knobs.begin(), knobs.end(), [] (const phazite::ui::Knob* knob) { return knob->isModulatorTarget(); });
    };

    // As the drag starts, as JUCE tells the container the grip is in: every knob of the track's devices that it can modulate
    // lights, before the pointer reaches one; the other track's doesn't.
    auto* slots = grip->findParentComponentOfClass<phazite::ui::ModulatorSlots>();
    REQUIRE (slots != nullptr);
    const juce::DragAndDropTarget::SourceDetails dragged { phazite::ui::makeModulatorDrag (lfo), grip, {} };
    slots->dragOperationStarted (dragged);
    CHECK (countLit() > 2);
    CHECK_FALSE (otherKnob.isModulatorTarget());

    // Let go: none.
    slots->dragOperationEnded (dragged);
    CHECK (countLit() == 0);

    // The other track's modulator lights the other knob, in its window, and none here.
    const auto otherLfo = phazite::addModulator (screen.context, screen.track (1), phazite::ModulatorType::lfo);
    phazite::ui::Knob::showModulatorTargets (otherLfo);
    CHECK (otherKnob.isModulatorTarget());
    CHECK (countLit() == 0);
    phazite::ui::Knob::showModulatorTargets ({});
    CHECK_FALSE (otherKnob.isModulatorTarget());
}

TEST_CASE ("An effect dragged by its name moves among its neighbours, up and down the column and the mixer's strips")
{
    Screen screen;
    auto& view = screen.view;
    const auto effects = screen.effects (0); // the EQ, the compressor, the plug-in
    REQUIRE (effects.size() == 3);

    // The EQ's name, dragged past the plug-in's slot: it goes last, as one undo step.
    auto* eq = view.findPanel (effects[0]);
    auto* plugin = view.findPanel (effects[2]);
    REQUIRE (eq != nullptr);
    REQUIRE (plugin != nullptr);
    auto* eqName = findNameButton (*eq, "EQ");
    REQUIRE (eqName != nullptr);
    phazite::test::Mouse mouse (*eqName);
    drag (mouse, eqName->getLocalBounds().getCentre(), eqName->getLocalPoint (plugin, juce::Point<int> (40, plugin->getHeight() - 2)));
    CHECK (phazite::test::dispatchMessagesUntil ([&] { return screen.effects (0) == std::vector { effects[1], effects[2], effects[0] }; }));
    CHECK (phazite::describeUndo (screen.song.get()) == juce::String ("Undo Move Device"));
    CHECK (screen.context.getSongSelection().getDevices().empty()); // a drag, not a click: nothing selected

    // A drop where it was moves nothing.
    eq = view.findPanel (effects[0]);
    REQUIRE (eq != nullptr);
    eqName = findNameButton (*eq, "EQ");
    REQUIRE (eqName != nullptr);
    phazite::test::Mouse again (*eqName);
    drag (again, eqName->getLocalBounds().getCentre(), eqName->getLocalBounds().getCentre().translated (0, 8));
    phazite::test::dispatchPendingMessages();
    CHECK (screen.effects (0) == std::vector { effects[1], effects[2], effects[0] });

    // In the mixer, up and down a strip's effects: the EQ back to the top.
    phazite::ui::MixerView mixer { screen.commands, screen.context };
    phazite::test::TestWindow mixerWindow { mixer, 600, 700 };
    phazite::test::dispatchPendingMessages();
    auto* strip = phazite::test::findAll<phazite::ui::ChannelStrip> (mixer)[0];
    auto* slots = phazite::test::findComponentWithTitle (*strip, "Effects");
    REQUIRE (slots != nullptr);
    auto* eqSlot = findNameButton (*slots, "EQ");
    auto* compressorSlot = findNameButton (*slots, "Compressor");
    REQUIRE (eqSlot != nullptr);
    REQUIRE (compressorSlot != nullptr);
    phazite::test::Mouse slotMouse (*eqSlot);
    drag (slotMouse, eqSlot->getLocalBounds().getCentre(), eqSlot->getLocalPoint (compressorSlot, juce::Point<int> (20, 2)));
    CHECK (phazite::test::dispatchMessagesUntil ([&] { return screen.effects (0) == effects; }));
}

TEST_CASE ("While devices' windows show, one of Phazite's own shows a word beside the column in its place, its button lit")
{
    Screen screen;
    auto& view = screen.view;
    const auto effects = screen.effects (0);
    REQUIRE (effects.size() == 3);
    view.setOpen (effects[0], true);
    REQUIRE (dynamic_cast<phazite::ui::EqEditor*> (view.getShownBody()) != nullptr);

    // The windows of the EQ and the plug-in, shown as the model asks for them (the app's would be real ones on the screen).
    ShownWindows windows { screen.context };
    phazite::showDeviceWindow (screen.context, effects[0]);
    phazite::showDeviceWindow (screen.context, effects[2]);
    REQUIRE (windows.open == std::set { effects[0], effects[2] });

    CHECK (phazite::isDeviceWindowOpen (screen.context, effects[2]));
    CHECK_FALSE (phazite::getEffects (screen.context, screen.track (0))[2].windowOpen); // a plug-in's says nothing of its slot

    // The slots made again as the track is selected again; the EQ still the one that shows.
    screen.context.getSongSelection().selectOnly (screen.track (1));
    phazite::test::dispatchPendingMessages();
    screen.context.getSongSelection().selectOnly (screen.track (0));
    phazite::test::dispatchPendingMessages();

    // One editor at a time: the window's, and a word in its place beside the column.
    auto* eq = view.findPanel (effects[0]);
    REQUIRE (eq != nullptr);
    CHECK (view.isOpen (effects[0]));
    CHECK (phazite::test::findAll<phazite::ui::EqEditor> (view).isEmpty());
    auto* word = dynamic_cast<juce::Label*> (view.getShownBody());
    REQUIRE (word != nullptr);
    CHECK (word->getText().contains ("window of its own"));
    auto* windowButton = dynamic_cast<juce::Button*> (phazite::test::findComponentWithTitle (*eq, "Open in a window"));
    REQUIRE (windowButton != nullptr);
    CHECK (windowButton->getToggleState());
}

TEST_CASE (
    "The column starts with the track's instrument, or a button that chooses one; clicked, its editor shows beside it as an effect's does")
{
    Screen screen;
    auto& view = screen.view;
    const auto effects = screen.effects (0);

    // Which of the buttons that choose an instrument shows, if any.
    const auto findInstrumentButton = [&view]() -> juce::TextButton*
    {
        for (auto* button : phazite::test::findAll<juce::TextButton> (view))
            if (button->isShowing() && (button->getButtonText() == "+ Instrument" || button->getButtonText() == "Choose instrument"))
                return button;

        return nullptr;
    };

    // Track A has none yet: a button that adds one, over its effects.
    auto* addInstrument = findInstrumentButton();
    REQUIRE (addInstrument != nullptr);
    REQUIRE (view.findPanel (effects[0]) != nullptr);
    CHECK (addInstrument->getScreenY() < view.findPanel (effects[0])->getScreenY());

    // With the synth: its line first in the column, over the effects, in the button's place. The device that showed still
    // shows (the compressor): the synth's Presets and window's button are under its line only once it shows.
    phazite::chooseInstrument (screen.context, screen.track (0), screen.find ("phaziteSynth"));
    phazite::test::dispatchPendingMessages();
    const auto instrument = phazite::getInstrument (screen.context, screen.track (0));
    REQUIRE (instrument.has_value());
    auto* panel = view.findPanel (instrument->id);
    REQUIRE (panel != nullptr);
    CHECK (findInstrumentButton() == nullptr);
    CHECK (panel->getWidth() < 170);
    CHECK (panel->getScreenY() < view.findPanel (effects[0])->getScreenY());
    CHECK (view.isOpen (effects[1]));
    auto* presets = phazite::test::findComponentWithTitle (*panel, "Presets");
    REQUIRE (presets != nullptr);
    CHECK_FALSE (presets->isShowing());

    // Its name where an effect's starts, and its icon where an effect's switch is, at the line's right end: drawn there, and
    // nothing left of the name.
    auto* name = findNameButton (*panel, "Synth");
    REQUIRE (name != nullptr);
    {
        auto* effectSlot = view.findPanel (effects[0]);
        auto* effectName = findNameButton (*effectSlot, effectSlot->getTitle());
        auto* effectSwitch = phazite::test::findComponentWithTitle (*effectSlot, "On");
        REQUIRE (effectName != nullptr);
        REQUIRE (effectSwitch != nullptr);
        CHECK (name->getX() == effectName->getX());
        CHECK (name->getRight() <= effectSwitch->getX());

        const auto picture = panel->createComponentSnapshot (panel->getLocalBounds());
        const auto inkIn = [&picture] (int left, int right)
        {
            auto count = 0;

            for (auto y = 0; y < picture.getHeight(); ++y)
                for (auto x = left; x < right; ++x)
                    count += picture.getPixelAt (x, y).getAlpha() > 0 ? 1 : 0;

            return count;
        };

        CHECK (inkIn (effectSwitch->getX(), effectSwitch->getRight()) > 0);
        CHECK (inkIn (0, name->getX()) == 0);
    }

    // A click on its name shows its editor alone beside the column, as wide as the rest of the view, and selects it.
    phazite::test::Mouse nameMouse (*name);
    nameMouse.click (name->getLocalBounds().getCentre());
    CHECK (view.isOpen (instrument->id));
    CHECK_FALSE (view.isOpen (effects[1]));
    CHECK (screen.context.getSongSelection().getDevices() == std::vector { instrument->id });
    CHECK (presets->isShowing());
    CHECK (phazite::test::findComponentWithTitle (*panel, "Open in a window") != nullptr);
    REQUIRE (dynamic_cast<phazite::ui::SynthEditor*> (view.getShownBody()) != nullptr);
    CHECK (view.getShownBody()->getWidth() > 1000);
    CHECK (view.findPanel (effects[0]) != nullptr); // the effects stay under it
    phazite::test::checkChildrenApart (*panel);

    // No switch of its own, and it stays on: the track's switch mutes it (the owner, 2026-11-01).
    CHECK (phazite::test::findComponentWithTitle (*panel, "On") == nullptr);
    phazite::setDeviceOn (screen.context, instrument->id, false);
    CHECK (phazite::getInstrument (screen.context, screen.track (0))->isOn);

    // A track on which no device was chosen yet shows its instrument, which its notes play: track B, given one.
    phazite::chooseInstrument (screen.context, screen.track (1), screen.find ("phaziteSynth"));
    screen.context.getSongSelection().selectOnly (screen.track (1));
    phazite::test::dispatchPendingMessages();
    REQUIRE (view.getChannel() == std::optional (screen.track (1)));
    CHECK (view.isOpen (phazite::getInstrument (screen.context, screen.track (1))->id));

    // The master holds no instrument: its column is its effects, with no button for one.
    phazite::addEffect (screen.context, {}, screen.find ("phaziteLimiter"));
    view.showDevice (phazite::getEffects (screen.context, {}).back().id);
    REQUIRE (view.getChannel() == std::optional (TrackID()));
    CHECK (findInstrumentButton() == nullptr);
}

TEST_CASE ("The Devices view draws no bar of its channel's colour, and its devices' lit switches read 3:1 on its column and "
           "their editor's header, in every look, dark and light")
{
    // Whose devices these are, the lower panel's tab row names (ui/shell/Panels.h: TrackTag), where a bar of the colour ran
    // down the column's left. Each switch that is on is its key lit in its colour (ui::getSwitchLitFill()), measured on its
    // own pixels (readLitLight()).
    phazite::ui::LookAndFeel lookAndFeel;
    Screen screen;
    screen.window.setLookAndFeel (&lookAndFeel);
    const juce::ScopeGuard noLook { [&screen] { screen.window.setLookAndFeel (nullptr); } };
    phazite::setTrackColours (screen.context, { screen.track (0) }, phazite::TrackColourKey::vermilion);
    screen.view.showDevice (screen.effects (0)[0]); // the EQ's editor beside the column, its parts' switches on
    phazite::test::dispatchPendingMessages();

    for (const auto theme : { phazite::ui::ThemeName::dark, phazite::ui::ThemeName::light, phazite::ui::ThemeName::porcelainDark,
                              phazite::ui::ThemeName::porcelainLight, phazite::ui::ThemeName::slateDark, phazite::ui::ThemeName::slateLight,
                              phazite::ui::ThemeName::highContrast })
    {
        CAPTURE (static_cast<int> (theme));
        lookAndFeel.setTheme (theme);
        screen.window.sendLookAndFeelChange();
        const auto hue = phazite::ui::getTrackHue (phazite::TrackColourKey::vermilion, theme);
        const auto image = screen.view.createComponentSnapshot (screen.view.getLocalBounds(), true, 1.0f);
        auto inColour = 0;

        for (int y = 0; y < image.getHeight(); ++y)
            for (int x = 0; x < phazite::ui::Space::s; ++x)
                if (image.getPixelAt (x, y) == hue)
                    ++inColour;

        CHECK (inColour == 0);
        auto lit = 0;

        for (auto* power : phazite::test::findAll<phazite::ui::PowerSwitch> (screen.view))
        {
            if (power->isShowing() && power->getToggleState())
            {
                const auto reading = phazite::test::readLitLight (screen.view, *power);
                CAPTURE (power->getTitle());
                CAPTURE (reading.readable);
                CHECK (reading.readable >= reading.needed);
                ++lit;
            }
        }

        CHECK (lit >= 3); // the column's effects, and the parts of the EQ's editor
    }
}

TEST_CASE ("The Devices view follows the selection, and a click on a device's name in the mixer shows it there")
{
    Screen screen;
    auto& view = screen.view;

    // Another track selected: its devices.
    screen.context.getSongSelection().selectOnly (screen.track (1));
    phazite::test::dispatchPendingMessages();
    CHECK (view.getChannel() == std::optional (screen.track (1)));
    CHECK (view.findPanel (screen.effects (1)[0]) != nullptr);
    CHECK (view.findPanel (screen.effects (0)[0]) == nullptr);

    // A device's name clicked in a strip of track A: the view shows A's devices, that one selected.
    phazite::ui::ChannelStrip strip { screen.commands, screen.context };
    phazite::test::TestWindow stripWindow { strip, phazite::ui::ChannelStrip::width, 900 };
    strip.setTrack (screen.track (0));
    auto* compressorName = phazite::test::findComponentWithTitle (strip, "Compressor");
    REQUIRE (compressorName != nullptr);
    phazite::test::Mouse mouse (*compressorName);
    mouse.click (compressorName->getLocalBounds().getCentre());
    CHECK (screen.context.getSongSelection().getDevices() == std::vector { screen.effects (0)[1] });
    CHECK (view.getChannel() == std::optional (screen.track (0)));
    CHECK (view.findPanel (screen.effects (0)[1]) != nullptr);

    // The master's devices, when one of them is chosen.
    phazite::addEffect (screen.context, {}, screen.find ("phaziteLimiter"));
    const auto limiter = phazite::getEffects (screen.context, {}).back().id;
    view.showDevice (limiter);
    CHECK (view.getChannel() == std::optional (TrackID()));
    CHECK (view.findPanel (limiter) != nullptr);
    CHECK (view.getDescription() == juce::String ("The master's devices"));

    // Without a project, nothing.
    setSong (screen.context, nullptr);
    phazite::test::dispatchPendingMessages();
    CHECK_FALSE (view.getChannel().has_value());
    CHECK (view.findPanel (limiter) == nullptr);
    setSong (screen.context, screen.song.get());
}

TEST_CASE ("A container is one line in the column; beside it, its macros and its chains with their devices, one of which clicked "
           "shows in their place under where it is")
{
    Screen screen;
    auto& view = screen.view;
    auto& context = screen.context;
    const auto effects = screen.effects (0);
    const auto container = phazite::groupIntoContainer (context, { effects[0], effects[1] });
    REQUIRE (container.isValid());
    REQUIRE (phazite::test::dispatchMessagesUntil ([&] { return view.findPanel (container) != nullptr; }));

    // In the column, the container alone (the owner, 2026-11-09: its devices under it there were clutter); grouped, it shows
    // beside the column: its eight macros, and its one chain with the EQ over the compressor.
    auto* panel = view.findPanel (container);
    CHECK (view.findPanel (effects[0]) == nullptr);
    CHECK (view.findPanel (effects[1]) == nullptr);
    CHECK (phazite::test::findComponentWithTitle (*panel, "Add effect") == nullptr);
    CHECK (view.isOpen (container));
    auto* frame = view.getShownBody();
    REQUIRE (frame != nullptr);
    CHECK (phazite::test::findComponentWithTitle (*frame, "Macro 1") != nullptr);
    CHECK (phazite::test::findComponentWithTitle (*frame, "Macro 8") != nullptr);
    phazite::test::checkChildrenApart (*frame);
    auto* chains = findChains (view);
    REQUIRE (chains != nullptr);
    auto* eqLine = chains->findDevice (effects[0]);
    auto* compressorLine = chains->findDevice (effects[1]);
    REQUIRE (eqLine != nullptr);
    REQUIRE (compressorLine != nullptr);
    CHECK (eqLine->isShowing());
    CHECK (eqLine->getScreenY() < compressorLine->getScreenY());
    CHECK (chains->findChain (phazite::getChainOf (context, effects[0]))->isParentOf (eqLine));

    // Renamed by typing: the container's name, over its macros.
    juce::Label* name = nullptr;

    for (auto* label : phazite::test::findAll<juce::Label> (*frame))
        if (label->getText() == "Container" && label->isEditableOnDoubleClick())
            name = label;

    REQUIRE (name != nullptr);
    name->setText ("Glue", juce::sendNotification);
    CHECK (phazite::describeUndo (screen.song.get()) == juce::String ("Undo Rename Container"));
    CHECK (phazite::getEffects (context, screen.track (0))[0].name == juce::String ("Glue"));
    phazite::test::dispatchPendingMessages();

    // The compressor's name clicked in its chain: selected, its editor in the chains' place beside the container's macros,
    // under where it is: the container, its chain and itself.
    clickDeviceInChains (view, effects[1], "Compressor");
    CHECK (view.isOpen (effects[1]));
    CHECK (view.isOpen (container));
    CHECK (context.getSongSelection().getDevices() == std::vector { effects[1] });
    auto* editor = dynamic_cast<phazite::ui::CompressorEditor*> (view.getShownBody());
    REQUIRE (editor != nullptr);
    auto* holder = editor->getParentComponent();
    REQUIRE (holder != nullptr);
    CHECK (findChains (view) == nullptr);
    CHECK (phazite::test::findComponentWithTitle (*holder, "Macro 1") != nullptr);
    auto* containerStep = dynamic_cast<juce::Button*> (phazite::test::findComponentWithTitle (*holder, "Back to Glue"));
    auto* chainStep = phazite::test::findComponentWithTitle (*holder, "Back to Chain 1");
    REQUIRE (containerStep != nullptr);
    REQUIRE (chainStep != nullptr);
    CHECK (containerStep->getButtonText() == juce::String ("Glue"));
    CHECK (containerStep->getScreenX() < chainStep->getScreenX());
    CHECK (chainStep->getBottom() <= editor->getY());
    CHECK (phazite::test::findComponentWithTitle (*holder, "Presets") != nullptr);
    phazite::test::checkChildrenApart (*holder);

    // The first macro, dropped on its makeup gain, modulates it.
    const auto macro = phazite::getContainerMacros (context, container)[0].id;
    // (The corner's grid is named "Output" too, by its first control: the knob is the one so titled.)
    phazite::ui::Knob* knob = nullptr;

    for (auto* found : phazite::test::findAll<phazite::ui::Knob> (*editor))
        if (found->getTitle() == "Output")
            knob = found;

    REQUIRE (knob != nullptr);
    juce::Component source;
    const juce::DragAndDropTarget::SourceDetails drop { phazite::ui::makeModulatorDrag (macro), &source, {} };
    REQUIRE (knob->isInterestedInDragSource (drop));
    knob->itemDropped (drop);
    CHECK (phazite::getModulations (context, macro).size() == 1);

    // The container's step leads back to its chains.
    phazite::test::Mouse stepMouse (*containerStep);
    stepMouse.click (containerStep->getLocalBounds().getCentre());
    CHECK (view.isOpen (container));
    CHECK_FALSE (view.isOpen (effects[1]));
    REQUIRE (findChains (view) != nullptr);
    CHECK (findChains (view)->findDevice (effects[1]) != nullptr);

    // A device added to it shows in its chain, and the chains stay, to go on laying them out.
    phazite::addEffectToContainer (context, container, screen.find ("phaziteReverb"));
    CHECK (phazite::test::dispatchMessagesUntil (
        [&]
        {
            const auto inside = phazite::getContainerDevices (context, container);
            return inside.size() == 3 && findChains (view) != nullptr && findChains (view)->findDevice (inside.back().id) != nullptr;
        }));
    CHECK (view.isOpen (container));
    CHECK_FALSE (view.isOpen (phazite::getContainerDevices (context, container).back().id));
}

TEST_CASE ("The effects' menu of a track whose notes have no instrument reads the devices that can be added once, for its "
           "instruments' submenu too")
{
    Screen screen;
    const auto track = screen.track (1);
    phazite::test::addMidiClip (*screen.song, track, { phazite::test::at (0.0), phazite::test::at (4.0) });
    REQUIRE (phazite::getChannel (screen.context, track)->needsInstrument);

    const auto before = phazite::countDeviceTypeReads();
    const auto menu = phazite::ui::makeEffectMenu (screen.context, track, screen.view);
    CHECK (phazite::countDeviceTypeReads() == before + 1);
    CHECK (phazite::test::findMenuItem (menu, { "Choose Instrument", screen.find ("phaziteSynth").name }) != nullptr);
    CHECK (phazite::test::findMenuItem (menu, { "Effects, Which Change the Sound", screen.find ("phaziteReverb").name }) != nullptr);
}

TEST_CASE ("The effects' menu offers an empty container first, which shows its one chain beside the column, with its own + Effect")
{
    Screen screen;
    auto& view = screen.view;
    auto* add = phazite::test::findComponentWithTitle (view, "Add effect"); // the track's: it has no container yet
    REQUIRE (add != nullptr);

    // First in the menu, before the effects, apart from them.
    const auto menu = phazite::ui::makeEffectMenu (screen.context, screen.track (0), *add);
    juce::PopupMenu::MenuItemIterator first (menu);
    REQUIRE (first.next());
    CHECK (first.getItem().text == juce::String ("Container"));
    REQUIRE (first.next());
    CHECK (first.getItem().isSeparator);

    // Chosen, it goes after the track's effects, empty, and shows: open, with its macros and its one chain beside the column
    // and a word on adding effects to it, which the chain's own + Effect does; nothing of it under its line in the column.
    REQUIRE (phazite::test::runMenuItem (menu, { "Container" }));
    CHECK (phazite::describeUndo (screen.song.get()) == juce::String ("Undo Add Container"));
    const auto effects = phazite::getEffects (screen.context, screen.track (0));
    REQUIRE (effects.size() == 4);
    REQUIRE (effects.back().isContainer);
    const auto container = effects.back().id;
    REQUIRE (phazite::test::dispatchMessagesUntil ([&] { return view.findPanel (container) != nullptr && view.isOpen (container); }));

    auto* frame = view.getShownBody();
    REQUIRE (frame != nullptr);
    CHECK (phazite::test::findComponentWithTitle (*frame, "Macro 1") != nullptr);
    const auto labels = phazite::test::findAll<juce::Label> (*frame);
    CHECK (std::any_of (labels.begin(), labels.end(), [] (juce::Label* label)
                        { return label->isShowing() && label->getText().contains ("+ Effect, in a chain, adds an effect to it"); }));
    auto* chain = phazite::test::findComponentWithTitle (*frame, "Chain 1");
    REQUIRE (chain != nullptr);
    auto* inside = phazite::test::findComponentWithTitle (*chain, "Add effect");
    REQUIRE (inside != nullptr);
    CHECK (inside->isShowing());
    CHECK (phazite::test::findComponentWithTitle (*view.findPanel (container), "Add effect") == nullptr);

    // An effect added there plays in it and shows in its chain.
    phazite::addEffectToContainer (screen.context, container, screen.find ("phaziteReverb"));
    CHECK (phazite::test::dispatchMessagesUntil (
        [&]
        {
            const auto devices = phazite::getContainerDevices (screen.context, container);
            return devices.size() == 1 && findChains (view) != nullptr && findChains (view)->findDevice (devices[0].id) != nullptr;
        }));
}

TEST_CASE ("The Devices view shows its track's modulators as chips, a macro with its knob; a chip pops its editor out over the window")
{
    Screen screen;
    auto& view = screen.view;
    juce::Component* group = phazite::test::findAll<phazite::ui::ModulatorSlots> (view).getFirst(); // under its heading
    REQUIRE (group != nullptr);
    CHECK (group->isShowing());
    auto* slots = dynamic_cast<phazite::ui::ModulatorSlots*> (group);
    REQUIRE (slots != nullptr);

    phazite::addModulator (screen.context, screen.track (0), phazite::ModulatorType::lfo);
    phazite::addModulator (screen.context, screen.track (0), phazite::ModulatorType::macro);
    REQUIRE (phazite::test::dispatchMessagesUntil ([&] { return phazite::test::findComponentWithTitle (*group, "LFO 1") != nullptr; }));
    CHECK (phazite::test::findComponentWithTitle (*group, "Macro 1") != nullptr);
    CHECK (phazite::test::findAll<phazite::ui::Knob> (*group).size() == 1); // the macro's
    CHECK (group->getWidth() < 170);                                        // a narrow column, the devices beside it
    phazite::test::checkChildrenApart (*group);

    // A click on the LFO's chip pops its editor out over the window, beside the chip, its chip lit; the devices keep their
    // room. A click on the chip again closes it. While an editor shows, nothing turns the message loop but a wait for what
    // takes the editor away (the chip's second click, its modulator removed, its adding undone): JUCE's call-out closes itself
    // at its timer's first tick, 200 ms after it opens by the clock, where the program isn't the foreground one, which a test
    // on a machine without a screen never is.
    auto* lfo = dynamic_cast<juce::Button*> (phazite::test::findComponentWithTitle (*group, "LFO 1"));
    REQUIRE (lfo != nullptr);
    auto* devicesPart = phazite::test::findComponentWithTitle (view, "Controls");
    REQUIRE (devicesPart != nullptr);
    const auto devicesBefore = devicesPart->getBounds();
    phazite::test::Mouse mouse (*lfo);
    mouse.click (lfo->getLocalBounds().getCentre());
    auto* editor = dynamic_cast<phazite::ui::ModulatorEditor*> (slots->getOpenEditor());
    REQUIRE (editor != nullptr);
    CHECK (editor->isShowing());
    CHECK (editor->findParentComponentOfClass<juce::CallOutBox>() != nullptr);
    CHECK (lfo->getToggleState());
    devicesPart = phazite::test::findComponentWithTitle (view, "Controls");
    REQUIRE (devicesPart != nullptr);
    CHECK (devicesPart->getBounds() == devicesBefore);
    juce::Thread::sleep (250); // a lower bound only: a call-out takes a click on what opened it only after a moment
    mouse.click (lfo->getLocalBounds().getCentre());
    CHECK (phazite::test::dispatchMessagesUntil ([&] { return slots->getOpenEditor() == nullptr; }));
    slots->updateValues(); // the view's timer does it
    CHECK_FALSE (lfo->getToggleState());

    // The LFO's On switch, in its editor, turns it off, to hear the sound without it; its chip goes faint. The macro has none.
    slots->openEditor (phazite::getModulators (screen.context, screen.track (0))[0].id);
    editor = dynamic_cast<phazite::ui::ModulatorEditor*> (slots->getOpenEditor());
    REQUIRE (editor != nullptr);
    auto* on = dynamic_cast<juce::Button*> (phazite::test::findComponentWithTitle (*editor, "On"));
    REQUIRE (on != nullptr);
    CHECK (on->getToggleState());
    phazite::test::Mouse onMouse (*on);
    onMouse.click (on->getLocalBounds().getCentre());
    CHECK_FALSE (phazite::isModulatorOn (screen.context, phazite::getModulators (screen.context, screen.track (0))[0].id));
    slots->updateValues();
    CHECK (lfo->getAlpha() < 1.0f);

    // Removing one takes its chip away, and its editor with it.
    phazite::removeModulator (screen.context, phazite::getModulators (screen.context, screen.track (0))[0].id);
    CHECK (phazite::test::dispatchMessagesUntil ([&] { return phazite::test::findComponentWithTitle (*group, "LFO 1") == nullptr; }));
    CHECK (phazite::test::dispatchMessagesUntil ([&] { return slots->getOpenEditor() == nullptr; }));
    phazite::test::checkChildrenApart (*group);

    // So does undoing a modulator's adding while its editor shows. A new modulator's editor opens as it is added.
    const auto random = phazite::addModulator (screen.context, screen.track (0), phazite::ModulatorType::random);
    REQUIRE (phazite::test::dispatchMessagesUntil ([&] { return phazite::test::findComponentWithTitle (*group, "Random 1") != nullptr; }));
    slots->openEditor (random);
    editor = dynamic_cast<phazite::ui::ModulatorEditor*> (slots->getOpenEditor());
    REQUIRE (editor != nullptr);
    CHECK (editor->getModulator() == random);
    phazite::undo (*screen.song);
    CHECK (phazite::test::dispatchMessagesUntil ([&] { return slots->getOpenEditor() == nullptr; }));
}

TEST_CASE (
    "A device's sidechain is chosen inside it: the column has no Sidechain button, the compressor's editor its key, the mixer slot a stripe")
{
    // The owner (2026-11-10): the button in the effect list "takes up space and looks cluttered, so it should be moved inside of
    // the effect".
    Screen screen;
    auto& view = screen.view;
    const auto effects = screen.effects (0);
    REQUIRE (effects.size() == 3);

    for (const auto& effect : effects)
    {
        auto* panel = view.findPanel (effect);
        REQUIRE (panel != nullptr);
        CAPTURE (panel->getTitle());
        CHECK (phazite::test::findComponentWithTitle (*panel, "Sidechain") == nullptr);
    }

    // The compressor shows beside the column, with its key's picker in its editor: none at first.
    REQUIRE (view.isOpen (effects[1]));
    const auto findPicker = [&view]
    {
        auto* editor = dynamic_cast<phazite::ui::CompressorEditor*> (view.getShownBody());
        REQUIRE (editor != nullptr);
        return editor->getKeyPicker();
    };

    REQUIRE (findPicker() != nullptr);
    CHECK (findPicker()->getTitle() == juce::String ("Sidechain"));
    CHECK (findPicker()->getButtonText() == juce::String ("None"));

    // Listening to the other track, as an undo or Duck Under would make it: the picker names it once the editor looks again,
    // and the compressor's slot in the mixer names it too, with a stripe of its colour down its left edge.
    phazite::setSidechainSource (screen.context, effects[1], screen.track (1));
    phazite::test::dispatchPendingMessages();
    juce::SharedResourcePointer<phazite::ui::DisplayTicker>()->tickNow();
    const auto other = phazite::getChannel (screen.context, screen.track (1));
    REQUIRE (other.has_value());
    REQUIRE (findPicker() != nullptr);
    CHECK (findPicker()->getButtonText() == other->name);

    for (const auto& effect : effects)
        CHECK (phazite::test::findComponentWithTitle (*view.findPanel (effect), "Sidechain") == nullptr);

    phazite::ui::ChannelStrip strip { screen.commands, screen.context };
    phazite::test::TestWindow stripWindow { strip, phazite::ui::ChannelStrip::width, 900 };
    strip.setTrack (screen.track (0));
    auto* name = dynamic_cast<juce::TextButton*> (findNameButton (strip, "Compressor"));
    REQUIRE (name != nullptr);
    CHECK (name->getTooltip().contains ("Listens to " + other->name));
    auto* slot = name->getParentComponent();
    REQUIRE (slot != nullptr);
    juce::Image picture (juce::Image::ARGB, slot->getWidth(), slot->getHeight(), true, juce::SoftwareImageType());
    {
        juce::Graphics g (picture);
        slot->paintOverChildren (g); // its own picture, over its button
    }

    CHECK (picture.getPixelAt (1, slot->getHeight() / 2) == phazite::ui::getTrackHue (other->colour, *slot));
}

TEST_CASE ("A mixer slot of a device that turns the sound down shows how far, beside its switch, as the sound plays")
{
    Screen screen;
    const auto effects = screen.effects (0);
    REQUIRE (effects.size() == 3);

    // Played by Phazite's engine, which the devices' readings come from.
    phazite::test::EnginePlayback playback;
    playback.play (0.05);
    phazite::ui::ChannelStrip strip { screen.commands, screen.context };
    phazite::test::TestWindow stripWindow { strip, phazite::ui::ChannelStrip::width, 900 };
    strip.setTrack (screen.track (0));

    // The compressor's slot has one, the EQ's and the plug-in's none.
    const auto meters = phazite::test::findAll<phazite::ui::ValueMeter> (strip);
    const auto isReduction = [] (const phazite::ui::ValueMeter* each) { return each->getTitle() == "Gain reduction"; };
    REQUIRE (std::count_if (meters.begin(), meters.end(), isReduction) == 1);
    auto* meter = *std::find_if (meters.begin(), meters.end(), isReduction);
    auto* compressorName = phazite::test::findComponentWithTitle (strip, "Compressor");
    REQUIRE (compressorName != nullptr);
    CHECK (meter->getParentComponent() == compressorName); // on the slot's button, which is the whole slot
    auto* compressorSwitch = phazite::test::findAll<phazite::ui::PowerSwitch> (*meter->getParentComponent()).getFirst();
    REQUIRE (compressorSwitch != nullptr);
    CHECK (meter->getRight() == compressorSwitch->getX()); // under its name, short of its switch, which keeps its neighbours' column
    phazite::test::checkChildrenApart (*meter->getParentComponent());

    // Nothing at first; then 12 dB over the compressor's threshold, at 4:1, settles 9 dB down, as the audio thread plays it.
    juce::SharedResourcePointer<phazite::ui::DisplayTicker> ticker;
    ticker->tickNow();
    CHECK (meter->getValue() == doctest::Approx (0.0f));

    auto* compressor = phazite::findProcessor<phazite::devices::Compressor> (phazite::getDeviceHandle (screen.context, effects[1]));
    REQUIRE (compressor != nullptr);
    compressor->prepare (48000.0, 24000);
    std::vector<float> values;

    for (const auto& parameter : phazite::devices::Compressor::info.parameters)
        values.push_back (parameter.defaultValue);

    juce::AudioBuffer<float> buffer (2, 24000);

    for (int i = 0; i < buffer.getNumSamples(); ++i)
        for (int channel = 0; channel < 2; ++channel)
            buffer.setSample (channel, i, (i % 2 == 0 ? 1.0f : -1.0f) * juce::Decibels::decibelsToGain (-6.0f));

    float* channels[] = { buffer.getWritePointer (0), buffer.getWritePointer (1) };
    phazite::devices::ProcessContext block;
    block.channels = channels;
    block.numChannels = 2;
    block.numSamples = buffer.getNumSamples();
    block.parameters = values;
    const phazite::test::HeldClock clock; // the reading falls by it from the block on, and a busy machine ticks late
    compressor->process (block);
    ticker->tickNow();
    CHECK (meter->getValue() == doctest::Approx (9.0f).epsilon (0.05));
}

TEST_CASE ("The shown device's Presets button asks for its presets; the other slots show none, nor has a container one")
{
    Screen screen;
    auto& view = screen.view;
    const auto effects = screen.effects (0);
    REQUIRE (effects.size() == 3);

    std::vector<std::pair<DeviceID, juce::String>> asked;
    view.onShowPresets = [&asked] (DeviceID device, const juce::String& name, juce::Component&) { asked.emplace_back (device, name); };

    // The compressor shows: the EQ's slot has no Presets button showing; shown, it does, under its line.
    auto* eq = view.findPanel (effects[0]);
    REQUIRE (eq != nullptr);
    auto* hidden = phazite::test::findComponentWithTitle (*eq, "Presets");
    CHECK ((hidden == nullptr || ! hidden->isShowing()));

    view.setOpen (effects[0], true);
    eq = view.findPanel (effects[0]);
    REQUIRE (eq != nullptr);
    auto* presets = phazite::test::findComponentWithTitle (*eq, "Presets");
    REQUIRE (presets != nullptr);
    CHECK (presets->isShowing());
    CHECK (presets->getY() >= findNameButton (*eq, "EQ")->getBottom());
    phazite::test::Mouse mouse (*presets);
    mouse.click (presets->getLocalBounds().getCentre());
    REQUIRE (asked.size() == 1);
    CHECK (asked[0].first == effects[0]);
    CHECK (asked[0].second == juce::String ("EQ"));
    phazite::test::checkChildrenApart (*eq);

    // A container's presets load as new containers, from the browser: its slot has no Presets button.
    const auto container = phazite::groupIntoContainer (screen.context, { effects[1] });
    REQUIRE (phazite::test::dispatchMessagesUntil ([&] { return view.findPanel (container) != nullptr; }));
    view.setOpen (container, true);
    auto* containerSlot = view.findPanel (container);
    REQUIRE (containerSlot != nullptr);

    for (auto* child : containerSlot->getChildren())
        CHECK (child->getTitle() != juce::String ("Presets"));
}

TEST_CASE ("On a machine without a screen, as Linux CI is, a test mouse letting go gives JUCE a display for that moment only")
{
    // The image of a drag let go fades out by a copy of itself, which JUCE's animator scales for the display it is on; with
    // no display (Linux CI's) it read nothing, and every drag in the tests crashed as it was let go (2026-11-01). A display
    // kept for good would make the machine look as if it had a screen (Desktop::isHeadless()) to what asks later, such as
    // code that turns the screen saver off, which without a screen crashes.
    auto& displays = const_cast<juce::Displays&> (juce::Desktop::getInstance().getDisplays());
    displays.displays.clear();

    {
        Screen screen;
        CHECK (juce::Desktop::getInstance().isHeadless());
        const auto effects = screen.effects (0);
        REQUIRE (effects.size() == 3);
        auto* eq = screen.view.findPanel (effects[0]);
        auto* plugin = screen.view.findPanel (effects[2]);
        REQUIRE (eq != nullptr);
        REQUIRE (plugin != nullptr);
        auto* eqName = findNameButton (*eq, "EQ");
        REQUIRE (eqName != nullptr);
        phazite::test::Mouse mouse (*eqName);
        drag (mouse, eqName->getLocalBounds().getCentre(), eqName->getLocalPoint (plugin, juce::Point<int> (40, plugin->getHeight() - 2)));
        CHECK (phazite::test::dispatchMessagesUntil ([&]
                                                     { return screen.effects (0) == std::vector { effects[1], effects[2], effects[0] }; }));
        CHECK (juce::Desktop::getInstance().isHeadless()); // as it was: none since the drag ended
    }

    displays.refresh(); // the machine's own again, if it has any
}

TEST_CASE ("At the default window size, every built-in instrument and effect shows whole in the dock, without scrolling")
{
    // The whole window at its default size, its panels at theirs, the dock under the playlist, in the app's look (its fonts set
    // the buttons' widths); a track with nothing on it.
    phazite::ui::LookAndFeel lookAndFeel;
    juce::LookAndFeel::setDefaultLookAndFeel (&lookAndFeel);
    const juce::ScopeGuard noLook { [] { juce::LookAndFeel::setDefaultLookAndFeel (nullptr); } };
    phazite::test::AppScreen screen;
    screen.session.openAtStartup();
    phazite::test::dispatchPendingMessages();
    REQUIRE (screen.registry.invoke ("track.add"));
    auto& context = screen.session.getContext();
    const auto track = phazite::getTrackIDs (*phazite::findSong (context)).back();
    context.getSongSelection().selectOnly (track);
    phazite::test::dispatchPendingMessages();

    const auto findType = [&context] (const char* id)
    {
        for (const auto& type : phazite::getDeviceTypes (context))
            if (type.identity.identifier == juce::String (id))
                return type;

        FAIL ("no " << id);
        return phazite::DeviceType {};
    };

    // What a third of the dock still cuts of an editor (known bug 282: a device's editor cuts controls at a third of the
    // dock), on every page and under every tab, by the controls' titles (a control's name or value by its words, quoted:
    // findCutControls()), by its type and, for one with modes, its mode's tab's name; every other editor and mode cuts nothing
    // there.
    // clang-format off
    const std::map<std::string, juce::String> cutAtAThird {
        { "phaziteCompressor Compress", "\"0.00 ms\", \"Look-Ahead\", Look-Ahead" },
        { "phaziteCompressor Duck", "\"120 ms\", \"0%\"" },
    };
    // clang-format on
    std::map<std::string, juce::StringArray> cutThere;

    // The names cut short at the default dock's width, on every page and under every tab (findCutWords()), by the editor's key
    // as above: none, as a column narrows its widest cells first and draws a name squeezed only as a last resort
    // (tests/DeviceFrameTests.cpp checks that too, by what the controls draw).
    std::map<std::string, juce::StringArray> cutWords;

    // The labels of the graphs showing in an editor that meet one another or reach past their graph's edge, by their words:
    // the dynamics curves' (the Compressor's, the Multiband's), which always show their axes' names and a number, the
    // dynamics histories' (the Compressor's, the Limiter's: a line's reading and the dips' numbers), and the EQ's
    // (graph::placeAxisLabels() lets a number give way). Each must show something; at the default dock the EQ names both its
    // axes, "Hz" and "dB", and numbers 0, 1k and its gains of ±12 dB (tests/GraphAxesTests.cpp checks every such graph).
    const auto findMeetingLabels = [] (juce::Component& editor, bool atDefault)
    {
        juce::StringArray meeting;
        const auto check = [&meeting] (const std::vector<phazite::ui::graph::PlacedText>& labels, juce::Rectangle<float> within)
        {
            for (size_t i = 0; i < labels.size(); ++i)
            {
                if (! within.contains (labels[i].box))
                    meeting.add (labels[i].text.quoted() + " past the edge");

                for (auto j = i + 1; j < labels.size(); ++j)
                    if (labels[i].box.intersects (labels[j].box))
                        meeting.add (labels[i].text.quoted() + " on " + labels[j].text.quoted());
            }
        };

        for (auto* curve : phazite::test::findAll<phazite::ui::DynamicsCurve> (editor))
        {
            if (! curve->isShowing())
                continue;

            const auto labels = curve->getLabels();
            CHECK (labels.size() >= 3);
            check (labels, curve->getLocalBounds().toFloat());
        }

        for (auto* history : phazite::test::findAll<phazite::ui::LevelHistoryView> (editor))
            if (history->isShowing())
                check (history->getLabels(), history->getLocalBounds().toFloat());

        for (auto* eq : phazite::test::findAll<phazite::ui::EqEditor> (editor))
        {
            if (! eq->getGraph().isShowing())
                continue;

            const auto labels = eq->getGraphLabels();
            CHECK_FALSE (labels.empty());
            check (labels, eq->getGraph().getLocalBounds().toFloat());

            if (! atDefault)
                continue;

            juce::StringArray texts;

            for (const auto& label : labels)
                texts.add (label.text);

            CAPTURE (texts.joinIntoString (" "));

            for (const auto* mustShow : { "Hz", "dB", "0", "100", "1k", "10k", "+12", "-12" })
            {
                CAPTURE (std::string (mustShow));
                CHECK (texts.contains (mustShow));
            }
        }

        return meeting;
    };

    // The device that shows beside the column shows whole: no scroll bar up and down, nothing cut off at its side; every
    // control of its editor whole, on every page and under every tab, there at the default dock's width, and at a third of it
    // but for what cutAtAThird lists.
    const auto checkWhole = [&screen, &cutThere, &cutWords, &findMeetingLabels] (const char* type)
    {
        CAPTURE (std::string (type));
        phazite::test::dispatchPendingMessages();
        auto* view = phazite::test::findAll<phazite::ui::DevicesView> (screen.shell).getFirst();
        REQUIRE (view != nullptr);
        auto shown = 0;

        for (auto* port : phazite::test::findAll<juce::Viewport> (*view))
        {
            if (port->getTitle() != "Controls" || ! port->isShowing() || port->getViewedComponent() == nullptr)
                continue;

            CHECK (port->getViewedComponent()->getHeight() <= port->getHeight());
            CHECK (port->getViewedComponent()->getWidth() <= port->getWidth());
            CHECK_FALSE (port->getVerticalScrollBar().isVisible());
            ++shown;

            for (auto* editor : phazite::test::findAll<phazite::ui::DeviceEditorBase> (*port->getViewedComponent()))
            {
                if (! editor->isShowing())
                    continue;

                // Each of its modes' layouts, for one with modes (setModes()), each shown by its tab in turn, as a click
                // shows it, then the mode it showed again.
                auto* modes = editor->getModeTabs();
                const auto modeShown = editor->getShownMode();

                const auto showMode = [editor, modes] (int mode)
                {
                    auto& tab = modes->getTab (mode);
                    REQUIRE (tab.onClick != nullptr);
                    tab.onClick();
                    phazite::test::dispatchPendingMessages();
                    REQUIRE (editor->getShownMode() == mode);
                };

                for (int mode = 0; mode < (modes != nullptr ? modes->getNumTabs() : 1); ++mode)
                {
                    if (modes != nullptr)
                        showMode (mode);

                    const auto key = modes != nullptr ? type + std::string (" ") + modes->getTab (mode).getButtonText().toStdString()
                                                      : std::string (type);
                    CAPTURE (key);
                    const auto size = editor->getBounds();
                    CHECK (phazite::test::findCutOnEveryPage (*editor, editor->getLayout()).joinIntoString (", ") == juce::String());
                    CHECK (findMeetingLabels (*editor, true).joinIntoString (", ") == juce::String());

                    // No label's words cut short (a knob's name, "Look-Ahead"), and every letter in a size of the scale (a
                    // list's, a menu button's, the FM's boxes' numbers, a pad's name), or the Tuner's note's own, on every
                    // page and under every tab.
                    phazite::test::forEveryPage (editor->getLayout(),
                                                 [editor, &cutWords, &key]
                                                 {
                                                     cutWords[key].addArray (phazite::test::findCutWords (*editor));
                                                     const auto heights = phazite::test::findFontHeights (*editor);
                                                     CHECK_FALSE (heights.empty()); // letters seen (JUCE workaround T13)

                                                     for (const auto height : heights)
                                                     {
                                                         CAPTURE (height);
                                                         CHECK ((isTextStep (height) || isTunerNoteSize (*editor, height)));
                                                     }
                                                 });

                    editor->setSize (size.getWidth() / 3, size.getHeight());
                    CHECK (findMeetingLabels (*editor, false).joinIntoString (", ") == juce::String());
                    cutThere[key].addArray (phazite::test::findCutOnEveryPage (*editor, editor->getLayout()));
                    cutThere[key].removeDuplicates (false);
                    editor->setBounds (size);
                }

                if (modes != nullptr)
                    showMode (modeShown);
            }
        }

        CHECK (shown == 1);
    };

    // Each of Phazite's own instruments, and each of its effects alone in the chain, showing beside the column: every one
    // getOwnDevices() lists, so that a new one is checked too.
    std::vector<std::string> instruments, effectTypes;

    for (const auto* info : phazite::getOwnDevices())
        (info->kind == phazite::devices::DeviceKind::instrument ? instruments : effectTypes).emplace_back (info->typeID);

    REQUIRE_FALSE (instruments.empty());
    REQUIRE_FALSE (effectTypes.empty());
    phazite::chooseInstrument (context, track, findType (instruments.front().c_str()));
    REQUIRE (screen.registry.invoke ("view.devices"));

    for (const auto& type : instruments)
    {
        phazite::chooseInstrument (context, track, findType (type.c_str()));
        checkWhole (type.c_str());
    }

    for (const auto& type : effectTypes)
    {
        phazite::addEffect (context, track, findType (type.c_str()));
        phazite::test::dispatchPendingMessages();
        const auto effects = phazite::getEffects (context, track);
        REQUIRE_FALSE (effects.empty());
        auto* view = phazite::test::findAll<phazite::ui::DevicesView> (screen.shell).getFirst();
        REQUIRE (view != nullptr);
        view->setOpen (effects.back().id, true);
        checkWhole (type.c_str());

        // A device with modes, each mode's page (Motion's Chorus, Flanger and Phaser; the Compressor's Compress and Duck).
        const auto* info = phazite::findOwnDevice (type);
        REQUIRE (info != nullptr);

        if (const auto mode = phazite::devices::findParameter (*info, "mode"); mode >= 0)
        {
            const auto& choices = info->parameters[(size_t) mode];

            for (auto choice = choices.minimum; choice <= choices.maximum; choice += 1.0f)
            {
                CAPTURE (choice);
                phazite::test::setValueAsControl (*phazite::findSong (context), phazite::ParameterRef { effects.back().id, "mode" },
                                                  choice);
                juce::SharedResourcePointer<phazite::ui::DisplayTicker>()->tickNow();
                checkWhole (type.c_str());
            }
        }

        phazite::removeDevice (context, effects.back().id);
    }

    // A container of three chains of two effects each, as a multiband or parallel chain has them: its macros and its chains
    // whole beside the column (the chains scroll sideways, within it, where they are wider).
    const auto container = phazite::addContainer (context, track);
    REQUIRE (container.isValid());

    while (phazite::getChains (context, container).size() < 3)
        phazite::addChain (context, container);

    for (const auto& chain : phazite::getChains (context, container))
        for (const auto* type : { "phaziteEq", "phaziteCompressor" })
            phazite::addEffectToChain (context, chain.id, findType (type));

    auto* view = phazite::test::findAll<phazite::ui::DevicesView> (screen.shell).getFirst();
    REQUIRE (view != nullptr);
    view->setOpen (container, true);
    checkWhole ("container");

    // Nothing cut that isn't listed for its editor and mode (fonts measure a little differently from one system to another, so
    // one may cut fewer there), every other editor and mode cutting nothing; each listed one looked at.
    const auto checkWithin = [] (const std::map<std::string, juce::StringArray>& seen, const std::map<std::string, juce::String>& listedFor)
    {
        for (const auto& [type, cut] : seen)
        {
            CAPTURE (type);
            const auto listed = listedFor.find (type);
            juce::StringArray allowed;

            if (listed != listedFor.end())
                allowed.addTokens (listed->second, ",", "\"");

            allowed.trim();

            for (const auto& name : cut)
            {
                CAPTURE (name);
                CHECK (allowed.contains (name));
            }
        }

        for (const auto& listed : listedFor)
        {
            CAPTURE (listed.first);
            CHECK (seen.count (listed.first) == 1);
        }
    };

    for (auto& entry : cutWords)
        entry.second.removeDuplicates (false);

    checkWithin (cutThere, cutAtAThird);
    checkWithin (cutWords, {});
}

TEST_CASE ("Beside a container, its chains side by side, each a card with its switch, its knobs, its devices and its own + Effect")
{
    Screen screen;
    auto& view = screen.view;
    auto& context = screen.context;
    const auto effects = screen.effects (0);
    const auto container = phazite::groupIntoContainer (context, { effects[0] });
    REQUIRE (container.isValid());
    REQUIRE (phazite::test::dispatchMessagesUntil ([&] { return view.findPanel (container) != nullptr && view.isOpen (container); }));

    // One chain, with + Chain after it; nothing of them in the column.
    CHECK (phazite::test::findComponentWithTitle (*view.findPanel (container), "Chain 1") == nullptr);
    auto* frame = view.getShownBody();
    REQUIRE (frame != nullptr);
    CHECK (phazite::test::findComponentWithTitle (*frame, "Chain 1") != nullptr);
    CHECK (phazite::test::findComponentWithTitle (*frame, "Chain 2") == nullptr);
    auto* addChain = dynamic_cast<juce::Button*> (phazite::test::findComponentWithTitle (*frame, "Add chain"));
    REQUIRE (addChain != nullptr);
    CHECK (addChain->isShowing());

    // Another chain: beside the first, with its own + Effect.
    phazite::test::Mouse addMouse (*addChain);
    addMouse.click (addChain->getLocalBounds().getCentre());
    CHECK (phazite::describeUndo (screen.song.get()) == juce::String ("Undo Add Chain"));
    REQUIRE (phazite::test::dispatchMessagesUntil (
        [&]
        {
            auto* shown = view.getShownBody();
            return shown != nullptr && phazite::test::findComponentWithTitle (*shown, "Chain 2") != nullptr;
        }));
    frame = view.getShownBody();
    auto* firstCard = phazite::test::findComponentWithTitle (*frame, "Chain 1");
    auto* secondCard = phazite::test::findComponentWithTitle (*frame, "Chain 2");
    REQUIRE (firstCard != nullptr);
    REQUIRE (secondCard != nullptr);
    CHECK (firstCard->getRight() < secondCard->getX());
    CHECK (firstCard->getY() == secondCard->getY());
    CHECK (firstCard->getHeight() == secondCard->getHeight());
    REQUIRE (findChains (view) != nullptr);
    auto* firstEq = findChains (view)->findDevice (effects[0]);
    REQUIRE (firstEq != nullptr);
    CHECK (firstEq->getParentComponent() == firstCard);
    auto adds = 0;

    for (auto* button : phazite::test::findAll<juce::TextButton> (*frame))
        if (button->getTitle() == "Add effect" && button->isShowing())
            ++adds;

    CHECK (adds == 2);
    CHECK (showingKnobs (*secondCard).contains ("Volume"));
    CHECK (showingKnobs (*secondCard).contains ("Pan"));
    CHECK_FALSE (showingKnobs (*secondCard).contains ("Crossover"));
    phazite::test::checkChildrenApart (*secondCard);

    // Its switch mutes the chain at a click, and solos it at a right-click; neither is an undo step.
    const auto second = phazite::getChains (context, container)[1].id;
    auto* power = phazite::test::findAll<phazite::ui::ChainSwitch> (*secondCard).getFirst();
    REQUIRE (power != nullptr);
    phazite::test::Mouse powerMouse (*power);
    powerMouse.click (power->getLocalBounds().getCentre());
    CHECK (phazite::getChain (context, second)->muted);
    powerMouse.click (power->getLocalBounds().getCentre(), juce::ModifierKeys::rightButtonModifier);
    CHECK (phazite::getChain (context, second)->soloed);
    CHECK (phazite::describeUndo (screen.song.get()) == juce::String ("Undo Add Chain"));

    // Split into bands, the second chain's card has its crossover, and both say what part of the sound they play.
    auto* split = dynamic_cast<juce::ComboBox*> (phazite::test::findComponentWithTitle (*frame, "Split"));
    REQUIRE (split != nullptr);
    split->setSelectedId ((int) phazite::ContainerSplit::bands + 1, juce::sendNotificationSync);
    CHECK (phazite::getContainerSplit (context, container) == phazite::ContainerSplit::bands);
    REQUIRE (phazite::test::dispatchMessagesUntil (
        [&]
        {
            auto* shown = view.getShownBody();
            auto* card = shown != nullptr ? phazite::test::findComponentWithTitle (*shown, "Chain 2") : nullptr;
            return card != nullptr && showingKnobs (*card).contains ("Crossover");
        }));
    secondCard = phazite::test::findComponentWithTitle (*view.getShownBody(), "Chain 2");
    REQUIRE (secondCard != nullptr);
    const auto texts = phazite::test::findAll<juce::Label> (*secondCard);
    CHECK (std::any_of (texts.begin(), texts.end(),
                        [] (juce::Label* label) { return label->isShowing() && label->getText().startsWith ("Above"); }));

    // The chain's step, from a device of it, shows its card.
    view.setOpen (effects[0], true);
    REQUIRE (view.getShownBody() != nullptr);
    REQUIRE (view.getShownBody()->getParentComponent() != nullptr);
    auto* step = phazite::test::findComponentWithTitle (*view.getShownBody()->getParentComponent(), "Back to Chain 1");
    REQUIRE (step != nullptr);
    phazite::test::Mouse stepMouse (*step);
    stepMouse.click (step->getLocalBounds().getCentre());
    CHECK (view.isOpen (container));
    REQUIRE (findChains (view) != nullptr);
    const auto chains = phazite::getChains (context, container);
    REQUIRE (! chains.empty());
    auto* firstChain = findChains (view)->findChain (chains[0].id);
    REQUIRE (firstChain != nullptr);
    CHECK (firstChain->isShowing());
}

TEST_CASE ("An effect dragged by its name onto another chain of its container moves there")
{
    Screen screen;
    auto& view = screen.view;
    auto& context = screen.context;
    const auto effects = screen.effects (0);
    const auto container = phazite::groupIntoContainer (context, { effects[0], effects[1] });
    const auto second = phazite::addChain (context, container);
    REQUIRE (phazite::test::dispatchMessagesUntil (
        [&]
        {
            auto* chains = findChains (view);
            return chains != nullptr && chains->findChain (second) != nullptr;
        }));

    // The second chain's card, which has no devices: the compressor's name dropped on it goes there.
    auto* target = dynamic_cast<juce::DragAndDropTarget*> (findChains (view)->findChain (second));
    REQUIRE (target != nullptr);
    juce::Component source;
    const juce::DragAndDropTarget::SourceDetails dropped { phazite::ui::describeEffectDrag (effects[1]), &source, { 4, 4 } };
    REQUIRE (target->isInterestedInDragSource (dropped));
    target->itemDropped (dropped);
    CHECK (phazite::describeUndo (screen.song.get()) == juce::String ("Undo Move Device"));
    CHECK (phazite::getChainOf (context, effects[1]) == second);

    // An effect of the channel isn't the container's: its chains don't take it.
    const juce::DragAndDropTarget::SourceDetails outside { phazite::ui::describeEffectDrag (effects[2]), &source, { 4, 4 } };
    CHECK_FALSE (target->isInterestedInDragSource (outside));

    // Dragged with the mouse, back before the EQ in the first chain.
    REQUIRE (phazite::test::dispatchMessagesUntil (
        [&] { return findChains (view) != nullptr && findChains (view)->findDevice (effects[1]) != nullptr; }));
    auto* line = findChains (view)->findDevice (effects[1]);
    auto* eq = findChains (view)->findDevice (effects[0]);
    REQUIRE (line != nullptr);
    REQUIRE (eq != nullptr);
    auto* name = findNameButton (*line, "Compressor");
    REQUIRE (name != nullptr);
    phazite::test::Mouse mouse (*name);
    drag (mouse, name->getLocalBounds().getCentre(), name->getLocalPoint (eq, juce::Point<int> (eq->getWidth() / 2, 2)));
    CHECK (phazite::test::dispatchMessagesUntil (
        [&]
        {
            const auto devices = phazite::getContainerDevices (context, container);
            return devices.size() == 2 && devices[0].id == effects[1] && devices[1].id == effects[0];
        }));
}

TEST_CASE (
    "The instruments' menu offers a container first, which takes the track's instrument into its first chain; its line shows its chains")
{
    Screen screen;
    auto& view = screen.view;
    auto& context = screen.context;
    const auto track = screen.track (0);
    phazite::chooseInstrument (context, track, screen.find ("phaziteSynth"));
    const auto synth = phazite::getInstrument (context, track)->id;
    phazite::test::dispatchPendingMessages();

    // First in the menu, apart from the instruments.
    const auto menu = phazite::ui::makeInstrumentMenu (context, track, view);
    juce::PopupMenu::MenuItemIterator first (menu);
    REQUIRE (first.next());
    CHECK (first.getItem().text == juce::String ("Container"));
    REQUIRE (first.next());
    CHECK (first.getItem().isSeparator);

    // Chosen, the synth goes into its first chain, and the container is the track's instrument: one line in the column, where
    // the synth's was, its chains beside it.
    REQUIRE (phazite::test::runMenuItem (menu, { "Container" }));
    CHECK (phazite::describeUndo (screen.song.get()) == juce::String ("Undo Add Instrument Container"));
    const auto container = phazite::getInstrument (context, track)->id;
    REQUIRE (phazite::isInstrumentContainer (context, container));
    REQUIRE (phazite::test::dispatchMessagesUntil ([&] { return view.findPanel (container) != nullptr; }));
    CHECK (view.findPanel (synth) == nullptr);
    view.setOpen (container, true);
    REQUIRE (findChains (view) != nullptr);
    CHECK (findChains (view)->findDevice (synth) != nullptr);

    // A second chain, without an instrument: a button in its card that chooses one, until it has one.
    const auto second = phazite::addChain (context, container);
    const auto chooseShows = [&]
    {
        if (auto* chains = findChains (view))
            if (auto* card = chains->findChain (second))
                for (auto* button : phazite::test::findAll<juce::TextButton> (*card))
                    if (button->getTitle() == "Add instrument" && button->isShowing())
                        return true;

        return false;
    };

    REQUIRE (phazite::test::dispatchMessagesUntil (chooseShows));
    phazite::chooseChainInstrument (context, second, screen.find ("phaziteSynth"));
    REQUIRE (phazite::test::dispatchMessagesUntil ([&] { return ! chooseShows(); }));

    // The chains' cards, with their keys and velocities.
    REQUIRE (findChains (view) != nullptr);
    auto* card = findChains (view)->findChain (second);
    REQUIRE (card != nullptr);
    CHECK (phazite::test::findComponentWithTitle (*card, "Keys") != nullptr);
    CHECK (phazite::test::findComponentWithTitle (*card, "Velocities") != nullptr);
    phazite::test::checkChildrenApart (*card);

    // With an effect under it, the chain's instrument's line keeps the place of an effect's switch empty: its name starts
    // where the effect's does and ends before the effect's switch. (An instrument has no mix.)
    {
        phazite::addEffectToChain (context, second, screen.find ("phaziteEq"));
        const auto findCard = [&]() -> juce::Component*
        {
            auto* chains = findChains (view);
            return chains != nullptr ? chains->findChain (second) : nullptr;
        };
        REQUIRE (
            phazite::test::dispatchMessagesUntil ([&] { return findCard() != nullptr && findNameButton (*findCard(), "EQ") != nullptr; }));
        auto* withEffect = findCard();
        auto* eqName = findNameButton (*withEffect, "EQ");
        auto* synthName = findNameButton (*withEffect, "Synth");
        REQUIRE (eqName != nullptr);
        REQUIRE (synthName != nullptr);
        auto* eqLine = eqName->getParentComponent();
        auto* eqSwitch = phazite::test::findComponentWithTitle (*eqLine, "On");
        REQUIRE (eqSwitch != nullptr);
        const auto inCard = [withEffect] (juce::Component& c) { return withEffect->getLocalArea (&c, c.getLocalBounds()); };
        CHECK (inCard (*synthName).getX() == inCard (*eqName).getX());
        CHECK (inCard (*synthName).getRight() <= inCard (*eqSwitch).getX());
        CHECK (phazite::test::findComponentWithTitle (*synthName->getParentComponent(), "On") == nullptr);
    }

    // The first synth clicked: its editor beside the container's macros.
    clickDeviceInChains (view, synth, "Synth");
    CHECK (view.isOpen (synth));
    CHECK (view.isOpen (container));
    auto* editor = dynamic_cast<phazite::ui::SynthEditor*> (view.getShownBody());
    REQUIRE (editor != nullptr);
    CHECK (phazite::test::findComponentWithTitle (*editor->getParentComponent(), "Macro 1") != nullptr);
    CHECK (phazite::test::findComponentWithTitle (*editor->getParentComponent(), "Back to Chain 1") != nullptr);
}

TEST_CASE ("A device shown in its container shows alone once the container is ungrouped, without the gone container's macros")
{
    // The same device shown again was kept as it was, in the frame of the container it had been in.
    Screen screen;
    auto& view = screen.view;
    const auto eq = screen.effects (0)[0];
    const auto container = phazite::groupIntoContainer (screen.context, { eq });
    REQUIRE (container.isValid());
    phazite::test::dispatchPendingMessages();
    view.showDevice (eq);
    phazite::test::dispatchPendingMessages();
    auto* inside = dynamic_cast<phazite::ui::EqEditor*> (view.getShownBody());
    REQUIRE (inside != nullptr);
    CHECK (phazite::test::findComponentWithTitle (*inside->getParentComponent(), "Macro 1") != nullptr);

    phazite::ungroupContainer (screen.context, container);
    phazite::test::dispatchPendingMessages();
    auto* alone = dynamic_cast<phazite::ui::EqEditor*> (view.getShownBody());
    REQUIRE (alone != nullptr);
    CHECK (phazite::test::findComponentWithTitle (*alone->getParentComponent(), "Macro 1") == nullptr);
}

TEST_CASE ("The Devices view makes nothing while its panel is hidden, and shows the track selected last as it shows again")
{
    // The threading audit, 2026-11-20: it made the selected track's devices and its instrument's whole editor again at each
    // change of the selected track, at the keys' repeat rate while Up or Down was held, though it didn't show.
    phazite::test::AppScreen screen;
    screen.session.openAtStartup();
    phazite::test::dispatchPendingMessages();
    auto& context = screen.session.getContext();
    REQUIRE (screen.registry.invoke ("track.add"));
    REQUIRE (screen.registry.invoke ("track.add"));
    const auto tracks = phazite::getTrackIDs (*phazite::findSong (context));
    const auto first = tracks[tracks.size() - 2], second = tracks.back();
    for (const auto track : { first, second })
        for (const auto& type : phazite::getDeviceTypes (context))
            if (type.identity.identifier == juce::String ("phaziteSynth"))
                phazite::chooseInstrument (context, track, type);

    const auto secondSynth = phazite::getInstrument (context, second);
    REQUIRE (secondSynth.has_value());
    auto& selection = context.getSongSelection();
    selection.selectOnly (first);
    phazite::test::dispatchPendingMessages();
    auto& view = screen.showView<phazite::ui::DevicesView> ("view.devices");
    REQUIRE (view.getChannel() == std::optional (first));
    REQUIRE (countEditors<phazite::ui::SynthEditor> (view) == 1);

    // The lower panel hidden, the selection moves between the tracks a hundred times, as Up and Down held do: nothing is
    // made in the view.
    REQUIRE (screen.registry.invoke ("view.toggleEditor"));
    phazite::test::dispatchPendingMessages();
    REQUIRE_FALSE (view.isShowing());
    const auto before = holdEverything (view);

    for (int i = 0; i < 100; ++i)
    {
        selection.selectOnly (i % 2 == 0 ? first : second);
        phazite::test::dispatchPendingMessages();
    }

    CHECK (countMade (before, view) == 0);
    CHECK (view.getChannel() == std::optional (second));

    // Shown again, it shows the track selected last, its instrument whole beside the column.
    REQUIRE (screen.registry.invoke ("view.toggleEditor"));
    phazite::test::dispatchPendingMessages();
    REQUIRE (view.isShowing());
    CHECK (view.getChannel() == std::optional (second));
    CHECK (view.findPanel (secondSynth->id) != nullptr);
    CHECK (view.isOpen (secondSynth->id));
    CHECK (countEditors<phazite::ui::SynthEditor> (view) == 1);
}

namespace
{
// Whether devices' items sit one under another in the order given.
bool isInOrder (const std::vector<juce::Component*>& items)
{
    for (size_t i = 1; i < items.size(); ++i)
        if (items[i - 1] == nullptr || items[i] == nullptr || items[i - 1]->getY() >= items[i]->getY())
            return false;

    return true;
}

// A device's switch in its item clicked off, as the user clicks it: whether that device alone is off then, of those listed
// (devices()), each switched on again after.
bool switchesOnlyItsOwn (phazite::ProjectContext& context, juce::Component& item, DeviceID device,
                         const std::function<std::vector<phazite::DeviceSlot>()>& devices)
{
    auto* power = phazite::test::findAll<phazite::ui::PowerSwitch> (item).getFirst();

    if (power == nullptr || power->onClick == nullptr)
        return false;

    power->setToggleState (false, juce::dontSendNotification);
    power->onClick();
    const auto listed = devices();
    const auto onlyItsOwn =
        std::all_of (listed.begin(), listed.end(), [device] (const phazite::DeviceSlot& each) { return each.isOn == (each.id != device); });
    phazite::setDeviceOn (context, device, true);
    return onlyItsOwn && listed.size() > 1;
}
} // namespace

TEST_CASE ("A device's slot in a strip and its line in the Devices view's column stay the same as devices move, come and go before it")
{
    // Each list keeps a device's item by its ID (ui/mixer/DeviceLists.h): moved, or with another device added or removed before
    // it, the device keeps its item, which goes where the device now is and still acts on it.
    Screen screen;
    auto& context = screen.context;
    const auto track = screen.track (1); // with its reverb
    phazite::addEffect (context, track, screen.find ("phaziteEq"));
    phazite::addEffect (context, track, screen.find ("phaziteCompressor"));
    auto ids = screen.effects (1);
    REQUIRE (ids.size() == 3);
    const auto reverb = ids[0], eq = ids[1], compressor = ids[2];

    context.getSongSelection().selectOnly (track);
    phazite::ui::ChannelStrip strip { screen.commands, context };
    phazite::test::TestWindow stripWindow { strip, phazite::ui::ChannelStrip::width, 900 };
    strip.setTrack (track);
    phazite::test::dispatchPendingMessages();
    auto* slots = phazite::test::findComponentWithTitle (strip, "Effects");
    REQUIRE (slots != nullptr);
    REQUIRE (screen.view.getChannel() == std::optional (track));

    // A device's slot in the strip (its name's parent), and its line in the column.
    const auto slotOf = [slots] (const char* name)
    {
        auto* button = findNameButton (*slots, name);
        return button != nullptr ? button->getParentComponent() : nullptr;
    };

    const auto lineOf = [&screen] (DeviceID id) { return screen.view.findPanel (id); };

    // The song's change shown: by the strip at its next tick, by the view as it is told.
    const auto showChange = [&strip]
    {
        phazite::test::dispatchPendingMessages();
        REQUIRE (phazite::test::runTimersUntil ([&strip] { return ! strip.isRefreshDue(); }));
    };

    auto* eqSlot = slotOf ("EQ");
    auto* eqLine = lineOf (eq);
    REQUIRE (eqSlot != nullptr);
    REQUIRE (eqLine != nullptr);

    // Moved after the compressor.
    phazite::moveEffect (context, eq, 1);
    showChange();
    CHECK (slotOf ("EQ") == eqSlot);
    CHECK (lineOf (eq) == eqLine);
    CHECK (isInOrder ({ slotOf ("Reverb"), slotOf ("Compressor"), slotOf ("EQ") }));
    CHECK (isInOrder ({ lineOf (reverb), lineOf (compressor), lineOf (eq) }));

    // Another added before them all.
    phazite::addEffect (context, track, screen.find ("phaziteDelay"));
    ids = screen.effects (1);
    REQUIRE (ids.size() == 4);
    const auto delay = ids.back();
    phazite::moveEffect (context, delay, -3);
    showChange();
    CHECK (slotOf ("EQ") == eqSlot);
    CHECK (lineOf (eq) == eqLine);
    CHECK (isInOrder ({ slotOf ("Delay"), slotOf ("Reverb"), slotOf ("Compressor"), slotOf ("EQ") }));
    CHECK (isInOrder ({ lineOf (delay), lineOf (reverb), lineOf (compressor), lineOf (eq) }));

    // One before it removed.
    phazite::removeDevice (context, reverb);
    showChange();
    CHECK (slotOf ("EQ") == eqSlot);
    CHECK (lineOf (eq) == eqLine);
    CHECK (slotOf ("Reverb") == nullptr);
    CHECK (lineOf (reverb) == nullptr);
    CHECK (isInOrder ({ slotOf ("Delay"), slotOf ("Compressor"), slotOf ("EQ") }));
    CHECK (isInOrder ({ lineOf (delay), lineOf (compressor), lineOf (eq) }));

    // Its switch, in either, switches the EQ alone.
    const auto effects = [&context, track] { return phazite::getEffects (context, track); };
    CHECK (switchesOnlyItsOwn (context, *eqSlot, eq, effects));
    CHECK (switchesOnlyItsOwn (context, *eqLine, eq, effects));
}

TEST_CASE ("A device's line in a container's chain stays the same as devices move, come and go before it in the chain")
{
    Screen screen;
    auto& view = screen.view;
    auto& context = screen.context;
    const auto track = screen.track (1);
    phazite::addEffect (context, track, screen.find ("phaziteEq"));
    phazite::addEffect (context, track, screen.find ("phaziteCompressor"));
    auto ids = screen.effects (1);
    REQUIRE (ids.size() == 3);
    const auto reverb = ids[0], eq = ids[1], compressor = ids[2];
    const auto container = phazite::groupIntoContainer (context, { reverb, eq, compressor });
    REQUIRE (container.isValid());
    const auto chain = phazite::getChainOf (context, eq);
    context.getSongSelection().selectOnly (container);
    view.showDevice (container);

    const auto lineOf = [&view] (DeviceID id) -> juce::Component*
    {
        auto* chains = findChains (view);
        return chains != nullptr ? chains->findDevice (id) : nullptr;
    };

    REQUIRE (phazite::test::dispatchMessagesUntil ([&] { return lineOf (eq) != nullptr; }));
    auto* eqLine = lineOf (eq);

    // Moved after the compressor.
    phazite::moveEffect (context, eq, 1);
    phazite::test::dispatchPendingMessages();
    CHECK (lineOf (eq) == eqLine);
    CHECK (isInOrder ({ lineOf (reverb), lineOf (compressor), lineOf (eq) }));

    // Another added to the chain, moved before them all.
    phazite::addEffectToChain (context, chain, screen.find ("phaziteDelay"));
    const auto inChain = phazite::getContainerDevices (context, container);
    REQUIRE (inChain.size() == 4);
    const auto delay = inChain.back().id;
    phazite::moveEffect (context, delay, -3);
    phazite::test::dispatchPendingMessages();
    REQUIRE (phazite::getContainerDevices (context, container).front().id == delay);
    CHECK (lineOf (eq) == eqLine);
    CHECK (isInOrder ({ lineOf (delay), lineOf (reverb), lineOf (compressor), lineOf (eq) }));

    // One before it removed.
    phazite::removeDevice (context, reverb);
    phazite::test::dispatchPendingMessages();
    CHECK (lineOf (eq) == eqLine);
    CHECK (lineOf (reverb) == nullptr);
    CHECK (isInOrder ({ lineOf (delay), lineOf (compressor), lineOf (eq) }));

    // Its switch switches the EQ alone.
    CHECK (switchesOnlyItsOwn (context, *eqLine, eq, [&context, container] { return phazite::getContainerDevices (context, container); }));
}

TEST_CASE ("The Devices view names no channel itself: a screen reader hears whose devices it shows, for every kind of channel")
{
    // The owner, 2026-12-04: the channel's name and kind atop the column said what the tracks show (the header and the strip
    // of the channel shown are lit: the next test). The view says whose devices these are in its description alone, and
    // offers an instrument only where the channel can hold one.
    Screen screen;
    auto& context = screen.context;
    auto& song = *screen.song;
    const auto track = screen.track (0), other = screen.track (1);
    const auto bus = phazite::groupIntoFolder (song, { track }, nullptr);
    const auto folder = phazite::groupIntoFolder (song, { other }, nullptr);
    phazite::setMixedAsBus (context, folder, false);
    phazite::test::dispatchPendingMessages();
    REQUIRE (phazite::getChannel (context, folder)->kind == phazite::ChannelKind::plainFolder);

    for (const auto channel : { track, bus, folder })
    {
        context.getSongSelection().selectOnly (channel);
        phazite::test::dispatchPendingMessages();
        REQUIRE (screen.view.getChannel() == std::optional (channel));
        const auto name = phazite::getChannel (context, channel)->name;
        CAPTURE (name);
        CHECK (screen.view.getDescription() == "The devices of " + name);

        for (auto* label : phazite::test::findAll<juce::Label> (screen.view))
            CHECK_FALSE ((label->isShowing() && label->getText() == name));

        auto offersInstrument = false;

        for (auto* button : phazite::test::findAll<juce::TextButton> (screen.view))
            offersInstrument = offersInstrument || (button->isShowing() && button->getButtonText() == "+ Instrument");

        CHECK (offersInstrument == phazite::canHoldInstrument (context, channel));
    }
}

TEST_CASE ("The track whose devices the lower panel shows is lit in the playlist and the mixer while it isn't selected itself")
{
    // The owner, 2026-12-04: the Devices view needn't name its channel, as the track is lit where the tracks are. But a click
    // on a device's name selects the device and deselects its track, whose header then went unlit though its devices still
    // showed: now it stays lit, less than a selected one (MixerModel.h: getShownChannel()).
    phazite::test::PlaylistScreen screen;
    auto& context = screen.context;
    auto& selection = context.getSongSelection();
    const auto first = screen.tracks[0], second = screen.tracks[1];

    for (const auto& type : phazite::getDeviceTypes (context))
        if (type.identity.identifier == juce::String ("phaziteReverb"))
            phazite::addEffect (context, first, type);

    const auto effects = phazite::getEffects (context, first);
    REQUIRE (effects.size() == 1);
    phazite::ui::MixerView mixer { screen.commands, context };
    phazite::test::TestWindow mixerWindow { mixer, 900, 700 };
    selection.selectOnly (first);
    phazite::test::dispatchPendingMessages();

    const auto header = [&screen] (TrackID track) -> phazite::ui::TrackHeader&
    {
        for (auto* each : phazite::test::findAll<phazite::ui::TrackHeader> (screen.playlist))
            if (each->getTrack() == track)
                return *each;

        FAIL ("no header");
        return *phazite::test::findAll<phazite::ui::TrackHeader> (screen.playlist).getFirst();
    };

    const auto strip = [&mixer] (TrackID track) -> phazite::ui::ChannelStrip&
    {
        for (auto* each : phazite::test::findAll<phazite::ui::ChannelStrip> (mixer))
            if (each->getTrack() == track)
                return *each;

        FAIL ("no strip");
        return *phazite::test::findAll<phazite::ui::ChannelStrip> (mixer).getFirst();
    };

    // How far a header is lifted, away from its marks (TrackHeader::getBackground()): a selected track's 2, the shown one's 1,
    // another's not at all (the surface); -1 for anything else.
    const auto washOf = [&header] (TrackID track)
    {
        auto& shown = header (track);
        const auto image = shown.createComponentSnapshot (shown.getLocalBounds());
        const auto pixel = image.getPixelAt (shown.getWidth() / 2, shown.getHeight() - 1 - phazite::ui::TrackStrip::inset - 2);
        const auto surface = phazite::ui::getPalette (shown).surface;
        return pixel == surface                                                                       ? 0
               : pixel == phazite::ui::getLiftedSurface (surface, shown, phazite::ui::Lift::shown)    ? 1
               : pixel == phazite::ui::getLiftedSurface (surface, shown, phazite::ui::Lift::selected) ? 2
                                                                                                      : -1;
    };

    // Selected, the track is lit as a selected one is, not as the one shown.
    CHECK (phazite::getShownChannel (context) == std::optional (first));
    CHECK_FALSE (header (first).isLitAsShown());
    CHECK_FALSE (strip (first).isLitAsShown());
    CHECK (washOf (first) == 2);
    CHECK (washOf (second) == 0);

    // Its effect selected, as a click on its name in the Devices view does: the track isn't selected any more, and stays lit.
    selection.selectOnly (effects[0].id);
    phazite::test::dispatchPendingMessages();
    REQUIRE (selection.getTracks().empty());
    CHECK (phazite::getShownChannel (context) == std::optional (first));
    CHECK (header (first).isLitAsShown());
    CHECK (strip (first).isLitAsShown());
    CHECK_FALSE (header (second).isLitAsShown());
    CHECK_FALSE (strip (second).isLitAsShown());
    CHECK (washOf (first) == 1);
    CHECK (washOf (second) == 0);

    // A clip of another track selected: that track's devices show, and it is the one lit.
    const auto clip = screen.addMidiClip (1, 0.0, 4.0);
    selection.selectOnly (clip);
    phazite::test::dispatchPendingMessages();
    CHECK (phazite::getShownChannel (context) == std::optional (second));
    CHECK (header (second).isLitAsShown());
    CHECK (strip (second).isLitAsShown());
    CHECK_FALSE (header (first).isLitAsShown());
    CHECK_FALSE (strip (first).isLitAsShown());
    CHECK (washOf (second) == 1);
    CHECK (washOf (first) == 0);

    // That track selected: lit as selected again.
    selection.selectOnly (second);
    phazite::test::dispatchPendingMessages();
    CHECK_FALSE (header (second).isLitAsShown());
    CHECK_FALSE (strip (second).isLitAsShown());

    // Without a project, no channel shows.
    setSong (context, nullptr);
    CHECK_FALSE (phazite::getShownChannel (context).has_value());
    setSong (context, screen.song.get());
}

TEST_CASE ("An SFZ instrument dropped on a Sampler's line in the Devices view puts it on that Sampler; another device's line says it "
           "takes none, and a sound file is left to the list")
{
    Screen screen;
    auto& context = screen.context;
    phazite::test::TemporaryFolder outside;
    const auto grand = phazite::test::writeGrand (outside.folder);
    REQUIRE (phazite::addDeviceTo (context, screen.track (0), screen.find (phazite::devices::Sampler::typeID)));
    const auto sampler = phazite::getInstrument (*screen.song, screen.track (0));
    REQUIRE (sampler.isValid());
    screen.song->getHistory().clear();
    phazite::test::dispatchPendingMessages();

    // A device's line in the column, by its device's name: the one that takes drops.
    const auto lineOf = [&screen] (const juce::String& name) -> juce::DragAndDropTarget*
    {
        for (auto* each : phazite::test::findAll<juce::Component> (screen.view))
            if (each->getTitle() == name)
                if (auto* target = dynamic_cast<juce::DragAndDropTarget*> (each))
                    return target;

        return nullptr;
    };

    phazite::LibraryItem item;
    item.kind = phazite::LibraryItem::Kind::instrumentFile;
    item.name = "Grand";
    item.file = grand;
    const auto description = phazite::ui::toDragDescription (item);
    juce::Component source;
    const juce::DragAndDropTarget::SourceDetails dropped { description, &source, { 4, 4 } };

    auto* line = lineOf ("Sampler");
    REQUIRE (line != nullptr);
    REQUIRE (line->isInterestedInDragSource (dropped));
    phazite::test::UndoCheck (*screen.song).check ("an SFZ instrument dropped on the Sampler's line", [&] { line->itemDropped (dropped); });
    CHECK (phazite::makeDeviceHandle (*screen.song, sampler).getInstrumentFile() == grand);
    CHECK (phazite::ui::wasPlaced (description));

    // Over the EQ's line it says, in the hint bar's readout, that it goes on a Sampler only, and dropped there does nothing.
    const auto effects = phazite::getEffects (context, screen.track (0));
    REQUIRE_FALSE (effects.empty());
    auto* eq = lineOf (effects[0].name);
    REQUIRE (eq != nullptr);
    const auto readoutOf = [] (juce::DragAndDropTarget* target)
    {
        auto* readout = dynamic_cast<phazite::ui::DropReadout*> (target);
        REQUIRE (readout != nullptr);
        return readout->getDropReadout();
    };

    const auto steps = phazite::describeUndo (screen.song.get());
    const auto refused = phazite::ui::toDragDescription (item);
    const juce::DragAndDropTarget::SourceDetails refusedDrop { refused, &source, { 4, 4 } };
    REQUIRE (eq->isInterestedInDragSource (refusedDrop));
    eq->itemDragEnter (refusedDrop);
    CHECK (readoutOf (eq) == juce::String ("An SFZ instrument goes on a Sampler: drop it on a Sampler's line"));
    eq->itemDropped (refusedDrop);
    CHECK (readoutOf (eq).isEmpty());
    CHECK (phazite::describeUndo (screen.song.get()) == steps);
    CHECK_FALSE (phazite::ui::wasPlaced (refused));

    // Over the Sampler's line, none: it takes it.
    line->itemDragEnter (refusedDrop);
    CHECK (readoutOf (line).isEmpty());
    line->itemDragExit (refusedDrop);

    // Nor is the Sampler's line interested in a sound file (the list, which moves effects, takes what is left).
    phazite::LibraryItem sound;
    sound.name = "Kick";
    sound.file = phazite::test::writeSound (outside.folder.getChildFile ("Kick.wav"), 0.1);
    CHECK_FALSE (line->isInterestedInDragSource ({ phazite::ui::toDragDescription (sound), &source, { 4, 4 } }));
}
