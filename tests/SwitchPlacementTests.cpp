// SPDX-License-Identifier: AGPL-3.0-or-later
// Where the on/off switch's key sits (ui/components/PowerSwitch.h: getSwitchKey()) in every place a switch shows: a track's
// header beside its arm, a mixer strip, the inspector, the Devices view's slots, the mixer's slots, a container's chains, a
// device's parts' title rows, the FM's operators' rows and a modulator's title row. The owner (2026-12-20): drawn as large as
// it takes clicks, on a track it overshadowed the arm and touched what was round it.
#include "AppScreen.h"
#include "UiTestHelpers.h"
#include "devices/fm/FmSynth.h"
#include "model/arrangement/PlaylistModel.h"
#include "model/arrangement/TrackColours.h"
#include "model/devices/internal/DeviceHandle.h"
#include "model/mixer/ContainerModel.h"
#include "model/modulation/ModulationModel.h"
#include "ui/components/ArmButton.h"
#include "ui/components/PowerSwitch.h"
#include "ui/components/TrackSwitch.h"
#include "ui/devices/DrumSamplerEditor.h"
#include "ui/devices/EqEditor.h"
#include "ui/devices/FmEditor.h"
#include "ui/devices/ModulatorEditor.h"
#include "ui/devices/MultibandEditor.h"
#include "ui/mixer/ContainerEditor.h"
#include "ui/mixer/DevicesView.h"
#include "ui/mixer/Inspector.h"
#include "ui/mixer/MixerView.h"
#include "ui/mixer/StripParts.h"
#include "ui/playlist/Playlist.h"
#include "ui/playlist/TrackHeader.h"
#include "ui/playlist/TrackHeights.h"
#include "ui/theme/DesignTokens.h"
#include "ui/theme/Materials.h"
#include "ui/theme/TrackHue.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace
{
using namespace phazite::test;
namespace ui = phazite::ui;

phazite::DeviceID addDevice (phazite::Song& song, phazite::TrackID track, const juce::String& name, phazite::ProjectContext& context)
{
    for (const auto& type : phazite::getDeviceTypes (context))
    {
        if (type.isBuiltIn && type.name == name)
        {
            const auto device = phazite::addDeviceTo (song, track, type, nullptr);
            REQUIRE (device.isValid());
            return device;
        }
    }

    FAIL ("no device named " << name);
    return {};
}

bool isSwitch (const juce::Component& c)
{
    // A track's, a chain's, a drum pad's and a Multiband band's keys for mute and solo are each a MuteSoloSwitch.
    return dynamic_cast<const ui::PowerSwitch*> (&c) != nullptr || dynamic_cast<const ui::MuteSoloSwitch*> (&c) != nullptr;
}

// Whatever a user reads or clicks: a button, a knob, a field, a list, a label.
bool isControl (const juce::Component& c)
{
    return dynamic_cast<const juce::Button*> (&c) != nullptr || dynamic_cast<const juce::Slider*> (&c) != nullptr
           || dynamic_cast<const juce::Label*> (&c) != nullptr || dynamic_cast<const juce::TextEditor*> (&c) != nullptr
           || dynamic_cast<const juce::ComboBox*> (&c) != nullptr;
}

// Each switch showing under root (the whole window if none): its key no larger than SwitchTint::key and no smaller than
// SwitchTint::leastKey (or its bounds), inside its bounds; Space::xs inside the component that holds it (its row); and
// Space::xs clear of every other control showing in the window. Returns how many it checked. A key that stands in a line
// its holder doesn't draw (the Multiband's tabs over its table) is checked inside the row given instead.
int checkSwitchKeys (juce::Component& window, juce::Component* root = nullptr, juce::Component* rowGiven = nullptr)
{
    auto checked = 0;
    std::vector<juce::Component*> controls;

    for (auto* c : findAll<juce::Component> (window))
        if (c->isShowing() && isControl (*c) && ! c->getLocalBounds().isEmpty())
            controls.push_back (c);

    for (auto* s : controls)
    {
        if (! isSwitch (*s) || (root != nullptr && root != s && ! root->isParentOf (s)))
            continue;

        CAPTURE (s->getTitle().toStdString());
        auto* row = rowGiven != nullptr ? rowGiven : s->getParentComponent();
        REQUIRE (row != nullptr);
        const auto key = ui::getSwitchKey (s->getLocalBounds());
        CHECK (s->getLocalBounds().contains (key));
        CHECK (key.getWidth() <= ui::SwitchTint::key);
        CHECK (key.getWidth() >= std::min ({ ui::SwitchTint::leastKey, s->getWidth(), s->getHeight() }));

        const auto inRow = row->getLocalArea (s, key);
        CAPTURE (inRow.toString());
        CAPTURE (row->getLocalBounds().toString());
        CHECK (row->getLocalBounds().reduced (ui::Space::xs).contains (inRow));

        const auto inWindow = window.getLocalArea (s, key);

        for (auto* other : controls)
        {
            if (other == s || other->isParentOf (s) || s->isParentOf (other))
                continue;

            const auto otherArea = window.getLocalArea (other, other->getLocalBounds());
            CAPTURE (other->getTitle().toStdString());
            CAPTURE (other->getName().toStdString());
            CAPTURE (otherArea.toString());
            CHECK_FALSE (otherArea.intersects (inWindow.expanded (ui::Space::xs - 1)));
        }

        ++checked;
    }

    return checked;
}

// The switch the last thing in its row, at its right end (the owner, 2026-12-21: "if we are putting the on/off switch at the
// right end of elements, it should be at the right end for all such elements"): every other control showing in the row on
// the switch's line ends left of it, and the switch ends no further than Space::m from the row's right edge, in its right
// half. Returns the switch's left edge in the window, for a list's switches to be compared.
int checkLastInRow (juce::Component& window, juce::Component& key, juce::Component& row)
{
    CAPTURE (key.getTitle().toStdString());
    REQUIRE (key.isShowing());
    REQUIRE (row.isParentOf (&key));
    const auto keyArea = window.getLocalArea (&key, key.getLocalBounds());
    const auto rowArea = window.getLocalArea (&row, row.getLocalBounds());
    CAPTURE (keyArea.toString());
    CAPTURE (rowArea.toString());
    CHECK (keyArea.getRight() <= rowArea.getRight());
    CHECK (rowArea.getRight() - keyArea.getRight() <= ui::Space::m);
    CHECK (keyArea.getCentreX() > rowArea.getCentreX());

    for (auto* c : findAll<juce::Component> (row))
    {
        if (c == &key || c->isParentOf (&key) || key.isParentOf (c) || ! c->isShowing() || ! isControl (*c))
            continue;

        const auto area = window.getLocalArea (c, c->getLocalBounds());

        if (area.isEmpty() || area.getBottom() <= keyArea.getY() || area.getY() >= keyArea.getBottom())
            continue; // not on its line

        CAPTURE (c->getTitle().toStdString());
        CAPTURE (area.toString());
        CHECK (area.getRight() <= keyArea.getX());
    }

    return keyArea.getX();
}
} // namespace

TEST_CASE ("A track's switch and its arm's light are one size in every view and at every height of its row, on one line and apart")
{
    // The owner, 2026-12-22: "the on/off button should not be changing sizes between these two track heights. It can be small.
    // The record switches need to match that size as well."
    AppScreen screen;
    screen.window.setSize (1920, 1080);
    screen.session.openAtStartup();
    dispatchPendingMessages();
    auto& context = screen.session.getContext();
    auto& song = *phazite::findSong (context);
    std::vector<phazite::TrackID> tracks;

    for (int i = 0; i < 4; ++i)
    {
        tracks.push_back (phazite::addTrackAtEnd (song, false, nullptr));
        addDevice (song, tracks.back(), "Synth", context);
    }

    // A thin row, one as at first, the shortest that isn't thin and a tall one.
    phazite::setCollapsed (context, tracks[0], true);
    ui::setShownTrackHeight (context, tracks[2], ui::TrackHeight::minimum);
    ui::setShownTrackHeight (context, tracks[3], 3 * ui::TrackHeight::standard);
    dispatchPendingMessages();
    static constexpr auto size = ui::SwitchTint::leastKey; // static: the lambdas below use it without capturing it, as GCC asks

    const auto checkPair = [] (juce::Component& holder, juce::Component& trackSwitch, juce::Component& arm)
    {
        const auto key = holder.getLocalArea (&trackSwitch, ui::getSwitchKey (trackSwitch.getLocalBounds()));
        const auto light = holder.getLocalArea (&arm, ui::getSwitchKey (arm.getLocalBounds()));
        CAPTURE (key.toString());
        CAPTURE (light.toString());
        CHECK (key.getWidth() == size);
        CHECK (key.getHeight() == size);
        CHECK (light.getWidth() == size);
        CHECK (light.getHeight() == size);
        CHECK (key.getY() == light.getY());
        CHECK (key.getX() - light.getRight() >= ui::Space::xs);
        return std::pair (key.getX(), light.getX());
    };

    screen.showView<ui::Playlist> ("view.playlist");
    std::vector<int> heights;
    std::optional<std::pair<int, int>> places; // the key's and the light's, along the row: a column each down the headers

    const auto checkHeaders = [&]
    {
        auto checked = 0;

        for (auto* header : findAll<ui::TrackHeader> (screen.shell))
        {
            if (! header->isShowing())
                continue;

            // The arm shows on the row the pointer is on.
            Mouse (*header).moveTo ({ header->getWidth() / 2, 8 });
            auto* trackSwitch = findAll<ui::TrackSwitch> (*header).getFirst();
            auto* arm = findAll<ui::ArmButton> (*header).getFirst();
            REQUIRE (trackSwitch != nullptr);
            REQUIRE (arm != nullptr);

            if (! arm->isVisible())
                continue;

            CAPTURE (header->getHeight());
            const auto place = checkPair (*header, *trackSwitch, *arm);
            CHECK (place == places.value_or (place));
            places = place;
            heights.push_back (header->getHeight());
            CHECK (trackSwitch->getWidth() == ui::SwitchTint::trackHitSize); // as wide to click as every switch
            ++checked;
        }

        return checked;
    };

    CHECK (checkHeaders() >= 4);

    for (const auto height :
         { ui::TrackHeight::collapsed, ui::TrackHeight::minimum, ui::TrackHeight::standard, 3 * ui::TrackHeight::standard })
        CHECK (std::find (heights.begin(), heights.end(), height) != heights.end());

    // The tracks Shrink Other Tracks makes small are shorter still.
    context.getSongSelection().selectOnly (tracks[1]);
    dispatchPendingMessages();
    REQUIRE (screen.registry.invoke ("track.shrinkOthers"));
    dispatchPendingMessages();
    heights.clear();
    CHECK (checkHeaders() >= 4);
    CHECK (*std::min_element (heights.begin(), heights.end()) < ui::TrackHeight::collapsed);
    REQUIRE (screen.registry.invoke ("track.shrinkOthers"));
    dispatchPendingMessages();

    // The inspector's title has the switch alone, and a strip its arm while it is in use, as a selected one is.
    auto* inspector = findAll<ui::Inspector> (screen.shell).getFirst();
    REQUIRE (inspector != nullptr);
    REQUIRE (inspector->isShowing());
    auto* inTitle = findAll<ui::TrackSwitch> (*inspector).getFirst();
    REQUIRE (inTitle != nullptr);
    REQUIRE (inTitle->isShowing());
    CHECK (ui::getSwitchKey (inTitle->getLocalBounds()).getWidth() == size);
    screen.showView<ui::MixerView> ("view.mixer");
    auto pairs = 0;

    for (auto* trackSwitch : findAll<ui::TrackSwitch> (screen.shell))
    {
        auto* strip = trackSwitch->getParentComponent();

        for (auto* arm : findAll<ui::ArmButton> (*strip))
        {
            if (arm->isShowing() && trackSwitch->isShowing())
            {
                checkPair (*strip, *trackSwitch, *arm);
                ++pairs;
            }
        }
    }

    CHECK (pairs >= 1);
}

TEST_CASE ("Every switch's key lies inside its row with Space::xs round it, clear of every control beside it")
{
    AppScreen screen;
    screen.window.setSize (1920, 1080);
    screen.session.openAtStartup();
    dispatchPendingMessages();
    auto& context = screen.session.getContext();
    auto& song = *phazite::findSong (context);

    const auto lead = phazite::addTrackAtEnd (song, false, nullptr);
    const auto synth = addDevice (song, lead, "Synth", context);
    addDevice (song, lead, "Delay", context);
    const auto reverb = addDevice (song, lead, "Reverb", context);
    const auto wide = phazite::addTrackAtEnd (song, false, nullptr);
    const auto stereo = addDevice (song, wide, "Stereo", context);
    const auto keys = phazite::addTrackAtEnd (song, false, nullptr);
    const auto fm = addDevice (song, keys, "FM", context);
    const auto bus = phazite::addTrackAtEnd (song, false, nullptr);
    const auto eq = addDevice (song, bus, "EQ", context);
    const auto compressor = addDevice (song, bus, "Compressor", context);
    const auto tone = phazite::addTrackAtEnd (song, false, nullptr);
    const auto toneEq = addDevice (song, tone, "EQ", context);
    const auto drums = phazite::addTrackAtEnd (song, false, nullptr);
    const auto drumSampler = addDevice (song, drums, "Drum Sampler", context);
    const auto bands = phazite::addTrackAtEnd (song, false, nullptr);
    const auto multiband = addDevice (song, bands, "Multiband", context);
    dispatchPendingMessages();
    phazite::setDeviceOn (context, reverb, false);
    const auto container = phazite::groupIntoContainer (context, { eq, compressor });
    REQUIRE (container.isValid());
    const auto lfo = phazite::addModulator (context, lead, phazite::ModulatorType::lfo);
    context.getSongSelection().selectOnly (lead);
    dispatchPendingMessages();

    // The playlist's headers.
    screen.showView<ui::Playlist> ("view.playlist");
    CHECK (checkSwitchKeys (screen.window) >= 3);

    // The mixer's strips and their slots, and the inspector.
    screen.showView<ui::MixerView> ("view.mixer");
    screen.showView<ui::Inspector> ("view.toggleInspector");
    CHECK (checkSwitchKeys (screen.window) >= 3 + 2 + 1);

    // The inspector's key of a clip, in its title.
    const auto clip = phazite::addMidiClipAt (context, lead, phazite::BeatPosition());
    context.getSongSelection().selectOnly (clip);
    dispatchPendingMessages();
    auto* clipKey = findComponentWithTitle (screen.shell, "Plays"); // not user text: the key's title, as the inspector shows it
    REQUIRE (clipKey != nullptr);
    REQUIRE (clipKey->isShowing());
    CHECK (checkSwitchKeys (screen.window, clipKey) == 1);
    context.getSongSelection().selectOnly (lead);
    REQUIRE (screen.registry.invoke ("view.toggleInspector"));
    dispatchPendingMessages();

    // The Devices view: the column's slots and the Synth's parts' title rows with every part on; the Stereo's; the
    // container's chains.
    auto& view = screen.showInDevicesView (synth);
    REQUIRE (view.getShownBody() != nullptr);

    for (auto* partSwitch : findAll<ui::PowerSwitch> (*view.getShownBody()))
        if (! partSwitch->getToggleState() && partSwitch->isShowing())
            partSwitch->setToggleState (true, juce::sendNotification);

    dispatchPendingMessages();
    CHECK (checkSwitchKeys (screen.window) >= 2 + 3);

    context.getSongSelection().selectOnly (wide);
    dispatchPendingMessages();
    screen.showInDevicesView (stereo);
    CHECK (checkSwitchKeys (screen.window) >= 1);

    // The FM's operators' rows, each with its switch beside its badge: on its first view, at this size, the operators'
    // switches are the editor's only ones, each counted under its own row's head.
    context.getSongSelection().selectOnly (keys);
    dispatchPendingMessages();
    screen.showInDevicesView (fm);
    auto* fmEditor = findAll<ui::FmEditor> (screen.shell).getFirst();
    REQUIRE (fmEditor != nullptr);
    REQUIRE (fmEditor->isShowing());
    CHECK (checkSwitchKeys (screen.window, fmEditor) == phazite::devices::FmSynth::numOperators);

    for (int op = 0; op < phazite::devices::FmSynth::numOperators; ++op)
    {
        CAPTURE (op);
        CHECK (checkSwitchKeys (screen.window, fmEditor->getOperatorHead (op).getParentComponent()) == 1);
    }

    context.getSongSelection().selectOnly (bus);
    dispatchPendingMessages();
    screen.showInDevicesView (container);
    REQUIRE (findAll<ui::ContainerEditor> (screen.shell).getFirst() != nullptr);
    CHECK (checkSwitchKeys (screen.window) >= 1 + 2);

    // An EQ's band's row, its key at its head; a drum pad's key at its name row's end; each Multiband band's at its head's.
    context.getSongSelection().selectOnly (tone);
    dispatchPendingMessages();
    screen.showInDevicesView (toneEq);
    auto* eqEditor = findAll<ui::EqEditor> (screen.shell).getFirst();
    REQUIRE (eqEditor != nullptr);
    REQUIRE (eqEditor->getBandSwitch().isShowing());
    CHECK (checkSwitchKeys (screen.window, &eqEditor->getBandSwitch()) == 1);

    context.getSongSelection().selectOnly (drums);
    dispatchPendingMessages();
    screen.showInDevicesView (drumSampler);
    auto* drumEditor = findAll<ui::DrumSamplerEditor> (screen.shell).getFirst();
    REQUIRE (drumEditor != nullptr);
    REQUIRE (drumEditor->getPadSwitch().isShowing());
    CHECK (checkSwitchKeys (screen.window, &drumEditor->getPadSwitch()) == 1);

    context.getSongSelection().selectOnly (bands);
    dispatchPendingMessages();
    screen.showInDevicesView (multiband);
    auto* multibandEditor = findAll<ui::MultibandEditor> (screen.shell).getFirst();
    REQUIRE (multibandEditor != nullptr);

    for (int band = 0; band < 3; ++band)
    {
        CAPTURE (band);
        REQUIRE (multibandEditor->getBandKey (band).isShowing());
        CHECK (checkSwitchKeys (screen.window, &multibandEditor->getBandKey (band)) == 1);
    }

    // At a third of the dock: the Multiband's shown band's key at the end of the band tabs' row over its table, each band in
    // turn; the EQ's title shrunk to its key, its band's name left out. And the drum Filter part's switch, after another pad
    // is selected, whose filter it switches then.
    constexpr int thirdWidth = 552 / 3, thirdHeight = 272;
    {
        ui::MultibandEditor narrow (phazite::makeDeviceHandle (song, multiband));
        TestWindow window (narrow, thirdWidth, thirdHeight);

        // The table's page, after the curve's and Monitor's.
        for (int page = 0; page < narrow.getLayout().getNumPages() && ! narrow.getTableTab (0).isShowing(); ++page)
            narrow.getLayout().showPage (page);

        for (int band = 0; band < 3; ++band)
        {
            CAPTURE (band);
            narrow.selectBand (band);
            auto* aloneKey = narrow.findControlForTests (std::array { "lowMute", "midMute", "highMute" }[(size_t) band]);
            REQUIRE (aloneKey != nullptr);
            REQUIRE (aloneKey->isShowing());
            CHECK (aloneKey != &narrow.getBandKey (band)); // the one after the tabs, not the table's

            // In the tabs' line, which the table draws no edge of (the gap between the editor's parts above it), centred on
            // it; inside the editor and clear of the tabs.
            auto& tab = narrow.getTableTab (band);
            CHECK (narrow.getLocalArea (aloneKey, aloneKey->getLocalBounds()).getCentreY()
                   == narrow.getLocalArea (&tab, tab.getLocalBounds()).getCentreY());
            CHECK (checkSwitchKeys (window, aloneKey, &narrow) == 1);
        }
    }
    {
        ui::EqEditor inDock (phazite::makeDeviceHandle (song, toneEq));
        TestWindow dockWindow (inDock, 552, 260);
        const auto wideTitle = inDock.getBandSwitch().getParentComponent()->getWidth();
        ui::EqEditor narrow (phazite::makeDeviceHandle (song, toneEq));
        TestWindow window (narrow, thirdWidth, thirdHeight);
        REQUIRE (narrow.getBandSwitch().isShowing());
        CHECK (narrow.getBandSwitch().getParentComponent()->getWidth() < wideTitle);
        CHECK (checkSwitchKeys (window, &narrow.getBandSwitch()) == 1);
    }
    {
        // Main and More side by side, as a device's own window shows them.
        ui::DrumSamplerEditor drumsEditor (phazite::makeDeviceHandle (song, drumSampler));
        TestWindow window (drumsEditor, 1192, 398);
        drumsEditor.selectPad (38);
        auto* filterSwitch = drumsEditor.findControlForTests ("pad38FilterOn");
        REQUIRE (filterSwitch != nullptr);
        CHECK (drumsEditor.findControlForTests ("pad36FilterOn") == nullptr);
        REQUIRE (filterSwitch->isShowing());
        CHECK (checkSwitchKeys (window, filterSwitch) == 1);
    }

    // A modulator's title row.
    ui::ModulatorEditor editor (context, lfo);
    TestWindow window (editor, editor.getWidth(), editor.getHeight());
    CHECK (checkSwitchKeys (window) == 1);
}

TEST_CASE ("Every on/off switch is the last thing at its element's right end, after the name, a list's switches in one column")
{
    AppScreen screen;
    screen.window.setSize (1920, 1080);
    screen.session.openAtStartup();
    dispatchPendingMessages();
    auto& context = screen.session.getContext();
    auto& song = *phazite::findSong (context);

    const auto lead = phazite::addTrackAtEnd (song, false, nullptr);
    const auto synth = addDevice (song, lead, "Synth", context);
    const auto delay = addDevice (song, lead, "Delay", context);
    const auto reverb = addDevice (song, lead, "Reverb", context);
    const auto bus = phazite::addTrackAtEnd (song, false, nullptr);
    const auto eq = addDevice (song, bus, "EQ", context);
    const auto compressor = addDevice (song, bus, "Compressor", context);
    const auto keys = phazite::addTrackAtEnd (song, false, nullptr);
    const auto fm = addDevice (song, keys, "FM", context);
    const auto toneEq = addDevice (song, keys, "EQ", context);
    const auto multiband = addDevice (song, keys, "Multiband", context);
    const auto drumSampler = addDevice (song, phazite::addTrackAtEnd (song, false, nullptr), "Drum Sampler", context);
    dispatchPendingMessages();
    const auto container = phazite::groupIntoContainer (context, { eq, compressor });
    REQUIRE (container.isValid());
    const auto lfo = phazite::addModulator (context, lead, phazite::ModulatorType::lfo);
    context.getSongSelection().selectOnly (lead);
    dispatchPendingMessages();

    // The inspector's track: what its switch shows in words, then the switch.
    {
        auto& inspector = screen.showView<ui::Inspector> ("view.toggleInspector");
        auto* trackSwitch = findAll<ui::TrackSwitch> (inspector).getFirst();
        REQUIRE (trackSwitch != nullptr);
        checkLastInRow (screen.window, *trackSwitch, *trackSwitch->getParentComponent());
        REQUIRE (screen.registry.invoke ("view.toggleInspector"));
        dispatchPendingMessages();
    }

    // The Devices view's column: each effect's line its name, its mix and its switch, the switches in one column.
    {
        auto& view = screen.showInDevicesView (synth);
        std::optional<int> column;

        for (const auto effect : { delay, reverb })
        {
            auto* slot = view.findPanel (effect);
            REQUIRE (slot != nullptr);
            auto* power = findAll<ui::PowerSwitch> (*slot).getFirst();
            REQUIRE (power != nullptr);
            const auto x = checkLastInRow (screen.window, *power, *slot);
            CHECK (x == column.value_or (x));
            column = x;
        }
    }

    // A container's chains: each card's header its name, its menu's button and its switch; each device's line its name, its
    // mix and its switch, the lines' switches in one column under the card's, the card's name where theirs start. The keys'
    // focus, and a screen reader, go through each in the order it shows.
    {
        context.getSongSelection().selectOnly (bus);
        dispatchPendingMessages();
        screen.showInDevicesView (container);
        auto* chains = findAll<ui::ContainerEditor> (screen.shell).getFirst();
        REQUIRE (chains != nullptr);
        auto cards = 0, lines = 0;

        for (auto* chainSwitch : findAll<ui::ChainSwitch> (*chains))
        {
            if (! chainSwitch->isShowing())
                continue;

            auto& card = *chainSwitch->getParentComponent();
            checkLastInRow (screen.window, *chainSwitch, card);
            ++cards;
            std::optional<int> column;

            const auto order = juce::KeyboardFocusTraverser().getAllComponents (&card);
            const auto indexOf = [&order] (const juce::Component* component)
            { return (int) (std::find (order.begin(), order.end(), component) - order.begin()); };
            auto* cardName = findComponentWithTitle (card, "Name");     // the name's title, as the card gives it
            auto* menu = findComponentWithTitle (card, "Chain's menu"); // the menu's button's title
            REQUIRE (cardName != nullptr);
            REQUIRE (menu != nullptr);
            CHECK (indexOf (cardName) < indexOf (menu));
            CHECK (indexOf (menu) < indexOf (chainSwitch));
            CHECK (indexOf (chainSwitch) < (int) order.size());

            for (auto* power : findAll<ui::PowerSwitch> (card))
            {
                if (! power->isShowing())
                    continue;

                const auto x = checkLastInRow (screen.window, *power, *power->getParentComponent());
                CHECK (x == column.value_or (x));
                column = x;
                ++lines;

                const auto keyCentre = [&screen] (juce::Component& s)
                { return screen.window.getLocalArea (&s, ui::getSwitchKey (s.getLocalBounds())).toFloat().getCentreX(); };
                CHECK (std::abs (keyCentre (*power) - keyCentre (*chainSwitch)) <= 1.0f);

                // Its name, its mix and its switch in that order for the keys' focus too; its name where the card's starts.
                auto& line = *power->getParentComponent();
                auto* lineName = findAll<ui::strip::FlatName> (line).getFirst();
                auto* lineMix = findComponentWithTitle (line, "Mix");
                REQUIRE (lineName != nullptr);
                REQUIRE (lineMix != nullptr);
                const auto lineOrder = juce::KeyboardFocusTraverser().getAllComponents (&line);
                const auto lineIndexOf = [&lineOrder] (const juce::Component* component)
                { return (int) (std::find (lineOrder.begin(), lineOrder.end(), component) - lineOrder.begin()); };
                CHECK (lineIndexOf (lineName) < lineIndexOf (lineMix));
                CHECK (lineIndexOf (lineMix) < lineIndexOf (power));
                CHECK (lineIndexOf (power) < (int) lineOrder.size());
                CHECK (screen.window.getLocalArea (lineName, lineName->getLocalBounds()).getX()
                       == screen.window.getLocalArea (cardName, cardName->getLocalBounds()).getX());
            }
        }

        CHECK (cards >= 1);
        CHECK (lines >= 2);
    }

    // The FM's operators' heads: each its button that selects it, then its switch, the switches in one column.
    {
        ui::FmEditor editor (phazite::makeDeviceHandle (song, fm));
        TestWindow window (editor, 1192, 398);
        std::optional<int> column;

        for (int op = 0; op < phazite::devices::FmSynth::numOperators; ++op)
        {
            CAPTURE (op);
            auto* power = editor.findControlForTests ("op" + std::to_string (op + 1) + "On");
            REQUIRE (power != nullptr);
            auto& head = *editor.getOperatorHead (op).getParentComponent();
            REQUIRE (power->getParentComponent() == &head);
            const auto x = checkLastInRow (window, *power, head);
            CHECK (x == column.value_or (x));
            column = x;
        }
    }

    // An EQ's band's title: the band's name, then its key.
    {
        ui::EqEditor editor (phazite::makeDeviceHandle (song, toneEq));
        TestWindow window (editor, 552, 268);
        auto& key = editor.getBandSwitch();
        checkLastInRow (window, key, *key.getParentComponent());
    }

    // A drum pad's name row: its name, Reverse, Swap and Reset, then its key; at a third of the dock, where the name goes
    // over the buttons, its name then its key.
    for (const auto& [width, height] : { std::pair { 1192, 398 }, std::pair { 552 / 3, 272 } })
    {
        CAPTURE (width);
        ui::DrumSamplerEditor editor (phazite::makeDeviceHandle (song, drumSampler));
        TestWindow window (editor, width, height);

        for (int page = 0; page < editor.getLayout().getNumPages() && ! editor.getPadSwitch().isShowing(); ++page)
            editor.getLayout().showPage (page);

        auto& key = editor.getPadSwitch();
        checkLastInRow (window, key, *key.getParentComponent());
        CHECK (window.getLocalArea (&editor.getPadName(), editor.getPadName().getLocalBounds()).getRight()
               <= window.getLocalArea (&key, key.getLocalBounds()).getX());
    }

    // The Multiband's bands' heads: each band's name, then its key, the keys in one column; shown a band at a time, the key
    // at the band tabs' row's right end.
    {
        ui::MultibandEditor editor (phazite::makeDeviceHandle (song, multiband));
        TestWindow window (editor, 1192, 398);
        std::optional<int> column;

        for (int band = 0; band < 3; ++band)
        {
            CAPTURE (band);
            auto& key = editor.getBandKey (band);
            const auto x = checkLastInRow (window, key, *key.getParentComponent());
            CHECK (x == column.value_or (x));
            column = x;
        }
    }
    {
        ui::MultibandEditor narrow (phazite::makeDeviceHandle (song, multiband));
        TestWindow window (narrow, 552 / 3, 272);

        for (int page = 0; page < narrow.getLayout().getNumPages() && ! narrow.getTableTab (0).isShowing(); ++page)
            narrow.getLayout().showPage (page);

        for (int band = 0; band < 3; ++band)
        {
            CAPTURE (band);
            narrow.selectBand (band);
            auto* aloneKey = narrow.findControlForTests (std::array { "lowMute", "midMute", "highMute" }[(size_t) band]);
            REQUIRE (aloneKey != nullptr);
            checkLastInRow (window, *aloneKey, *aloneKey->getParentComponent());
        }
    }

    // A modulator's title: its name, then its switch.
    {
        ui::ModulatorEditor editor (context, lfo);
        TestWindow window (editor, editor.getWidth(), editor.getHeight());
        auto* power = findAll<ui::PowerSwitch> (editor).getFirst();
        REQUIRE (power != nullptr);
        checkLastInRow (window, *power, editor);
    }
}

TEST_CASE ("A switch's key lit differs from it out by 3:1 in brightness, and its symbol reads 4.5:1 on it, in every look, dark and "
           "light, playing and soloed, on the surface and on every track colour's wash")
{
    // The audit (2026-12-20): on and off told apart by hue alone fail those who see red and green alike (WCAG 2.2, 1.4.1),
    // and "is this track muted?" is what a producer checks most. For each theme, lit on and soloed, on no ground of its own (the
    // surface) and on each track colour's wash, selected and shown below (a track header's: TrackSwitch::setGround()): the
    // lit fill opaque and SwitchTint::litContrast from the key at rest on the surface, the raised surface and the ground (the
    // look's key face over it, and the ground bare); its symbol SwitchTint::litInkContrast on it (a review, 2026-12-20: a
    // soloed fill deepened on a blue wash took a black symbol at 3.2:1); on, white in every light theme, so that a column
    // carries one ink.
    for (const auto theme : { ui::ThemeName::dark, ui::ThemeName::light, ui::ThemeName::porcelainDark, ui::ThemeName::porcelainLight,
                              ui::ThemeName::slateDark, ui::ThemeName::slateLight, ui::ThemeName::highContrast })
    {
        CAPTURE (static_cast<int> (theme));
        ui::LookAndFeel lookAndFeel;
        lookAndFeel.setTheme (theme);
        const auto& p = lookAndFeel.getPalette();
        const auto look = ui::getLook (theme);
        // The key at rest on a ground, as getSwitchLitFill() reads it: translucent white over it in Porcelain and Slate.
        const auto white = look == ui::Look::porcelain ? (ui::isLightTheme (theme) ? ui::Porcelain::tileLight : ui::Porcelain::tileDark)
                           : look == ui::Look::slate   ? (ui::isLightTheme (theme) ? ui::Slate::keyFaceLight : ui::Slate::keyFaceDark)
                                                       : 0.0f;
        const auto restOn = [white] (juce::Colour ground) { return ground.interpolatedWith (juce::Colours::white, white); };

        // No ground, the surface (an unselected header's: the key's face over it, in Porcelain and Slate, besides the
        // surface bare), and a selected header's and a shown-below one's.
        std::vector<std::optional<juce::Colour>> grounds { std::nullopt, std::optional (p.surface) };

        for (const auto lift : { ui::Lift::selected, ui::Lift::shown })
            grounds.emplace_back (ui::getLiftedSurface (p.surface, theme, lift));

        for (const auto light : { ui::SwitchLight::on, ui::SwitchLight::soloed })
        {
            CAPTURE (light == ui::SwitchLight::soloed);

            for (const auto& ground : grounds)
            {
                CAPTURE (ground.has_value() ? ground->toDisplayString (false).toStdString() : std::string ("none"));
                const auto fill = ui::getSwitchLitFill (look, p, light, ground);
                CAPTURE (fill.toDisplayString (false).toStdString());
                CHECK (fill.isOpaque());

                std::vector<juce::Colour> rests { restOn (p.surface), restOn (p.surfaceRaised) };

                if (ground.has_value())
                {
                    rests.push_back (restOn (*ground));
                    rests.push_back (*ground);
                }

                for (const auto rest : rests)
                {
                    CAPTURE (rest.toDisplayString (false).toStdString());
                    CHECK (ui::getContrastRatio (fill, rest) >= (double) ui::SwitchTint::litContrast);
                }

                const auto ink = ui::getSwitchLitInk (look, p, light, ground);
                CAPTURE (ink.toDisplayString (false).toStdString());
                CHECK (ui::getContrastRatio (ink, fill) >= (double) ui::SwitchTint::litInkContrast);

                if (light == ui::SwitchLight::on && ui::isLightTheme (theme))
                    CHECK (ink == juce::Colours::white);
            }
        }
    }
}
