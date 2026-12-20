// SPDX-License-Identifier: AGPL-3.0-or-later
// How editors reach Phazite's own devices (src/model/devices/DeviceHandle.h), which editor a device gets, and the
// controls of its parameters a device without one of its own gets (src/ui/devices/DeviceEditors.h), what every device's
// editor repaints, how editors lay out their parts
// (src/ui/devices/DeviceLayout.h), and the curves their graphs draw (src/ui/devices/DeviceGraph.h).
#include "EnginePlayback.h"
#include "GoldenFiles.h"
#include "TestDeviceValues.h"
#include "TestDevices.h"
#include "TestHelpers.h"
#include "TestPlugin.h"
#include "TestSong.h"
#include "UiTestHelpers.h"
#include "UndoCheck.h"
#include "devices/age/Age.h"
#include "devices/dynamics/Compressor.h"
#include "devices/eq/Equalizer.h"
#include "devices/saturation/Saturator.h"
#include "devices/synth/Synth.h"
#include "model/arrangement/internal/Tracks.h"
#include "model/automation/AutomationModel.h"
#include "model/base/Utf8.h"
#include "model/base/internal/Schema.h"
#include "model/commands/internal/Undo.h"
#include "model/devices/DeviceHandle.h"
#include "model/devices/internal/DeviceHandle.h"
#include "model/devices/internal/Devices.h"
#include "model/devices/internal/Parameters.h"
#include "model/mixer/MixerModel.h"
#include "model/mixer/internal/Mixer.h"
#include "model/modulation/ModulationModel.h"
#include "model/playback/internal/PlaybackSession.h"
#include "model/project/ProjectContext.h"
#include "model/project/internal/Project.h"
#include "model/project/internal/ProjectContext.h"
#include "ui/components/Controls.h"
#include "ui/components/DisplayTicker.h"
#include "ui/devices/CompressorEditor.h"
#include "ui/devices/DeviceEditorBase.h"
#include "ui/devices/DeviceEditors.h"
#include "ui/devices/DeviceGraph.h"
#include "ui/devices/DeviceLayout.h"
#include "ui/devices/DeviceTint.h"
#include "ui/devices/ParameterControls.h"
#include "ui/theme/ButtonRole.h"
#include "ui/theme/DesignTokens.h"
#include "ui/theme/Icons.h"
#include "ui/theme/LookAndFeel.h"

#include <algorithm>
#include <functional>
#include <string>
#include <type_traits>
#include <typeinfo>
#include <vector>

namespace
{
using phazite::devices::Equalizer;

// A device of a type at the end of a song's first track's devices (in place of its instrument, for an instrument).
phazite::DeviceID addDevice (phazite::Song& song, const char* type)
{
    const auto id = phazite::test::addOwnDevice (song, phazite::getTrackIDs (song)[0], type);
    REQUIRE (id.isValid());
    return id;
}

// A song outside a project with a device of a type on its track, open in a context of its own, whose session plays it.
struct SongWithDevice
{
    explicit SongWithDevice (const char* type)
    {
        phazite::setSong (context, song.get());
        id = addDevice (*song, type);
        phazite::getSession (context)->update();
    }

    ~SongWithDevice() { phazite::setSong (context, nullptr); }

    phazite::Song::Ptr song = phazite::createSong();
    phazite::ProjectContext context { phazite::test::getEngineContext() };
    phazite::DeviceID id;
};

// A menu's items as text, without its header (the parameter's name): a separator as "-", a submenu's items after its name
// and ">".
juce::StringArray describeItems (const juce::PopupMenu& menu)
{
    juce::StringArray items;

    for (juce::PopupMenu::MenuItemIterator item (menu); item.next();)
    {
        const auto& each = item.getItem();

        if (each.isSectionHeader)
            continue;

        auto text = each.isSeparator ? juce::String ("-") : each.text;

        if (each.subMenu != nullptr)
            text << " > " << describeItems (*each.subMenu).joinIntoString (", ");

        items.add (text);
    }

    return items;
}

// The header of a menu: the parameter's name.
juce::String getHeader (const juce::PopupMenu& menu)
{
    for (juce::PopupMenu::MenuItemIterator item (menu); item.next();)
        if (item.getItem().isSectionHeader)
            return item.getItem().text;

    return {};
}
} // namespace

TEST_CASE ("A device handle reaches one of Phazite's devices, and nothing else")
{
    phazite::test::TestPlugin testPlugin;
    auto song = phazite::createSong();
    phazite::ProjectContext context { phazite::test::getEngineContext() };
    phazite::setSong (context, song.get());
    const auto eq = addDevice (*song, Equalizer::typeID);
    phazite::getSession (context)->update();
    const auto device = phazite::makeDeviceHandle (*song, eq);

    REQUIRE (device.isValid());
    REQUIRE (device.getInfo() != nullptr);
    CHECK (device.getInfo()->name == "EQ");
    CHECK (device.getParameter ("band3Gain").getInfo()->unit == phazite::devices::Unit::decibels);
    CHECK_FALSE (device.getParameter ("volume").isValid());
    CHECK (device.getProcessor<Equalizer>() != nullptr);
    CHECK (device.getProcessor<phazite::devices::Processor>() != nullptr);

    // A plug-in isn't one of Phazite's devices.
    const auto plugin = phazite::test::TestPlugin::add (*song, phazite::getTrackIDs (*song)[0]);
    const auto notOurs = phazite::makeDeviceHandle (*song, plugin);
    CHECK_FALSE (notOurs.isValid());
    CHECK (notOurs.getInfo() == nullptr);
    CHECK (notOurs.getProcessor<Equalizer>() == nullptr);

    // Its song's history's moves by hand: a step, an Undo and a Redo each one; a step joining one open and a change outside
    // the history none.
    const phazite::ParameterRef gain { eq, "band3Gain" };
    const auto moves = device.countSongMoves();
    {
        const phazite::UndoStep step (*song, "Change Gain");
        phazite::setValueSetByHand (*song, gain, 3.0f);
    }
    CHECK (device.countSongMoves() == moves + 1);
    phazite::undo (*song);
    CHECK (device.countSongMoves() == moves + 2);
    phazite::redo (*song);
    CHECK (device.countSongMoves() == moves + 3);
    CHECK (phazite::getValueSetByHand (*song, gain) == 3.0f);
    {
        const phazite::UndoStep step (*song, "Change Gain Twice");
        const phazite::UndoStep joining (*song, "Change Gain");
        phazite::setValueSetByHand (*song, gain, 4.0f);
    }
    CHECK (device.countSongMoves() == moves + 4);
    {
        const phazite::Song::OutsideHistory outside (*song);
        phazite::setValueSetByHand (*song, gain, 5.0f);
    }
    CHECK (phazite::getValueSetByHand (*song, gain) == 5.0f);
    CHECK (device.countSongMoves() == moves + 4);

    // When the project closes, the handle has nothing.
    phazite::setSong (context, nullptr);
    song = nullptr;
    CHECK_FALSE (device.isValid());
    CHECK (device.countSongMoves() == 0);
    CHECK (device.getProcessor<Equalizer>() == nullptr);
    CHECK_FALSE (device.getParameter ("band3Gain").isValid());
}

TEST_CASE ("A device without an editor of its own shows its parameters' controls in the editors' frame, a page at a time")
{
    // The EQ's 75 parameters, in the editor a device without one of its own gets.
    auto song = phazite::createSong();
    const auto eq = addDevice (*song, Equalizer::typeID);
    song->getHistory().clear();
    auto editor = phazite::ui::createParameterEditor (phazite::makeDeviceHandle (*song, eq));
    auto* base = dynamic_cast<phazite::ui::DeviceEditorBase*> (editor.get());
    REQUIRE (base != nullptr);

    // A control for each parameter but the mix (its row's in the Devices view), as an editor shows it: a knob, a choice's
    // buttons or its list (a scale's stepped knob), a switch for one that is on or off, titled with its name.
    for (const auto& parameter : Equalizer::info.parameters)
    {
        CAPTURE (std::string (parameter.id));
        auto* control = base->findControlForTests (parameter.id);

        if (parameter.id == phazite::devices::mixParameterID)
        {
            CHECK (control == nullptr);
            continue;
        }

        REQUIRE (control != nullptr);
        CHECK (control->getTitle() == phazite::toString (parameter.name));

        if (parameter.unit == phazite::devices::Unit::choice)
            CHECK ((dynamic_cast<juce::ComboBox*> (control) != nullptr || dynamic_cast<phazite::ui::ChoiceButtons*> (control) != nullptr
                    || (parameter.choicesAreAScale && dynamic_cast<phazite::ui::Knob*> (control) != nullptr)));
        else if (parameter.unit == phazite::devices::Unit::toggle)
            CHECK (dynamic_cast<phazite::ui::ParameterSwitch*> (control) != nullptr);
        else
            CHECK (dynamic_cast<phazite::ui::Knob*> (control) != nullptr);
    }

    // A scale of four steps (the slopes) is a knob that steps through them; a choice of words too many or too long for
    // buttons, its list.
    auto* slope = dynamic_cast<phazite::ui::Knob*> (base->findControlForTests ("band1Slope"));
    REQUIRE (slope != nullptr);
    CHECK (slope->getInterval() == doctest::Approx (1.0));
    CHECK (dynamic_cast<juce::ComboBox*> (base->findControlForTests ("band1Type")) != nullptr);
    CHECK (dynamic_cast<juce::ComboBox*> (base->findControlForTests ("band1Placement")) != nullptr);

    auto* frequency = dynamic_cast<phazite::ui::Knob*> (base->findControlForTests ("band1Frequency"));
    REQUIRE (frequency != nullptr);
    CHECK (frequency->getTextFromValue (frequency->getValue()) == juce::String ("30.0 Hz"));
    CHECK (frequency->getValueFromText ("1.2k") == doctest::Approx (1200.0));

    // Turning a knob changes its parameter, as an undo step the model names.
    auto* gain = dynamic_cast<phazite::ui::Knob*> (base->findControlForTests ("band3Gain"));
    REQUIRE (gain != nullptr);
    gain->setValue (6.0, juce::sendNotificationSync);
    CHECK (phazite::getValueSetByHand (*song, phazite::ParameterRef { eq, "band3Gain" }) == doctest::Approx (6.0f));
    CHECK (phazite::describeUndo (song.get()) == juce::String ("Undo Change Band 3 Gain"));

    // In parts of eight side by side, each named by the parameters it holds; in a short dock narrower than them, a page of
    // them at a time, the other pages' controls hidden, so that the displays' ticker brings up to date only those shown.
    auto& layout = base->getLayout();
    REQUIRE (layout.getNumColumns() == 10);
    CHECK (layout.getTitle (0, 0) == "Parameters 1 to 8");
    CHECK (layout.getTitle (9, 0) == "Parameters 73 to 74");
    phazite::test::TestWindow window (*editor, 600, base->getMinimumHeightAtWidth (600));
    REQUIRE (layout.usesPages());
    CHECK (layout.getContent (0, 0)->isVisible());
    CHECK_FALSE (layout.getContent (9, 0)->isVisible());
    CHECK (base->getWidth() <= 600);

    CHECK (phazite::ui::createDeviceEditor (phazite::DeviceHandle()) == nullptr);
    CHECK (phazite::ui::createParameterEditor (phazite::DeviceHandle()) == nullptr);
}

TEST_CASE ("Editors reach a device's parameters by its enum: a parameter's description and handle, and its values as one list")
{
    using phazite::devices::Compressor;

    // A grid's entry names a parameter by its device's enum, or as a DeviceParameter; a field's enum or a plain number isn't one.
    using phazite::ui::ParameterEntry;
    static_assert (std::is_constructible_v<ParameterEntry, Compressor::Parameter>);
    static_assert (std::is_constructible_v<ParameterEntry, Equalizer::Parameter, juce::String>);
    static_assert (std::is_constructible_v<ParameterEntry, phazite::devices::DeviceParameter>);
    static_assert (! std::is_constructible_v<ParameterEntry, int>);
    static_assert (! std::is_constructible_v<ParameterEntry, int, juce::String>);
    static_assert (! std::is_constructible_v<ParameterEntry, Equalizer::Field>);
    static_assert (! std::is_constructible_v<ParameterEntry, Equalizer::Field, juce::String>);
    static_assert (! std::is_convertible_v<Equalizer::Field, ParameterEntry>);

    SongWithDevice song (Compressor::typeID);
    const auto device = phazite::makeDeviceHandle (*song.song, song.id);

    // By its place among the device's parameters; nothing for a place it hasn't.
    CHECK (phazite::ui::findParameterInfo (device, Compressor::attack) == &Compressor::info.parameters[Compressor::attack]);
    CHECK (phazite::ui::findParameterInfo (device, phazite::devices::DeviceParameter::atIndex (-1)) == nullptr);
    CHECK (phazite::ui::findParameterInfo (device, phazite::devices::DeviceParameter::atIndex ((int) Compressor::info.parameters.size()))
           == nullptr);
    REQUIRE (phazite::ui::getParameterOf (device, Compressor::release).isValid());
    CHECK (phazite::ui::getParameterOf (device, Compressor::release).getInfo()->id == "release");
    CHECK_FALSE (phazite::ui::getParameterOf (phazite::DeviceHandle(), Compressor::release).isValid()); // gone: none, silently

    // Every value in the device's order, its defaults until read; read again, as the song holds them now.
    const auto handles = phazite::ui::getAllParameters (device, Compressor::info);
    auto values = phazite::ui::getDefaultValues (Compressor::info);
    REQUIRE (handles.size() == Compressor::info.parameters.size());
    REQUIRE (values.size() == handles.size());
    CHECK (values[Compressor::attack] == doctest::Approx (Compressor::info.parameters[Compressor::attack].defaultValue));
    phazite::test::setValueAsControl (*song.song, phazite::ParameterRef { song.id, "attack" }, 20.0f);
    phazite::ui::readValues (handles, values);
    CHECK (values[Compressor::attack] == doctest::Approx (20.0f));

    // Of a device that isn't there, as many handles, each of nothing, and the values kept as they were.
    const auto gone = phazite::ui::getAllParameters (phazite::DeviceHandle(), Compressor::info);
    REQUIRE (gone.size() == Compressor::info.parameters.size());
    CHECK_FALSE (gone[Compressor::attack].isValid());
    phazite::ui::readValues (gone, values);
    CHECK (values[Compressor::attack] == doctest::Approx (20.0f));
}

TEST_CASE ("A control's tooltip says what its parameter does before its range, or what its editor says it does there")
{
    using phazite::devices::Compressor;
    SongWithDevice song (Compressor::typeID);
    const auto device = phazite::makeDeviceHandle (*song.song, song.id);
    const auto& attack = Compressor::info.parameters[Compressor::attack];
    const auto handle = phazite::ui::getParameterOf (device, Compressor::attack);

    // Without help, its name and its range; with its description's help, that first, as a sentence of its own.
    const auto range = phazite::ui::describeParameter (attack, handle, juce::String()).fromFirstOccurrenceOf ("Attack: ", false, false);
    REQUIRE (range.startsWith ("from "));
    CHECK (phazite::ui::describeParameter (attack, handle)
           == "Attack: how fast the gain goes down: a compressor gripping, a gate closing. F" + range.substring (1));

    // Help given stands in for the description's.
    CHECK (phazite::ui::describeParameter (attack, handle, juce::String ("what it does here"))
           == "Attack: what it does here. F" + range.substring (1));

    // A switch's too.
    const auto& autoMakeup = Compressor::info.parameters[Compressor::autoMakeup];
    CHECK (phazite::ui::describeParameter (autoMakeup, phazite::ui::getParameterOf (device, Compressor::autoMakeup))
           == "Auto Makeup: on or off, off at first");
    CHECK (phazite::ui::describeParameter (autoMakeup, phazite::ui::getParameterOf (device, Compressor::autoMakeup),
                                           juce::String ("keeps the level"))
           == "Auto Makeup: keeps the level. On or off, off at first");
}

TEST_CASE ("A device without an editor of its own gets one part named after it, or none without parameters")
{
    phazite::test::registerTestDevices();

    // Test Gain: its gain's knob and its mode's two buttons, under its name.
    SongWithDevice gain (phazite::test::TestGain::typeID);
    const auto device = phazite::makeDeviceHandle (*gain.song, gain.id);
    const auto editor = phazite::ui::createDeviceEditor (device);
    const auto fallback = phazite::ui::createParameterEditor (device);
    REQUIRE (editor != nullptr);
    REQUIRE (fallback != nullptr);
    const juce::Component& shown = *editor;
    const juce::Component& parameters = *fallback;
    CHECK (typeid (shown) == typeid (parameters));

    auto* base = dynamic_cast<const phazite::ui::DeviceEditorBase*> (&shown);
    REQUIRE (base != nullptr);
    REQUIRE (base->getLayout().getNumColumns() == 1);
    CHECK (base->getLayout().getTitle (0, 0) == "Test Gain");
    CHECK (dynamic_cast<phazite::ui::Knob*> (base->findControlForTests ("gain")) != nullptr);
    CHECK (dynamic_cast<phazite::ui::ChoiceButtons*> (base->findControlForTests ("mode")) != nullptr);

    // A device without parameters: an editor with nothing in it.
    SongWithDevice place (phazite::test::TestPlace::typeID);
    const auto empty = phazite::ui::createDeviceEditor (phazite::makeDeviceHandle (*place.song, place.id));
    REQUIRE (empty != nullptr);
    auto* emptyBase = dynamic_cast<const phazite::ui::DeviceEditorBase*> (empty.get());
    REQUIRE (emptyBase != nullptr);
    CHECK (emptyBase->getLayout().getNumColumns() == 0);
}

TEST_CASE ("Every one of Phazite's devices has an editor of its own, given the project or not")
{
    // A device left out of the editors' table would get the editor of a device without one, with nothing else failing.
    for (const auto* info : phazite::getOwnDevices())
    {
        CAPTURE (std::string (info->name));
        SongWithDevice song (std::string (info->typeID).c_str());
        const auto editor = phazite::ui::createDeviceEditor (phazite::makeDeviceHandle (*song.song, song.id));
        const auto inProject = phazite::ui::createDeviceEditor (song.context, song.id);
        const auto fallback = phazite::ui::createParameterEditor (phazite::makeDeviceHandle (*song.song, song.id));
        REQUIRE (editor != nullptr);
        REQUIRE (inProject != nullptr);
        REQUIRE (fallback != nullptr);
        const juce::Component& own = *editor;
        const juce::Component& ownInProject = *inProject;
        const juce::Component& parameters = *fallback;
        CHECK (typeid (own) != typeid (parameters));
        CHECK (typeid (ownInProject) == typeid (own));
    }
}

TEST_CASE ("Every slider of every one of Phazite's devices' editors is a base control, which the wheel turns only in a turn begun on it")
{
    // 2026-12-16: the Multiband's monitor speed was JUCE's own slider, which took every notch of the wheel: scrolling the Devices
    // view past it changed it and stopped the scroll (ui/components/WheelLatch.h).
    for (const auto* info : phazite::getOwnDevices())
    {
        CAPTURE (std::string (info->name));
        SongWithDevice song (std::string (info->typeID).c_str());
        const auto editor = phazite::ui::createDeviceEditor (song.context, song.id);
        REQUIRE (editor != nullptr);

        for (auto* slider : phazite::test::findAll<juce::Slider> (*editor))
        {
            CAPTURE (slider->getTitle());
            CHECK (dynamic_cast<phazite::ui::ValueSlider*> (slider) != nullptr);
        }
    }
}

TEST_CASE ("Every knob of the Synth's editor is marked as able to show its own modulation, as the editor is made, and no knob of the "
           "Compressor's is")
{
    using phazite::devices::Compressor;
    using phazite::devices::Synth;

    // Every knob in a component and what it holds.
    const std::function<void (juce::Component&, std::vector<phazite::ui::Knob*>&)> collectKnobs =
        [&collectKnobs] (juce::Component& component, std::vector<phazite::ui::Knob*>& knobs)
    {
        if (auto* knob = dynamic_cast<phazite::ui::Knob*> (&component))
            knobs.push_back (knob);

        for (auto* child : component.getChildren())
            collectKnobs (*child, knobs);
    };

    const auto knobsOf = [&collectKnobs] (juce::Component& editor)
    {
        std::vector<phazite::ui::Knob*> knobs;
        collectKnobs (editor, knobs);
        return knobs;
    };

    // The Synth's: the lane is the device's, so that a page's pointers are all one length: every knob it built, set once,
    // before any slot routes anything to them (a new synth's first slot moves the cutoff alone), the matrix's Amount knobs
    // and those no slot can move among them, and still so once the editor is laid out.
    SongWithDevice synth (Synth::typeID);
    const auto synthEditor = phazite::ui::createDeviceEditor (phazite::makeDeviceHandle (*synth.song, synth.id));
    auto* synthBase = dynamic_cast<phazite::ui::DeviceEditorBase*> (synthEditor.get());
    REQUIRE (synthBase != nullptr);

    for (const auto* id : { "cutoff", "mod1Amount", "mod8Amount", "osc1Fine", "drive", "keyTracking", "env1Attack" })
    {
        CAPTURE (id);
        auto* knob = dynamic_cast<phazite::ui::Knob*> (synthBase->findControlForTests (id));
        REQUIRE (knob != nullptr);
        CHECK (knob->canShowOwnModulation());
    }

    for (const auto width : { 0, 1200, 600 })
    {
        CAPTURE (width);

        if (width > 0)
            synthEditor->setSize (width, 280);

        const auto knobs = knobsOf (*synthEditor);
        CHECK (knobs.size() > 20);

        for (const auto* knob : knobs)
        {
            CAPTURE (knob->getTitle());
            CHECK (knob->canShowOwnModulation());
        }
    }

    // The Compressor's: none, so that their pointers reach nearer the rim.
    SongWithDevice compressor (Compressor::typeID);
    const auto compressorEditor = phazite::ui::createDeviceEditor (phazite::makeDeviceHandle (*compressor.song, compressor.id));
    REQUIRE (compressorEditor != nullptr);
    compressorEditor->setSize (1200, 280);
    const auto knobs = knobsOf (*compressorEditor);
    CHECK_FALSE (knobs.empty());

    for (const auto* knob : knobs)
    {
        CAPTURE (knob->getTitle());
        CHECK_FALSE (knob->canShowOwnModulation());
    }
}

TEST_CASE ("Every one of Phazite's devices says its family, which colours its editor: an instrument the accent, an effect its own")
{
    // A new effect that said no family would be taken for an instrument, and get the accent, with nothing else failing.
    using phazite::ui::DeviceFamily;

    for (const auto* info : phazite::getOwnDevices())
    {
        CAPTURE (std::string (info->name));
        const auto isInstrument = info->kind == phazite::devices::DeviceKind::instrument;
        CHECK (isInstrument == (info->family == DeviceFamily::instrument));

        SongWithDevice song (std::string (info->typeID).c_str());
        const auto editor = phazite::ui::createDeviceEditor (phazite::makeDeviceHandle (*song.song, song.id));
        REQUIRE (editor != nullptr);
        const auto colour = phazite::ui::getFamilyColour (info->family, phazite::ui::ThemeName::dark);
        CHECK (colour.has_value() != isInstrument);
        CHECK (phazite::ui::getDeviceTint (*editor) == colour.value_or (phazite::ui::getPalette (*editor).accent));
    }
}

TEST_CASE ("An editor's page and part tabs are bare names: the one in front with a line on the side facing what it shows, a wash "
           "under the pointer and pressed, outlined with the keyboard focus")
{
    const auto p = phazite::ui::getPalette (phazite::ui::ThemeName::dark);

    // A tab painted alone over the surface, in a state.
    const auto paintTab = [&p] (juce::Button& tab)
    {
        juce::Image image (juce::Image::ARGB, tab.getWidth(), tab.getHeight(), true, juce::SoftwareImageType());
        juce::Graphics g (image);
        g.fillAll (p.surface);
        tab.paintEntireComponent (g, false);
        return image;
    };

    // Its line along its foot, under its name, facing what it shows under it.
    const auto checkTab = [&] (juce::Button& tab)
    {
        CAPTURE (tab.getButtonText());
        const auto middle = tab.getHeight() / 2;
        const auto x = 2; // inside its end, away from the name
        const auto onLine = juce::Point<int> (tab.getWidth() / 2, tab.getHeight() - 1);
        const auto otherSide = juce::Point<int> (tab.getWidth() - 1, middle);

        const auto at = [&] (bool front, juce::Button::ButtonState state)
        {
            tab.setToggleState (front, juce::dontSendNotification);
            tab.setState (state);
            return paintTab (tab);
        };

        const auto rest = at (false, juce::Button::buttonNormal);
        const auto inFront = at (true, juce::Button::buttonNormal);
        const auto over = at (false, juce::Button::buttonOver);
        const auto down = at (false, juce::Button::buttonDown);

        // No pill: in front, the surface beside its name; its line on its side and on no other.
        CHECK (rest.getPixelAt (x, middle) == p.surface);
        CHECK (inFront.getPixelAt (x, middle) == p.surface);
        CHECK (rest.getPixelAt (onLine.x, onLine.y) == p.surface);
        CHECK (inFront.getPixelAt (onLine.x, onLine.y) != p.surface);
        CHECK (inFront.getPixelAt (otherSide.x, otherSide.y) == p.surface);

        // Under the pointer the hover's wash, pressed the pressed one's.
        CHECK (over.getPixelAt (x, middle) != p.surface);
        CHECK (down.getPixelAt (x, middle) != p.surface);
        CHECK (down.getPixelAt (x, middle) != over.getPixelAt (x, middle));

        // The keyboard focus outlines it: its end's edge differs from the same tab without it.
        tab.setState (juce::Button::buttonNormal);
        tab.setToggleState (false, juce::dontSendNotification);
        tab.setWantsKeyboardFocus (true);
        tab.grabKeyboardFocus();
        REQUIRE (tab.hasKeyboardFocus (false));
        const auto focused = paintTab (tab);
        CHECK (focused.getPixelAt (0, middle) != rest.getPixelAt (0, middle));
        CHECK (focused.getPixelAt (x + 2, middle) == rest.getPixelAt (x + 2, middle)); // an outline, not a fill
        tab.giveAwayKeyboardFocus();
    };

    SUBCASE ("A layout's pages, too many for its bar")
    {
        using phazite::ui::DeviceLayout;
        juce::Component editor;
        juce::OwnedArray<juce::Component> contents;
        std::vector<DeviceLayout::Column> columns;

        for (const auto* name : { "Alpha Part", "Bravo Part", "Charlie Part", "Delta Part", "Echo Part" })
            columns.push_back (
                { { .title = name, .content = contents.add (new juce::Component()), .width = 200, .height = 120, .minimumHeight = 120 } });

        DeviceLayout layout (editor, std::move (columns));
        phazite::test::TestWindow window (editor, 220, 240);
        layout.layOut ({ 0, 0, 220, 240 });
        REQUIRE (layout.usesPages());
        REQUIRE (layout.getNumPagesInBar() > 0);
        checkTab (*layout.getPageTab (0));

        // The rest in the menu of a button at the bar's end, as a view's tools' More button: no tab.
        REQUIRE (layout.getMorePagesButton() != nullptr);
        CHECK (layout.getMorePagesButton()->isVisible());
        CHECK (dynamic_cast<phazite::ui::IconButton*> (layout.getMorePagesButton()) != nullptr);
        CHECK (phazite::ui::getButtonRole (*layout.getMorePagesButton()) != phazite::ui::ButtonRole::tab);
    }

    SUBCASE ("The saturator's parts under tabs")
    {
        SongWithDevice saturator (phazite::devices::Saturator::typeID);
        const auto editor = phazite::ui::createDeviceEditor (phazite::makeDeviceHandle (*saturator.song, saturator.id));
        auto& base = dynamic_cast<phazite::ui::DeviceEditorBase&> (*editor);
        phazite::test::TestWindow window (*editor, base.getWidthForHeight (0), base.getMinimumHeight());
        REQUIRE (base.getLayout().usesTabs (2));
        checkTab (*base.getLayout().getPartTab (2, 1));
    }
}

TEST_CASE ("An editor's modes are a choice: its options touch in one frame, the chosen one's chip inset from it")
{
    SongWithDevice song (phazite::devices::Compressor::typeID);
    const auto editor = phazite::ui::createDeviceEditor (phazite::makeDeviceHandle (*song.song, song.id));
    auto& base = dynamic_cast<phazite::ui::DeviceEditorBase&> (*editor);
    phazite::test::TestWindow window (*editor, 552, 268);
    auto* modes = base.getModeTabs();
    REQUIRE (modes != nullptr);
    REQUIRE (modes->getNumTabs() == 3);

    for (int mode = 1; mode < modes->getNumTabs(); ++mode)
    {
        CHECK (modes->getTab (mode).getX() == modes->getTab (mode - 1).getRight());
        CHECK (modes->getTab (mode).getY() == modes->getTab (mode - 1).getY());
    }

    // Painted over the surface: the frame round all of them, a gap of the chip's inset, then the chosen one's chip.
    const auto p = phazite::ui::getPalette (*modes);
    juce::Image image (juce::Image::ARGB, modes->getWidth(), modes->getHeight(), true, juce::SoftwareImageType());
    {
        juce::Graphics g (image);
        g.fillAll (p.surface);
        modes->paintEntireComponent (g, false);
    }

    const auto inset = (int) phazite::ui::ChoiceTint::chipInset;
    const auto frame = phazite::ui::getChoiceFrame (*modes);

    for (int mode = 0; mode < modes->getNumTabs(); ++mode)
    {
        CAPTURE (mode);
        auto& option = modes->getTab (mode);
        const auto chosen = option.getToggleState();
        const auto middle = option.getBounds().getCentreY();
        CHECK (image.getPixelAt (option.getBounds().getCentreX(), frame.getY()) != p.surface); // the frame's line along its top
        CHECK (image.getPixelAt (option.getBounds().getCentreX(), frame.getY() + inset - 1) == p.surface);
        CHECK ((image.getPixelAt (option.getX() + inset + 1, middle) != p.surface) == chosen); // the chip, inside its edge
    }

    CHECK (image.getPixelAt (frame.getX(), frame.getCentreY()) != p.surface);
    CHECK (image.getPixelAt (frame.getRight() - 1, frame.getCentreY()) != p.surface);
}

TEST_CASE ("A choice's buttons touch in one frame drawn round them all, the chosen one's chip inset from it")
{
    phazite::ui::LookAndFeel lookAndFeel; // Phazite's look, which draws a button by its role
    juce::LookAndFeel::setDefaultLookAndFeel (&lookAndFeel);
    const juce::ScopeGuard noLook { [] { juce::LookAndFeel::setDefaultLookAndFeel (nullptr); } };

    SongWithDevice song (phazite::devices::Compressor::typeID);
    const auto editor = phazite::ui::createDeviceEditor (phazite::makeDeviceHandle (*song.song, song.id));
    phazite::test::TestWindow window (*editor, 552, 268);
    auto choices = phazite::test::findAll<phazite::ui::ChoiceButtons> (*editor);
    choices.removeIf ([] (auto* choice) { return ! choice->isShowing(); });
    REQUIRE_FALSE (choices.isEmpty()); // its Character

    for (auto* choice : choices)
    {
        CAPTURE (choice->getTitle());
        REQUIRE (choice->getNumButtons() > 1);

        // No gaps between them: together they fill the frame, none over another.
        const auto frame = phazite::ui::getChoiceFrame (*choice);
        auto area = 0;

        for (int i = 0; i < choice->getNumButtons(); ++i)
            area += choice->getButton (i).getWidth() * choice->getButton (i).getHeight();

        CHECK (area == frame.getWidth() * frame.getHeight());
        phazite::test::checkChildrenApart (*choice);

        // Painted over the surface: the frame's line round them, a gap of the chip's inset inside it, and the chosen one's
        // chip; the others plain.
        const auto p = phazite::ui::getPalette (*choice);
        juce::Image image (juce::Image::ARGB, choice->getWidth(), choice->getHeight(), true, juce::SoftwareImageType());
        {
            juce::Graphics g (image);
            g.fillAll (p.surface);
            choice->paintEntireComponent (g, false);
        }

        CHECK (image.getPixelAt (frame.getX(), frame.getCentreY()) != p.surface);
        CHECK (image.getPixelAt (frame.getRight() - 1, frame.getCentreY()) != p.surface);
        CHECK (image.getPixelAt (frame.getCentreX(), frame.getY()) != p.surface);
        CHECK (image.getPixelAt (frame.getCentreX(), frame.getBottom() - 1) != p.surface);
        auto chosen = 0;

        for (int i = 0; i < choice->getNumButtons(); ++i)
        {
            CAPTURE (i);
            const auto option = choice->getButton (i).getBounds();
            const auto inset = (int) phazite::ui::ChoiceTint::chipInset;
            const auto on = choice->getButton (i).getToggleState();
            chosen += on ? 1 : 0;
            CHECK (image.getPixelAt (option.getX() + inset - 1, option.getCentreY()) == p.surface); // the inset, clear
            CHECK ((image.getPixelAt (option.getX() + inset + 1, option.getCentreY()) != p.surface) == on);
        }

        CHECK (chosen == 1);
    }
}

TEST_CASE ("Every device's editor rests while nothing it shows moves, and shows a value as it changes")
{
    // Their pictures once repainted at each tick of the displays' ticker, 30 times a second, with nothing playing and nothing
    // turned (docs/archive/performance-audit.md, section 8).
    juce::SharedResourcePointer<phazite::ui::DisplayTicker> ticker;
    const auto tick = [&ticker] (int times)
    {
        for (int i = 0; i < times; ++i)
            ticker->tickNow();
    };

    for (const auto* info : phazite::getOwnDevices())
    {
        CAPTURE (std::string (info->name));
        SongWithDevice song (std::string (info->typeID).c_str());
        auto editor = phazite::ui::createDeviceEditor (phazite::makeDeviceHandle (*song.song, song.id));
        REQUIRE (editor != nullptr);

        {
            phazite::test::TestWindow window (*editor, std::max (1200, editor->getWidth()), std::max (700, editor->getHeight()));

            // Long enough for what falls back to rest: a compressor's dot falls from its lowest level shown to silence.
            tick (200);
            window.takeRepaintedArea();
            tick (30);
            CHECK (window.takeRepaintedArea().isEmpty());

            // A value turned elsewhere (automation, say), other than the mix, which the header shows, and one the editor has a
            // control for now (the drum sampler's show its selected pad's): its control at least shows it.
            const auto* base = dynamic_cast<const phazite::ui::DeviceEditorBase*> (editor.get());
            const auto shown = std::find_if (info->parameters.begin(), info->parameters.end(),
                                             [base] (const auto& parameter)
                                             {
                                                 return parameter.id != phazite::devices::mixParameterID
                                                        && (base == nullptr || base->findControlForTests (parameter.id) != nullptr);
                                             });
            REQUIRE (shown != info->parameters.end());
            const phazite::ParameterRef parameter { song.id, juce::String (shown->id.data(), shown->id.size()) };
            REQUIRE (phazite::describeParameter (*song.song, parameter).has_value());
            phazite::test::setValueAsControl (
                *song.song, parameter, juce::approximatelyEqual (shown->defaultValue, shown->maximum) ? shown->minimum : shown->maximum);
            tick (1);
            CHECK_FALSE (window.takeRepaintedArea().isEmpty());
        }

        editor = nullptr; // before its song
    }
}

TEST_CASE ("A graph's curve is one line from end to end, through the level at each step")
{
    // Every point began a path of its own (Path::isEmpty() holds until a path has a line), so that no graph drew its line,
    // and a wash under one was a wedge from its last point (2026-11-01, the multiband's curve).
    const juce::Rectangle<float> area (10.0f, 20.0f, 100.0f, 50.0f);
    const auto curve = phazite::ui::graph::makeCurve (area, [] (float x) { return x < 60.0f ? 70.0f : 20.0f; }, 1.0f);
    juce::Path::Iterator element (curve);
    int starts = 0, lines = 0;

    while (element.next())
    {
        if (element.elementType == juce::Path::Iterator::startNewSubPath)
            ++starts;
        else if (element.elementType == juce::Path::Iterator::lineTo)
            ++lines;
    }

    CHECK (starts == 1);
    CHECK (lines == 100);
    CHECK (curve.getBounds() == area);

    // Under it, the area below the line: low to the left, high to the right.
    auto wash = curve;
    wash.lineTo (area.getBottomRight());
    wash.lineTo (area.getBottomLeft());
    wash.closeSubPath();
    CHECK (! wash.contains (30.0f, 60.0f));
    CHECK (wash.contains (90.0f, 30.0f));
}

TEST_CASE ("A device's layout narrows its graphs first, then shows its columns in pages named by them, every part under its title")
{
    using phazite::ui::DeviceLayout;
    juce::Component editor, graph, knobs, more, other;
    DeviceLayout layout (editor, { { { .title = "Graph",
                                       .content = &graph,
                                       .width = 300,
                                       .height = 200,
                                       .minimumHeight = 120,
                                       .grows = true,
                                       .minimumWidth = 200 } },
                                   { { .title = "Knobs", .content = &knobs, .width = 160, .height = 96, .minimumHeight = 96 },
                                     { .title = "More", .content = &more, .width = 160, .height = 72, .minimumHeight = 72 } },
                                   { { .title = "Other", .content = &other, .width = 200, .height = 120, .minimumHeight = 120 } } });
    constexpr int gap = phazite::ui::Space::m; // between columns
    CHECK (layout.getWidth() == 300 + 160 + 200 + 2 * gap);
    CHECK (layout.getNarrowestWidth() == 200 + 160 + 200 + 2 * gap);

    // A little narrower than its columns side by side: the graph narrows, the others keep their widths; no pages.
    layout.layOut ({ 0, 0, 600, 240 });
    CHECK_FALSE (layout.usesPages());
    CHECK (graph.getWidth() == 600 - 160 - 200 - 2 * gap);
    CHECK (knobs.getWidth() == 160);
    CHECK (other.isVisible());

    // Narrower, in a short area: pages, as many columns on each as fit, named by their first parts.
    layout.layOut ({ 0, 0, 400, 240 });
    REQUIRE (layout.usesPages());
    CHECK (layout.getNumPages() == 2);
    CHECK (layout.getPageName (0) == juce::String::fromUTF8 ("Graph \xc2\xb7 Knobs"));
    CHECK (layout.getPageName (1) == "Other");
    CHECK (graph.isVisible());
    CHECK_FALSE (other.isVisible());
    CHECK (layout.getMinimumHeightForWidth (400) > layout.getMinimumHeight()); // its pages' bar
    CHECK (layout.getMinimumHeightForWidth (600) == layout.getMinimumHeight());

    // The bar of pages over the parts, each part under its title still (the owner, 2026-11-06: every block names itself).
    CHECK (graph.getY() == DeviceLayout::pageBarHeight + phazite::ui::Space::xs + DeviceLayout::titleHeight);
    CHECK (knobs.getY() == graph.getY());
    CHECK (more.getY() >= knobs.getBottom() + DeviceLayout::titleHeight);

    // Its other page shows in its place.
    layout.showPage (1);
    CHECK (other.isVisible());
    CHECK_FALSE (graph.isVisible());
    CHECK_FALSE (knobs.isVisible());

    // In a taller area as narrow, its columns wrap into rows instead, every part showing.
    layout.layOut ({ 0, 0, 400, 600 });
    CHECK_FALSE (layout.usesPages());
    CHECK (graph.isVisible());
    CHECK (other.isVisible());
    CHECK (other.getY() > graph.getBottom());
}

TEST_CASE ("A pinned column leads every page of a device's layout, without naming any; a column's name names its page")
{
    using phazite::ui::DeviceLayout;
    juce::Component editor, picker, first, second;
    DeviceLayout layout (
        editor, { { { .title = "Band", .content = &picker, .width = 72, .height = 200, .minimumHeight = 200 } },
                  { { .title = "First", .content = &first, .width = 300, .height = 200, .minimumHeight = 150, .grows = true } },
                  { { .title = "Second part", .content = &second, .width = 300, .height = 200, .minimumHeight = 150, .grows = true } } });
    layout.setPinned (0);
    layout.setColumnName (2, "Second");
    CHECK (layout.getMinimumWidth() == 72 + phazite::ui::Space::m + 300);

    layout.layOut ({ 0, 0, 400, 240 });
    REQUIRE (layout.getNumPages() == 2);
    CHECK (layout.getPageName (0) == "First");
    CHECK (layout.getPageName (1) == "Second");
    CHECK (picker.isVisible());
    CHECK (first.isVisible());
    CHECK_FALSE (second.isVisible());

    layout.showPage (1);
    CHECK (picker.isVisible());
    CHECK (second.isVisible());
    CHECK_FALSE (first.isVisible());
    CHECK (second.getX() > picker.getRight());
}

TEST_CASE ("A layout's pages' bar shows whole the tabs that fit and the page shown, lit, and the other pages in its More button's menu")
{
    // The tabs once shrank to the room left, down to nothing: in a narrow dock a page's name was cut, and the last ones vanished.
    const phazite::test::ScopedDisplay display; // JUCE places a menu on its display
    using phazite::ui::DeviceLayout;
    juce::Component editor;
    juce::OwnedArray<juce::Component> contents;
    std::vector<DeviceLayout::Column> columns;
    const juce::StringArray names { "Alpha Part", "Bravo Part", "Charlie Part", "Delta Part", "Echo Part" };

    for (const auto& name : names)
        columns.push_back (
            { { .title = name, .content = contents.add (new juce::Component()), .width = 200, .height = 120, .minimumHeight = 120 } });

    DeviceLayout layout (editor, std::move (columns));
    phazite::test::TestWindow window (editor, 220, 240);
    layout.layOut ({ 0, 0, 220, 240 });
    REQUIRE (layout.getNumPages() == 5);
    const auto inBar = layout.getNumPagesInBar();
    REQUIRE (inBar >= 1);
    REQUIRE (inBar < 5);

    // Each tab in the bar whole, as wide as its name at least; the others hidden; the More button at the bar's right end, as a
    // view's tools' More button is named.
    const auto font = juce::Font (juce::FontOptions (phazite::ui::TextSize::small));
    auto* more = layout.getMorePagesButton();
    REQUIRE (more != nullptr);
    CHECK (more->isVisible());
    CHECK (more->getTitle() == "More");
    CHECK (more->getRight() == 220);
    CHECK_FALSE (more->getToggleState());

    for (int page = 0; page < 5; ++page)
    {
        CAPTURE (page);
        auto* tab = layout.getPageTab (page);
        REQUIRE (tab != nullptr);
        CHECK (tab->isVisible() == (page < inBar));
        CHECK (tab->getTitle() == names[page]);
        CHECK (tab->getToggleState() == (page == 0));

        if (page < inBar)
        {
            CHECK ((float) tab->getWidth() >= juce::GlyphArrangement::getStringWidth (font, names[page]));
            CHECK (tab->getRight() <= more->getX());
        }
    }

    // Its menu: the hidden pages in order, none ticked.
    const auto describe = [&layout]
    {
        juce::StringArray items;
        const auto menu = layout.getMorePagesMenu();

        for (juce::PopupMenu::MenuItemIterator item (menu); item.next();)
            items.add (item.getItem().text + (item.getItem().isTicked ? " (ticked)" : ""));

        return items;
    };

    juce::StringArray hidden;

    for (int page = inBar; page < 5; ++page)
        hidden.add (names[page]);

    CHECK (describe() == hidden);

    // Choosing the last shows its parts; its tab shows, lit, before the button, in the place of the last tab before it, and
    // the menu holds the pages whose tabs don't show.
    auto menu = layout.getMorePagesMenu();
    juce::PopupMenu::MenuItemIterator last (menu);
    const juce::PopupMenu::Item* chosen = nullptr;

    while (last.next())
        chosen = &last.getItem();

    REQUIRE (chosen != nullptr);
    REQUIRE (chosen->action != nullptr);
    chosen->action();
    CHECK (layout.getShownPage() == 4);
    CHECK (contents[4]->isVisible());
    CHECK_FALSE (contents[0]->isVisible());
    auto* echo = layout.getPageTab (4);
    CHECK (echo->isVisible());
    CHECK (echo->getToggleState());
    CHECK (echo->getRight() <= more->getX());
    CHECK (more->getRight() == 220);
    CHECK_FALSE (more->getToggleState());
    const auto inBarNow = layout.getNumPagesInBar();
    CHECK (inBarNow <= inBar);
    hidden.clearQuick();

    for (int page = 0; page < 4; ++page)
    {
        CAPTURE (page);
        CHECK (layout.getPageTab (page)->isVisible() == (page < inBarNow));
        CHECK_FALSE (layout.getPageTab (page)->getToggleState());

        if (page < inBarNow)
            CHECK (layout.getPageTab (page)->getRight() <= echo->getX());
        else
            hidden.add (names[page]);
    }

    CHECK (describe() == hidden);

    // The keyboard reaches every page: the arrows along the bar's tabs, the one shown among them, to the More button, whose
    // menu Space shows.
    const auto press = [] (juce::Component& tab, int key) { return tab.keyPressed (juce::KeyPress (key)); };
    std::vector<juce::Button*> bar;

    for (int page = 0; page < 5; ++page)
        if (layout.getPageTab (page)->isVisible())
            bar.push_back (layout.getPageTab (page));

    bar.push_back (more);
    bar.front()->grabKeyboardFocus();
    REQUIRE (bar.front()->hasKeyboardFocus (false));

    for (size_t n = 1; n < bar.size(); ++n)
    {
        CHECK (press (*bar[n - 1], juce::KeyPress::rightKey));
        CHECK (bar[n]->hasKeyboardFocus (false));
    }

    press (*more, juce::KeyPress::leftKey);
    CHECK (echo->hasKeyboardFocus (false));
    more->grabKeyboardFocus();
    REQUIRE (juce::Component::getCurrentlyModalComponent() == nullptr);
    CHECK (press (*more, juce::KeyPress::spaceKey));
    phazite::test::dispatchPendingMessages(); // a button's click by a key comes as a message
    // The menu is up, unless JUCE has already taken it down again: its window's timer does that where the program isn't the
    // foreground one, which a test on a machine without a screen never is (this check failed so once under CI's linux-asan,
    // 2026-11-22, as the right-click's below did before it).
    CHECK ((juce::Component::getCurrentlyModalComponent() != nullptr || ! juce::Process::isForegroundProcess()));
    juce::PopupMenu::dismissAllActiveMenus();
    phazite::test::dispatchPendingMessages();

    // A page of the bar shown by its tab: the last page's tab hidden again, the leading tabs as before.
    layout.getPageTab (0)->triggerClick();
    phazite::test::dispatchPendingMessages();
    CHECK (layout.getShownPage() == 0);
    CHECK (layout.getNumPagesInBar() == inBar);
    CHECK_FALSE (echo->isVisible());

    // With room for every tab, no More button.
    juce::Component wideEditor, a, b;
    DeviceLayout wide (wideEditor, { { { .title = "A", .content = &a, .width = 200, .height = 120, .minimumHeight = 120 } },
                                     { { .title = "B", .content = &b, .width = 200, .height = 120, .minimumHeight = 120 } } });
    wide.layOut ({ 0, 0, 300, 240 });
    REQUIRE (wide.getNumPages() == 2);
    CHECK (wide.getNumPagesInBar() == 2);
    CHECK_FALSE (wide.getMorePagesButton()->isVisible());
    CHECK (wide.getPageTab (1)->isVisible());
}

TEST_CASE ("A part's switch shows at the end of its tabs' row where its column shows its parts under tabs, the shown part's alone, "
           "and switches it there, one undo step")
{
    // It once stood inside its tab, where a click beside it showed the part and one on it switched it: two actions in a tab.
    using phazite::devices::Age;
    phazite::test::TestSong song;
    auto& s = *phazite::findSong (song.context);
    const auto age = song.addEffect (song.firstTrack, Age::typeID);
    auto editor = phazite::ui::createDeviceEditor (phazite::getDeviceHandle (song.context, age));
    auto* base = dynamic_cast<phazite::ui::DeviceEditorBase*> (editor.get());
    REQUIRE (base != nullptr);

    // As short as it goes: a column's parts under tabs, the first with a switch at its title and another beside it.
    phazite::test::TestWindow window (*editor, base->getWidthForHeight (0), base->getMinimumHeight());
    auto& layout = base->getLayout();
    auto column = -1, band = -1, quality = -1;

    for (int c = 0; c < layout.getNumColumns() && column < 0; ++c)
        if (layout.usesTabs (c) && layout.getNumParts (c) > 1)
            for (int p = 0; p < layout.getNumParts (c) && column < 0; ++p)
                if (layout.getTitleSwitch (c, p) != nullptr)
                {
                    column = c;
                    band = p;
                    quality = p == 0 ? 1 : 0;
                }

    REQUIRE (column >= 0);
    phazite::test::checkChildrenApart (*editor);

    auto* tab = layout.getPartTab (column, band);
    auto* otherTab = layout.getPartTab (column, quality);
    auto* partSwitch = layout.getTitleSwitch (column, band);
    REQUIRE (tab != nullptr);
    REQUIRE (otherTab != nullptr);

    // The parameter it switches, by the control the editor finds for it.
    std::string_view switchedID;
    juce::String switchedName;

    for (const auto& parameter : Age::info.parameters)
        if (base->findControlForTests (parameter.id) == partSwitch)
        {
            switchedID = parameter.id;
            switchedName = phazite::toString (parameter.name);
        }

    REQUIRE (! switchedID.empty());
    layout.showPart (column, band);
    CHECK (partSwitch->getParentComponent() == editor.get());
    CHECK (partSwitch->isShowing());
    CHECK (partSwitch->getTitle() == switchedName);
    CHECK (phazite::ui::ParameterMenuClicks::getMenuOf (*partSwitch).getNumItems() > 0); // a right-click's menu: Automate, Modulate

    // At the row's right end, in no tab; the tabs before it.
    const auto switchBounds = partSwitch->getBounds();
    CHECK_FALSE (switchBounds.intersects (tab->getBounds()));
    CHECK_FALSE (switchBounds.intersects (otherTab->getBounds()));
    CHECK (switchBounds.getCentreY() == tab->getBounds().getCentreY());
    CHECK (std::max (tab->getRight(), otherTab->getRight()) <= switchBounds.getX());

    // A click on the switch switches its part, one undo step, and leaves the part shown as it was.
    const phazite::ParameterRef parameter { age, phazite::toString (switchedID) };
    const auto before = phazite::getValueSetByHand (s, parameter);
    s.getHistory().clear();
    phazite::test::Mouse (*partSwitch).click (partSwitch->getLocalBounds().getCentre());
    CHECK (phazite::getValueSetByHand (s, parameter) != doctest::Approx (before));
    CHECK (phazite::describeUndo (&s) == "Undo Change " + switchedName);
    CHECK (layout.getShownPart (column) == band);

    // Off, its tab's name is faint, as its title would be, while another part shows, whose own switch shows instead.
    if (phazite::getValueSetByHand (s, parameter) > 0.5f)
        phazite::test::Mouse (*partSwitch).click (partSwitch->getLocalBounds().getCentre());

    CHECK (phazite::getValueSetByHand (s, parameter) < 0.5f);
    CHECK (layout.isPartOff (column, band));
    CHECK_FALSE (layout.isPartOff (column, quality));
    const auto value = phazite::getValueSetByHand (s, parameter);
    phazite::test::Mouse (*otherTab).click (otherTab->getLocalBounds().getCentre());
    CHECK (layout.getShownPart (column) == quality);
    CHECK_FALSE (partSwitch->isVisible());
    CHECK (phazite::getValueSetByHand (s, parameter) == doctest::Approx (value));

    // Tall enough for its parts stacked: the switch at its title's right end.
    editor->setSize (base->getWidthForHeight (0), base->getHeightForWidth (base->getWidthForHeight (0)));
    CHECK_FALSE (layout.usesTabs (column));
    CHECK (partSwitch->getParentComponent() == editor.get());
    CHECK (partSwitch->isShowing());
    phazite::test::checkChildrenApart (*editor);
    editor = nullptr; // before its song
}

TEST_CASE ("Every editor's parts are titled in Title Case, as the look's section titles are, and named so where they show alone")
{
    // The frame drew them in capitals (docs/vscode-look.md: section titles in Title Case, as the Modern UI writes them).
    const juce::StringArray smallWords { "a", "an", "and", "as", "at", "by", "for", "from", "in", "of", "on", "or", "the", "to", "with" };
    const auto isTitleCase = [&smallWords] (const juce::String& title)
    {
        const auto words = juce::StringArray::fromTokens (title, " ", "");

        for (int w = 0; w < words.size(); ++w)
        {
            const auto& word = words[w];

            if (w > 0 && smallWords.contains (word.toLowerCase()))
            {
                if (word != word.toLowerCase())
                    return false;
            }
            else if (juce::CharacterFunctions::isLetter (word[0]) && ! juce::CharacterFunctions::isUpperCase (word[0]))
            {
                return false;
            }
        }

        return title.isNotEmpty();
    };

    CHECK (isTitleCase ("Sub and Noise"));
    CHECK (isTitleCase ("LFO 1"));
    CHECK_FALSE (isTitleCase ("Sub And Noise"));
    CHECK_FALSE (isTitleCase ("filter"));

    for (const auto* info : phazite::getOwnDevices())
    {
        CAPTURE (std::string (info->name));
        SongWithDevice song (std::string (info->typeID).c_str());
        auto editor = phazite::ui::createDeviceEditor (phazite::makeDeviceHandle (*song.song, song.id));
        REQUIRE (editor != nullptr);

        if (const auto* base = dynamic_cast<const phazite::ui::DeviceEditorBase*> (editor.get()))
        {
            const auto checkLayout = [&isTitleCase] (const phazite::ui::DeviceLayout& layout)
            {
                for (int column = 0; column < layout.getNumColumns(); ++column)
                {
                    for (int part = 0; part < layout.getNumParts (column); ++part)
                    {
                        // A part without a title (a picture, the EQ's graph with its band's row) has no title row to case.
                        CAPTURE (layout.getTitle (column, part));
                        CHECK ((layout.getTitle (column, part).isEmpty() || isTitleCase (layout.getTitle (column, part))));

                        // What names it where it shows alone, on a tab or a page, titled or not (Part::withName()), which
                        // its content's title for a screen reader may say at more length.
                        CAPTURE (layout.getPartName (column, part));
                        CHECK (isTitleCase (layout.getPartName (column, part)));
                    }
                }
            };

            for (int view = 0; view < base->getNumViews(); ++view)
                checkLayout (base->getViewLayout (view));

            if (const auto* corner = base->getCorner())
                checkLayout (*corner);
        }

        editor = nullptr; // before its song
    }
}

TEST_CASE ("A right-click on a switch, a list, a choice's button or tab, or a part's switch shows its parameter's menu, a knob's "
           "but for Type a Value...; a left click still switches or chooses, one undo step")
{
    const phazite::test::ScopedDisplay display; // JUCE places a menu on its display
    juce::SharedResourcePointer<phazite::ui::DisplayTicker> ticker;
    using phazite::devices::Compressor;
    using phazite::devices::Saturator;
    phazite::test::TestSong song;
    auto& s = *phazite::findSong (song.context);
    const auto track = song.firstTrack;
    const auto compressor = song.addEffect (track, Compressor::typeID);
    const auto saturator = song.addEffect (track, Saturator::typeID);

    phazite::ui::CompressorEditor compressorEditor (phazite::getDeviceHandle (song.context, compressor));
    phazite::test::TestWindow compressorWindow (compressorEditor, compressorEditor.getWidth(), compressorEditor.getHeight());
    auto saturatorEditor = phazite::ui::createDeviceEditor (phazite::getDeviceHandle (song.context, saturator));
    REQUIRE (saturatorEditor != nullptr);
    phazite::test::TestWindow saturatorWindow (*saturatorEditor, saturatorEditor->getWidth(), saturatorEditor->getHeight());
    auto* saturatorBase = dynamic_cast<phazite::ui::DeviceEditorBase*> (saturatorEditor.get());
    REQUIRE (saturatorBase != nullptr);

    // A toggle and a list as a grid of a device's controls has them (ParameterControls), and a knob, to compare menus with.
    juce::Component holder;
    juce::ToggleButton toggle;
    phazite::ui::ToggleAttachment toggleAttachment (toggle);
    toggleAttachment.setParameter (phazite::getParameter (song.context, { saturator, "band" }));
    juce::ComboBox box;
    phazite::ui::ChoiceAttachment boxAttachment (box);
    boxAttachment.setParameter (phazite::getParameter (song.context, { compressor, "character" }));
    phazite::ui::Knob knob ("Attack", 0.0);
    phazite::ui::ParameterAttachment knobAttachment (knob);
    knobAttachment.setParameter (phazite::getParameter (song.context, { compressor, "attack" }));
    holder.addAndMakeVisible (toggle);
    holder.addAndMakeVisible (box);
    holder.addAndMakeVisible (knob);
    toggle.setBounds (10, 10, 30, 30);
    box.setBounds (60, 10, 120, 30);
    knob.setBounds (200, 10, 40, 40);
    phazite::test::TestWindow holderWindow (holder, 260, 60);

    auto* characters = dynamic_cast<phazite::ui::ChoiceButtons*> (compressorEditor.findControlForTests ("character"));
    REQUIRE (characters != nullptr);
    auto* partSwitch = saturatorBase->findControlForTests ("band");
    REQUIRE (partSwitch != nullptr);
    auto* autoMakeup = compressorEditor.findControlForTests ("autoMakeup");
    REQUIRE (autoMakeup != nullptr);

    struct Kind
    {
        const char* what;
        juce::Component* control;
        phazite::ParameterRef parameter;
        float clickedTo; // what a left click sets it to
    };

    // The mode's tab last: Duck's page hides Compress's controls.
    const std::vector<Kind> kinds {
        { "a juce::ToggleButton (ToggleAttachment)", &toggle, { saturator, "band" }, 1.0f },
        { "a list (ChoiceAttachment)", &box, { compressor, "character" }, 2.0f },
        { "a switch (ParameterSwitch)", autoMakeup, { compressor, "autoMakeup" }, 1.0f },
        { "a choice's button (ChoiceButtons)", &characters->getButton (1), { compressor, "character" }, 1.0f },
        { "a part's switch", partSwitch, { saturator, "band" }, 0.0f },
        { "a mode's tab (ChoiceTabs)", &compressorEditor.getModeTab (1), { compressor, "mode" }, 1.0f },
    };

    for (const auto& kind : kinds)
    {
        CAPTURE (std::string (kind.what));
        REQUIRE (kind.control->isShowing());
        REQUIRE (juce::Component::getCurrentlyModalComponent() == nullptr); // no menu left open
        auto* top = kind.control->getTopLevelComponent();
        auto* hit = top->getComponentAt (top->getLocalPoint (kind.control, kind.control->getLocalBounds().getCentre()));
        CAPTURE (hit != nullptr ? hit->getTitle() + " / " + hit->getName() : juce::String ("nothing"));
        REQUIRE ((hit == kind.control || kind.control->isParentOf (hit))); // a click at its middle reaches it
        auto handle = phazite::getParameter (song.context, kind.parameter);
        REQUIRE (handle.exists());
        const auto valueOf = [&s, &kind] { return phazite::getValueSetByHand (s, kind.parameter); };
        s.getHistory().clear();

        // The knob's menu less its first two items (Type a Value... and the line under it), under the parameter's name.
        auto menu = phazite::ui::ParameterMenuClicks::getMenuOf (*kind.control);
        auto knobItems = describeItems (knobAttachment.getMenu());
        REQUIRE (knobItems.size() > 2);
        CHECK (knobItems[0] == juce::String ("Type a Value..."));
        knobItems.removeRange (0, 2);
        CHECK (describeItems (menu) == knobItems);
        CHECK (getHeader (menu) == handle.getName());
        CHECK (phazite::test::findMenuItem (menu, { "Type a Value..." }) == nullptr);
        REQUIRE (phazite::test::findMenuItem (menu, { "Delete Automation" }) != nullptr);
        CHECK_FALSE (phazite::test::findMenuItem (menu, { "Delete Automation" })->isEnabled);

        // A right-click shows it, and changes nothing.
        const auto before = valueOf();
        phazite::test::Mouse mouse (*kind.control);
        mouse.click (kind.control->getLocalBounds().getCentre(), juce::ModifierKeys::rightButtonModifier);
        // The menu is up, unless JUCE has already taken it down again: its window's timer does that where the program isn't
        // the foreground one, which a test on a machine without a screen never is (the EQ's case failed so once on Linux CI,
        // 2026-11-19: its picture takes longest to paint, and the timer came first).
        CHECK ((juce::Component::getCurrentlyModalComponent() != nullptr || ! juce::Process::isForegroundProcess()));
        juce::PopupMenu::dismissAllActiveMenus();
        phazite::test::dispatchPendingMessages();
        CHECK (valueOf() == doctest::Approx (before));
        CHECK_FALSE (s.getHistory().canUndo());
        CHECK_FALSE (box.isPopupActive());

        // The switch shows the value set by hand, which nothing moves here. A control follows a change made elsewhere (an
        // earlier round's click on another control of the same parameter) at the displays' next tick: ticked here, as a
        // release build runs this whole case within one frame (CI's linux-release job read the part's switch before any
        // tick).
        ticker->tickNow();

        if (auto* button = dynamic_cast<juce::Button*> (kind.control); button != nullptr && button->getClickingTogglesState())
            CHECK (button->getToggleState() == (valueOf() > 0.5f));

        // Automate shows its lane; Delete Automation, enabled while it has automation, takes it away.
        REQUIRE (phazite::test::runMenuItem (menu, { "Automate" }));
        const auto lanes = phazite::getAutomationLanes (song.context, track);
        CHECK (std::any_of (lanes.begin(), lanes.end(), [&kind] (const auto& lane) { return lane.parameter == kind.parameter; }));
        phazite::addAutomationPoint (song.context, kind.parameter, { phazite::BeatPosition(), 0.0f });
        CHECK (phazite::isAutomated (handle));
        menu = phazite::ui::ParameterMenuClicks::getMenuOf (*kind.control);
        REQUIRE (phazite::test::runMenuItem (menu, { "Delete Automation" }));
        CHECK_FALSE (phazite::isAutomated (handle));

        // Modulate > New LFO modulates it.
        const auto modulationsBefore = phazite::getModulations (handle).size();
        REQUIRE (phazite::test::runMenuItem (menu, { "Modulate", "New LFO" }));
        CHECK (phazite::getModulations (handle).size() == modulationsBefore + 1);

        // Undone, so that what follows clicks a parameter that nothing moves: a moved one's value is what the engine played
        // last, which plays no blocks here.
        phazite::undo (s);
        CHECK (phazite::getModulations (handle).size() == modulationsBefore);

        // A left click switches it or chooses, as one undo step; a list's opens its own popup, from which a choice is one step.
        s.getHistory().clear();
        phazite::test::UndoCheck undo (song.context);

        if (kind.control == &box)
        {
            mouse.click (box.getLocalBounds().getCentre());
            CHECK (box.isPopupActive());
            phazite::test::dispatchPendingMessages(); // JUCE shows it a message later
            juce::PopupMenu::dismissAllActiveMenus();
            phazite::test::dispatchPendingMessages();
            undo.check ("a choice from the list", [&box] { box.setSelectedItemIndex (2, juce::sendNotificationSync); });
        }
        else
        {
            undo.check ("a click", [&mouse, &kind] { mouse.click (kind.control->getLocalBounds().getCentre()); });
        }

        CHECK (undo.getNumSteps() == 1);
        CHECK (valueOf() == doctest::Approx (kind.clickedTo));
        CHECK_FALSE (phazite::Gesture::isInProgress (s));
    }
}

TEST_CASE ("A switch that a lane moves shows the lane's value as the song plays, as a knob shows its own")
{
    using phazite::devices::Saturator;
    phazite::test::TestSong song;
    song.setTempo (120.0);
    const auto track = song.firstTrack;
    song.addMidiClip (track, 0.0, 16.0);
    const auto saturator = song.addEffect (track, Saturator::typeID);
    const phazite::ParameterRef band { saturator, "band" };
    song.setParameter (saturator, "band", 0.0f);

    // Off for the first two beats, on from there.
    song.addAutomation (band, { { phazite::BeatPosition(), 0.0f },
                                { phazite::BeatPosition::fromBeats (1.99), 0.0f },
                                { phazite::BeatPosition::fromBeats (2.0), 1.0f },
                                { phazite::BeatPosition::fromBeats (16.0), 1.0f } });

    auto editor = phazite::ui::createDeviceEditor (phazite::getDeviceHandle (song.context, saturator));
    REQUIRE (editor != nullptr);
    phazite::test::TestWindow window (*editor, editor->getWidth(), editor->getHeight());
    auto* base = dynamic_cast<phazite::ui::DeviceEditorBase*> (editor.get());
    REQUIRE (base != nullptr);
    auto* partSwitch = dynamic_cast<juce::Button*> (base->findControlForTests ("band"));
    REQUIRE (partSwitch != nullptr);
    REQUIRE (partSwitch->isShowing());
    juce::SharedResourcePointer<phazite::ui::DisplayTicker> ticker;

    phazite::test::EnginePlayback playback;
    song.run ("transport.playStop");
    playback.play (0.5); // to beat 1
    ticker->tickNow();
    CHECK_FALSE (partSwitch->getToggleState());

    playback.play (1.0); // to beat 3
    ticker->tickNow();
    CHECK (partSwitch->getToggleState());
    song.run ("transport.playStop");
}
