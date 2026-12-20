// SPDX-License-Identifier: AGPL-3.0-or-later
// Where the on/off switch's key sits (ui/components/PowerSwitch.h: getSwitchKey()) in every place a switch shows: a track's
// header beside its arm, a mixer strip, the inspector, the Devices view's slots, the mixer's slots, a container's chains, a
// device's parts' title rows, the FM's operators' rows and a modulator's title row. The owner (2026-12-20): drawn as large as
// it takes clicks, on a track it overshadowed the arm and touched what was round it.
#include "AppScreen.h"
#include "UiTestHelpers.h"
#include "devices/fm/FmSynth.h"
#include "model/arrangement/TrackColours.h"
#include "model/mixer/ContainerModel.h"
#include "model/modulation/ModulationModel.h"
#include "ui/components/ArmButton.h"
#include "ui/components/PowerSwitch.h"
#include "ui/components/TrackSwitch.h"
#include "ui/devices/FmEditor.h"
#include "ui/devices/ModulatorEditor.h"
#include "ui/mixer/ContainerEditor.h"
#include "ui/mixer/DevicesView.h"
#include "ui/mixer/Inspector.h"
#include "ui/mixer/MixerView.h"
#include "ui/playlist/Playlist.h"
#include "ui/playlist/TrackHeader.h"
#include "ui/theme/DesignTokens.h"
#include "ui/theme/Materials.h"
#include "ui/theme/TrackHue.h"

#include <algorithm>
#include <cmath>
#include <optional>
#include <string>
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
    return dynamic_cast<const ui::PowerSwitch*> (&c) != nullptr || dynamic_cast<const ui::TrackSwitch*> (&c) != nullptr
           || dynamic_cast<const ui::ChainSwitch*> (&c) != nullptr;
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
// Space::xs clear of every other control showing in the window. Returns how many it checked.
int checkSwitchKeys (juce::Component& window, juce::Component* root = nullptr)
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
        auto* row = s->getParentComponent();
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
} // namespace

TEST_CASE ("A track's switch's key and its arm's light are one size on one line, apart, in its header and its strip")
{
    AppScreen screen;
    screen.session.openAtStartup();
    dispatchPendingMessages();
    auto& context = screen.session.getContext();
    auto& song = *phazite::findSong (context);

    for (int i = 0; i < 3; ++i)
        addDevice (song, phazite::addTrackAtEnd (song, false, nullptr), "Synth", context);

    dispatchPendingMessages();

    const auto checkPair = [] (juce::Component& holder, juce::Component& trackSwitch, juce::Component& arm)
    {
        const auto key = holder.getLocalArea (&trackSwitch, ui::getSwitchKey (trackSwitch.getLocalBounds()).toFloat());
        const auto light = holder.getLocalArea (&arm, ui::getLampLight (arm.getLocalBounds().toFloat()));
        CAPTURE (key.toString());
        CAPTURE (light.toString());

        // One size: the key the light with no more than a pixel round it (and a pixel to make it odd).
        CHECK (key.getWidth() >= light.getWidth());
        CHECK (key.getWidth() - light.getWidth() <= 2.0f * ui::SwitchTint::edge + 1.0f);
        CHECK (key.getHeight() == key.getWidth());

        // On one line: their middles within half a pixel, up and down.
        CHECK (std::abs (key.getCentreY() - light.getCentreY()) <= 0.5f);

        // Apart: Space::xs at least between the light and the key, whichever side it is on.
        CHECK (std::max (key.getX() - light.getRight(), light.getX() - key.getRight()) >= (float) ui::Space::xs);
    };

    screen.showView<ui::Playlist> ("view.playlist");
    auto pairs = 0;

    for (auto* header : findAll<ui::TrackHeader> (screen.shell))
    {
        auto* trackSwitch = findAll<ui::TrackSwitch> (*header).getFirst();
        auto* arm = findAll<ui::ArmButton> (*header).getFirst();

        if (header->isShowing() && trackSwitch != nullptr && arm != nullptr && arm->isVisible())
        {
            checkPair (*header, *trackSwitch, *arm);
            ++pairs;
        }
    }

    CHECK (pairs >= 3);
    pairs = 0;
    screen.showView<ui::MixerView> ("view.mixer");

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

    // A modulator's title row.
    ui::ModulatorEditor editor (context, lfo);
    TestWindow window (editor, editor.getWidth(), editor.getHeight());
    CHECK (checkSwitchKeys (window) == 1);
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
        // surface bare), and each track colour's wash.
        std::vector<std::optional<juce::Colour>> grounds { std::nullopt, std::optional (p.surface) };

        for (const auto& colour : phazite::getTrackColours())
        {
            grounds.emplace_back (ui::getTrackWash (colour.key, theme));
            grounds.emplace_back (ui::getTrackWash (colour.key, theme, ui::TrackTint::shownWash));
        }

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
