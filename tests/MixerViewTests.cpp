// SPDX-License-Identifier: AGPL-3.0-or-later
// The mixer, as it lays out in the window (the inspector: InspectorTests.cpp).
#include "EnginePlayback.h"
#include "TestClips.h"
#include "TestDeviceValues.h"
#include "TestDevices.h"
#include "TestEngine.h"
#include "TestSong.h"
#include "TestTracks.h"
#include "UiTestHelpers.h"
#include "UndoCheck.h"
#include "devices/dynamics/Compressor.h"
#include "devices/eq/Equalizer.h"
#include "devices/reverb/Reverb.h"
#include "devices/synth/Synth.h"
#include "model/arrangement/PlaylistModel.h"
#include "model/arrangement/SongSelection.h"
#include "model/arrangement/TimelineModel.h"
#include "model/arrangement/internal/Tracks.h"
#include "model/automation/AutomationModel.h"
#include "model/commands/CommandRegistry.h"
#include "model/commands/internal/Undo.h"
#include "model/mixer/ContainerModel.h"
#include "model/mixer/MixerModel.h"
#include "model/mixer/internal/Freeze.h"
#include "model/mixer/internal/Mixer.h"
#include "model/mixer/internal/Sidechain.h"
#include "model/project/ProjectContext.h"
#include "model/project/internal/Project.h"
#include "model/project/internal/ProjectContext.h"
#include "player/transport/RecordingModel.h"
#include "ui/components/ArmButton.h"
#include "ui/components/Controls.h"
#include "ui/components/DisplayTicker.h"
#include "ui/components/FrozenButton.h"
#include "ui/components/PowerSwitch.h"
#include "ui/components/TrackSwitch.h"
#include "ui/components/WheelBurst.h"
#include "ui/components/WheelLatch.h"
#include "ui/mixer/ChannelStrip.h"
#include "ui/mixer/DeviceSlots.h"
#include "ui/mixer/MasterStrip.h"
#include "ui/mixer/MixerView.h"
#include "ui/mixer/RoutingMenus.h"
#include "ui/mixer/StripParts.h"
#include "ui/mixer/StripRows.h"
#include "ui/theme/DesignTokens.h"
#include "ui/theme/LookAndFeel.h"
#include "ui/theme/Materials.h"
#include "ui/theme/Popups.h"
#include "ui/theme/TrackHue.h"

#include <algorithm>
#include <functional>
#include <memory>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

TEST_CASE ("The mixer's strips keep their parts apart, however short the window is")
{
    // A short window used to squeeze the faders over the devices and the names.
    auto song = phazite::createSong();
    phazite::ensureTracks (*song, 2);
    phazite::ProjectContext context { phazite::test::getEngineContext() }; // the open project, as the app has it
    setSong (context, song.get());
    phazite::CommandRegistry registry;
    phazite::ui::CommandBridge commands { registry };
    phazite::ui::MixerView mixer { commands, context };
    phazite::test::TestWindow window { mixer, 900, 600 };
    phazite::test::dispatchPendingMessages();

    for (const auto height : { 600, 320, 160, 60 })
    {
        CAPTURE (height);
        window.setSize (900, height);

        const auto strips = phazite::test::findAll<phazite::ui::ChannelStrip> (mixer);
        CHECK (strips.size() == 2);

        for (auto* strip : strips)
        {
            CHECK (strip->getHeight() >= phazite::ui::ChannelStrip::getMinimumHeight());
            phazite::test::checkChildrenApart (*strip);
        }

        for (auto* master : phazite::test::findAll<phazite::ui::MasterStrip> (mixer))
        {
            CHECK (master->getHeight() >= phazite::ui::MasterStrip::getMinimumHeight());
            phazite::test::checkChildrenApart (*master);
        }
    }

    setSong (context, nullptr);
}

namespace
{
// An open project in a mixer wide enough for every strip, as the app has it.
struct MixerScreen
{
    MixerScreen() { setSong (context, song.get()); }

    ~MixerScreen() { setSong (context, nullptr); }

    // Shown, once a turn of the message loop has told the strips of the song as it is.
    void open()
    {
        mixer = std::make_unique<phazite::ui::MixerView> (commands, context);
        window = std::make_unique<phazite::test::TestWindow> (*mixer, 1400, 600);
        phazite::test::dispatchPendingMessages();
    }

    phazite::ui::ChannelStrip& stripOf (phazite::TrackID track) const
    {
        for (auto* strip : phazite::test::findAll<phazite::ui::ChannelStrip> (*mixer))
            if (strip->getTrack() == track)
                return *strip;

        FAIL ("no strip shows the track");
        throw std::logic_error ("unreachable");
    }

    // Every strip brought up to date with what the song told it.
    void showAll() const
    {
        phazite::test::dispatchPendingMessages();

        for (auto* strip : phazite::test::findAll<phazite::ui::ChannelStrip> (*mixer))
            REQUIRE (phazite::test::runTimersUntil ([strip] { return ! strip->isRefreshDue(); }));
    }

    phazite::Song::Ptr song = phazite::createSong();
    phazite::ProjectContext context { phazite::test::getEngineContext() };
    phazite::CommandRegistry registry;
    phazite::ui::CommandBridge commands { registry };
    std::unique_ptr<phazite::ui::MixerView> mixer;
    std::unique_ptr<phazite::test::TestWindow> window;
};

bool anyTooltipContains (juce::Component& parent, const juce::String& text)
{
    for (auto* button : phazite::test::findAll<juce::Button> (parent))
        if (button->getTooltip().contains (text))
            return true;

    return false;
}

// The line under a strip's name, which says what comes in.
phazite::ui::strip::InputButton& inputOf (phazite::ui::ChannelStrip& strip)
{
    auto* input = phazite::test::findAll<phazite::ui::strip::InputButton> (strip).getFirst();
    REQUIRE (input != nullptr);
    return *input;
}
} // namespace

TEST_CASE ("A strip shows itself again only where what it shows changed: another track's edits that change what it shows, its own and "
           "a solo")
{
    // Three tracks with an EQ each; the first in a bus, sending to a reverb and with a compressor whose sidechain hears the
    // third; the second sending there too. The first's strip and the reverb's watched. Each strip reads what it
    // shows at a change of any track and skips showing it again where it is the same (ChannelStrip.h, Shown).
    MixerScreen screen;
    auto& song = *screen.song;
    const auto tracks = phazite::ensureTracks (song, 3);

    for (const auto track : tracks)
        phazite::test::addOwnDevice (song, track, phazite::devices::Equalizer::typeID);

    const auto bus = phazite::groupIntoFolder (song, { tracks[0] }, nullptr); // a bus, as every new folder is
    const auto reverb = phazite::test::addTrackNamed (song, "Reverb");
    REQUIRE (bus.isValid());
    REQUIRE (reverb.isValid());
    REQUIRE (phazite::addSend (song, tracks[0], reverb, false).isValid());
    REQUIRE (phazite::addSend (song, tracks[1], reverb, false).isValid());
    const auto compressor = phazite::test::addOwnDevice (song, tracks[0], phazite::devices::Compressor::typeID);
    REQUIRE (compressor.isValid());
    phazite::setSidechainSource (song, compressor, tracks[2]);
    screen.open();
    auto& strip = screen.stripOf (tracks[0]);
    auto& reverbStrip = screen.stripOf (reverb);

    // Whether an edit, once every strip has read it, showed the strip again, and repainted any of it.
    const auto showsAgain = [&] (const std::function<void()>& edit, phazite::ui::ChannelStrip& watched)
    {
        const auto area = screen.window->getLocalArea (&watched, watched.getLocalBounds());
        screen.showAll();
        const auto before = watched.getRefreshCount();
        screen.window->takeRepaintedArea();
        edit();
        screen.showAll();
        const auto refreshed = watched.getRefreshCount() != before;
        const auto repainted = screen.window->takeRepaintedArea().intersects (area);
        CHECK (refreshed == repainted);
        return refreshed && repainted;
    };

    const auto showsOnFirst = [&] (const std::function<void()>& edit) { return showsAgain (edit, strip); };

    // Another track's edits that show nothing on it.
    CHECK_FALSE (showsOnFirst ([&] { phazite::setTrackName (song, tracks[1], "Bass"); }));
    CHECK_FALSE (showsOnFirst ([&] { phazite::setTrackColour (song, tracks[1], phazite::TrackColourKey::orange); }));
    CHECK_FALSE (showsOnFirst ([&] { phazite::setTrackMuted (song, tracks[1], true); }));
    CHECK_FALSE (showsOnFirst ([&] { phazite::test::addOwnDevice (song, tracks[1], phazite::devices::Reverb::typeID); }));

    // Another track's edits that do: the track it sends to renamed (its send's name), the bus it goes into (its Out), the
    // track its compressor's sidechain hears renamed (its slot's tooltip) and recoloured (its slot's stripe).
    CHECK (showsOnFirst ([&] { phazite::setTrackName (song, reverb, "Hall"); }));
    CHECK (phazite::test::findComponentWithTitle (strip, "Send to Hall") != nullptr);
    CHECK (showsOnFirst ([&] { phazite::setTrackName (song, bus, "Drums"); }));
    auto* out = dynamic_cast<juce::Button*> (phazite::test::findComponentWithTitle (strip, "Output"));
    REQUIRE (out != nullptr);
    CHECK (out->getButtonText().contains ("Drums"));
    CHECK (showsOnFirst ([&] { phazite::setTrackName (song, tracks[2], "Kick"); }));
    CHECK (anyTooltipContains (strip, "Listens to Kick"));
    CHECK (showsOnFirst ([&] { phazite::setTrackColour (song, tracks[2], phazite::TrackColourKey::reddishPurple); }));

    // A track that sends to the reverb renamed: what comes into the reverb.
    CHECK (showsAgain ([&] { phazite::setTrackName (song, tracks[1], "Pad"); }, reverbStrip));
    CHECK (inputOf (reverbStrip).getTooltip().contains ("Pad"));

    // Its own: shown.
    CHECK (showsOnFirst ([&] { phazite::setTrackName (song, tracks[0], "Lead"); }));
    CHECK (showsOnFirst ([&] { phazite::setTrackColour (song, tracks[0], phazite::TrackColourKey::bluishGreen); }));
    CHECK (showsOnFirst ([&] { phazite::setTrackMuted (song, tracks[0], true); }));
    CHECK (showsOnFirst ([&] { phazite::setTrackSoloed (song, tracks[0], true); }));
    CHECK (showsOnFirst ([&] { phazite::test::addOwnDevice (song, tracks[0], phazite::devices::Reverb::typeID); }));

    // Another track soloed silences it, once it plays again: shown too.
    CHECK (showsOnFirst ([&] { phazite::setTrackSoloed (song, tracks[0], false); }));
    CHECK (showsOnFirst ([&] { phazite::setTrackMuted (song, tracks[0], false); }));
    CHECK (showsOnFirst ([&] { phazite::setTrackSoloed (song, tracks[2], true); }));
}

TEST_CASE ("A strip says which track it plays into, or that it plays nowhere, and what comes into it; a bus sends as a track does")
{
    // Lead plays into Fed (its saved output); Kick is in a bus, Drums, which sends to Reverb.
    MixerScreen screen;
    auto& song = *screen.song;
    const auto tracks = phazite::ensureTracks (song, 3);
    const auto fed = tracks[0], lead = tracks[1], kick = tracks[2];
    phazite::setTrackName (song, fed, "Fed");
    phazite::setTrackName (song, lead, "Lead");
    phazite::setTrackName (song, kick, "Kick");
    const auto drums = phazite::groupIntoFolder (song, { kick }, nullptr);
    phazite::setTrackName (song, drums, "Drums");
    const auto reverb = phazite::test::addTrackNamed (song, "Reverb");
    REQUIRE (drums.isValid());
    REQUIRE (reverb.isValid());
    phazite::setOutput (screen.context, lead, fed);
    REQUIRE (phazite::getOutput (song, lead) == fed);
    screen.open();

    const auto outOf = [&screen] (phazite::TrackID track)
    {
        auto* out = dynamic_cast<juce::Button*> (phazite::test::findComponentWithTitle (screen.stripOf (track), "Output"));
        REQUIRE (out != nullptr);
        return out;
    };

    CHECK (outOf (lead)->getButtonText() == juce::String ("Fed"));
    CHECK (inputOf (screen.stripOf (fed)).getButtonText() == juce::String ("From 1 track"));
    CHECK (inputOf (screen.stripOf (fed)).getTooltip().contains ("Lead"));

    // Lead renamed: Fed's strip says so.
    phazite::setTrackName (song, lead, "Synth");
    screen.showAll();
    CHECK (inputOf (screen.stripOf (fed)).getTooltip().contains ("Synth"));

    // The bus sends to Reverb: a row of its own, once the send is made.
    CHECK (phazite::test::findComponentWithTitle (screen.stripOf (drums), "Send to Reverb") == nullptr);
    phazite::addSendTo (screen.context, drums, reverb);
    screen.showAll();
    CHECK (phazite::test::findComponentWithTitle (screen.stripOf (drums), "Send to Reverb") != nullptr);

    // The menu of where Fed goes: the master, the bus, then under "Tracks" the others, Synth greyed with why (its sound already
    // goes into Fed), a new bus, and no output.
    auto menu = phazite::ui::makeOutputMenu (screen.context, screen.commands, fed, *outOf (fed));
    std::vector<juce::PopupMenu::Item> items;

    for (juce::PopupMenu::MenuItemIterator it (menu); it.next();)
        if (! it.getItem().isSeparator && ! it.getItem().isSectionHeader)
            items.push_back (it.getItem());

    REQUIRE (items.size() == 7);
    CHECK (items[0].text == juce::String ("Master"));
    CHECK (items[0].isTicked);
    CHECK (items[1].text == juce::String ("Drums (bus)"));
    CHECK (items[2].text == juce::String ("Synth (its sound goes into Fed)"));
    CHECK_FALSE (items[2].isEnabled);
    CHECK (items[3].text == juce::String ("Kick"));
    CHECK (items[3].isEnabled);

    // Kick chosen: Fed plays into it, from where it is.
    items[3].action();
    CHECK (phazite::getOutput (song, fed) == kick);
    CHECK_FALSE (phazite::getParentFolder (song, fed).isValid());
    screen.showAll();
    CHECK (outOf (fed)->getButtonText() == juce::String ("Kick"));
    CHECK (inputOf (screen.stripOf (kick)).getTooltip().contains ("Fed"));

    // No output: its row says so, without an arrow, and its tooltip what is heard of it.
    REQUIRE (items.back().text.startsWith ("No Output"));
    items.back().action();
    screen.showAll();
    CHECK (outOf (fed)->getButtonText() == juce::String ("No Output"));
    CHECK (outOf (fed)->getTooltip().contains ("through its sends"));
    CHECK (inputOf (screen.stripOf (kick)).getButtonText() == juce::String ("+ Input"));
}

TEST_CASE ("A strip whose bus was switched twice and undone twice at once works the bus's fader the song holds")
{
    // Each switch of a folder's bus gives it another fader (a bus's, or a plain folder's VCA): the strip's controls follow the
    // one the song holds, which two Undos before its next tick bring back.
    MixerScreen screen;
    auto& song = *screen.song;
    const auto track = phazite::ensureTracks (song, 1)[0];
    const auto bus = phazite::groupIntoFolder (song, { track }, nullptr); // a bus, as every new folder is
    REQUIRE (bus.isValid());
    song.getHistory().clear();
    screen.open();
    auto& strip = screen.stripOf (bus);
    const auto first = phazite::getVolume (screen.context, bus).getRef();

    // Made plain, then a bus again, before the strip's next tick.
    phazite::setMixedAsBus (screen.context, bus, false);
    phazite::setMixedAsBus (screen.context, bus, true);
    REQUIRE (phazite::getChannel (screen.context, bus)->kind == phazite::ChannelKind::bus);
    REQUIRE (phazite::getVolume (screen.context, bus).getRef() != first);

    // Two Undos in one turn: the song is back at its first fader, and the strip at its next tick works it.
    phazite::undo (song);
    phazite::undo (song);
    REQUIRE (phazite::getVolume (screen.context, bus).getRef() == first);
    screen.showAll();
    auto* volume = dynamic_cast<juce::Slider*> (phazite::test::findComponentWithTitle (strip, "Volume"));
    REQUIRE (volume != nullptr);
    volume->setValue (0.2, juce::sendNotificationSync);
    CHECK (phazite::getVolume (screen.context, bus).getValue() == doctest::Approx (0.2f).epsilon (0.01));
}

TEST_CASE ("A strip's device slots show the song as it is after a device removed from its menu, or switched off, and undone at once")
{
    // A slot's menu shows what it did at once (DeviceSlots.h: showDeviceMenu()'s changed), and its switch turns as it is
    // clicked, both before the strip's next tick; an Undo before that tick brings the song back to what the strip shows.
    MixerScreen screen;
    auto& song = *screen.song;
    const auto track = phazite::ensureTracks (song, 1)[0];
    const auto eq = phazite::test::addOwnDevice (song, track, phazite::devices::Equalizer::typeID);
    REQUIRE (eq.isValid());
    song.getHistory().clear();
    screen.open();
    auto& strip = screen.stripOf (track);
    auto* effects = dynamic_cast<phazite::ui::DeviceSlots*> (phazite::test::findComponentWithTitle (strip, "Effects"));
    REQUIRE (effects != nullptr);
    const auto switches = [effects] { return phazite::test::findAll<phazite::ui::PowerSwitch> (*effects); };
    REQUIRE (switches().size() == 1);

    SUBCASE ("removed from its menu")
    {
        // What the menu's Remove does: the device removed, the slots shown again at once.
        phazite::removeDevice (screen.context, eq);
        effects->refresh();
        REQUIRE (switches().isEmpty());
        phazite::undo (song);
        screen.showAll();
        CHECK (switches().size() == 1);
    }

    SUBCASE ("switched off by a click")
    {
        // What a click does: the switch turns, and the device is switched off.
        auto* power = switches().getFirst();
        power->setToggleState (false, juce::dontSendNotification);
        REQUIRE (power->onClick != nullptr);
        power->onClick();
        REQUIRE_FALSE (phazite::getEffects (screen.context, track).front().isOn);
        phazite::undo (song);
        REQUIRE (phazite::getEffects (screen.context, track).front().isOn);
        screen.showAll();
        CHECK (switches().getFirst()->getToggleState());
    }
}

TEST_CASE ("What a strip shows of its channel differs in each field")
{
    using Shown = phazite::ui::ChannelStrip::Shown;
    const Shown shown;

    const auto differs = [&shown] (const std::function<void (Shown&)>& change)
    {
        auto other = shown;
        change (other);
        return other != shown;
    };

    CHECK (differs ([] (Shown& s) { s.channel = phazite::Channel {}; }));
    CHECK (differs ([] (Shown& s) { s.volume = { phazite::DeviceID::fromRaw (1), "volume" }; }));
    CHECK (differs ([] (Shown& s) { s.pan = { phazite::DeviceID::fromRaw (1), "pan" }; }));
    CHECK (differs ([] (Shown& s) { s.choosesOutput = ! s.choosesOutput; }));
    CHECK (differs ([] (Shown& s) { s.frozen = ! s.frozen; }));
    CHECK (differs ([] (Shown& s) { s.input.folded = ! s.input.folded; }));
    CHECK (differs ([] (Shown& s) { s.input.takesInstrument = ! s.input.takesInstrument; }));
    CHECK (differs ([] (Shown& s) { s.input.audioInput = "In 1"; }));
    CHECK (differs ([] (Shown& s) { s.input.padOf = "Beat"; }));
    CHECK (differs ([] (Shown& s) { s.input.comingIn.add ("Lead"); }));
    CHECK (differs ([] (Shown& s) { s.muteSolo = phazite::MuteSolo {}; }));
    CHECK (differs ([] (Shown& s) { s.input.instrument.emplace(); }));
    CHECK (differs ([] (Shown& s) { s.effects.push_back ({}); }));
    CHECK (differs ([] (Shown& s) { s.sends.push_back ({}); }));
}

TEST_CASE ("A strip says a track's instrument under its name, apart from its effects, and asks for one when its notes make no sound")
{
    auto song = phazite::createSong();
    const auto track = phazite::ensureTracks (*song, 1)[0];
    phazite::ProjectContext context { phazite::test::getEngineContext() }; // the open project, as the app has it
    setSong (context, song.get());
    phazite::CommandRegistry registry;
    phazite::ui::CommandBridge commands { registry };
    phazite::ui::ChannelStrip strip { commands, context };
    phazite::test::TestWindow window { strip, phazite::ui::ChannelStrip::width, 700 };
    strip.setTrack (track);
    strip.setSelected (true); // in use, so that it offers what can be added

    // The names of the effects' slots, and of the button after them, as the user sees them.
    const auto effectNames = [&strip]
    {
        juce::StringArray texts;

        if (auto* group = phazite::test::findComponentWithTitle (strip, "Effects"))
            for (auto* button : phazite::test::findAll<juce::TextButton> (*group))
                if (button->isVisible())
                    texts.add (button->getButtonText());

        return texts;
    };

    auto& input = inputOf (strip);
    CHECK (input.getButtonText() == juce::String ("+ Input"));
    CHECK (effectNames() == juce::StringArray { "+ Effect" });

    // Notes, and nothing to play them: the strip asks for an instrument, and says why.
    phazite::test::addMidiClip (*song, track, { phazite::BeatPosition(), phazite::BeatPosition::fromBeats (4.0) });
    CHECK (phazite::test::dispatchMessagesUntil ([&] { return input.getTooltip().contains ("no instrument to play them"); }));
    CHECK (input.getButtonText() == juce::String ("+ Instrument"));

    // The instrument is said there, and effects go in their slots.
    const auto synth = phazite::test::setOwnInstrument (*song, track, phazite::devices::Synth::typeID);
    const auto reverb = phazite::test::addOwnDevice (*song, track, phazite::devices::Reverb::typeID);
    REQUIRE (synth.isValid());
    REQUIRE (reverb.isValid());
    const auto synthName = phazite::getDeviceName (*song, synth);
    const auto reverbName = phazite::getDeviceName (*song, reverb);
    CHECK (phazite::test::dispatchMessagesUntil ([&] { return input.getButtonText() == synthName; }));
    CHECK (effectNames().contains (reverbName));
    CHECK (effectNames().contains ("+ Effect"));
    CHECK_FALSE (effectNames().contains (synthName));
    phazite::test::checkChildrenApart (strip);
    setSong (context, nullptr);
}

TEST_CASE ("What can be added shows on the strip in use alone: the selected one, or the one under the pointer; nothing on it moves")
{
    // The owner, 2026-12-22: at rest a strip shows what is there. + Effect, the + of a send and the record switch, unless it is
    // on, show on the strip in use.
    MixerScreen screen;
    auto& song = *screen.song;
    const auto tracks = phazite::ensureTracks (song, 2);

    for (const auto track : tracks)
    {
        REQUIRE (phazite::test::addOwnDevice (song, track, phazite::devices::Equalizer::typeID).isValid());
        phazite::setTrackInput (screen.context, track, "1");
    }

    screen.open();
    screen.showAll();

    const auto offers = [&screen] (phazite::TrackID track)
    {
        auto& strip = screen.stripOf (track);
        auto shown = 0;

        for (auto* button : phazite::test::findAll<juce::Button> (strip))
            if (button->isShowing()
                && (button->getButtonText() == "+ Effect" || button->getTitle() == "Send a Copy Somewhere Else"
                    || dynamic_cast<phazite::ui::ArmButton*> (button) != nullptr))
                ++shown;

        return shown;
    };

    // Where everything else on it stands.
    const auto places = [&screen] (phazite::TrackID track)
    {
        auto& strip = screen.stripOf (track);
        std::vector<juce::Rectangle<int>> found;

        for (const auto* title : { "Volume", "Pan", "EQ", "Effects" })
        {
            auto* part = phazite::test::findComponentWithTitle (strip, title);
            REQUIRE (part != nullptr);
            found.push_back (strip.getLocalArea (part, part->getLocalBounds()));
        }

        return found;
    };

    CHECK (offers (tracks[0]) == 0);
    CHECK (offers (tracks[1]) == 0);
    const auto atRest = places (tracks[0]);

    getSelection (screen.context).selectOnly (tracks[0]);
    phazite::test::dispatchPendingMessages();
    CHECK (screen.stripOf (tracks[0]).isInUse());
    CHECK (offers (tracks[0]) == 3);
    CHECK (offers (tracks[1]) == 0);
    CHECK (places (tracks[0]) == atRest);
    phazite::test::checkChildrenApart (screen.stripOf (tracks[0]));

    // Armed, the switch shows whether the strip is in use or not.
    phazite::setArmed (screen.context, tracks[1], true);
    CHECK (phazite::test::runTimersUntil ([&] { return offers (tracks[1]) == 1; }));
    phazite::setArmed (screen.context, tracks[1], false);
    getSelection (screen.context).deselectAll();
    phazite::test::dispatchPendingMessages();
    CHECK (offers (tracks[0]) == 0);

    // One that only takes in others has no arm switch in use either, as in the playlist, until it has an input.
    phazite::addSendTo (screen.context, tracks[0], tracks[1]);
    phazite::setTrackInput (screen.context, tracks[1], {});
    REQUIRE (phazite::takesInOnly (screen.context, tracks[1]));
    getSelection (screen.context).selectOnly (tracks[1]);
    phazite::test::dispatchPendingMessages();
    CHECK (phazite::test::runTimersUntil ([&] { return offers (tracks[1]) == 2; }));
    phazite::setTrackInput (screen.context, tracks[1], "1");
    CHECK (phazite::test::runTimersUntil ([&] { return offers (tracks[1]) == 3; }));
}

TEST_CASE ("Nothing moves on a strip with no room to spare as it comes into use: its sends stay under the pointer")
{
    MixerScreen screen;
    auto& song = *screen.song;
    const auto track = phazite::ensureTracks (song, 2)[0];

    for (int i = 0; i < 5; ++i)
        REQUIRE (phazite::test::addOwnDevice (song, track, phazite::devices::Equalizer::typeID).isValid());

    for (const auto* name : { "Space", "Echo" })
        REQUIRE (phazite::addSend (song, track, phazite::test::addTrackNamed (song, name), false).isValid());

    screen.open();

    for (const auto height : { 300, 330, 360 }) // too low for all of it, and about as tall as it needs
    {
        CAPTURE (height);
        screen.window->setSize (1400, height);
        getSelection (screen.context).deselectAll();
        screen.showAll();
        auto& strip = screen.stripOf (track);
        const auto places = [&strip]
        {
            std::vector<juce::Rectangle<int>> found;

            for (auto* row : phazite::test::findAll<phazite::ui::strip::RowButton> (strip))
                if (row->isVisible())
                    found.push_back (strip.getLocalArea (row, row->getLocalBounds()));

            for (auto* send : phazite::test::findAll<phazite::ui::strip::SendRow> (strip))
                found.push_back (strip.getLocalArea (send, send->getLocalBounds()));

            return found;
        };
        CHECK_FALSE (strip.isInUse());
        const auto atRest = places();
        getSelection (screen.context).selectOnly (track);
        phazite::test::dispatchPendingMessages();
        CHECK (strip.isInUse());

        // The output's row alone gives way, at its right end, to the button that adds a send.
        auto inUse = places();
        REQUIRE (inUse.size() == atRest.size());

        for (size_t i = 0; i < inUse.size(); ++i)
            CHECK (inUse[i].getTopLeft() == atRest[i].getTopLeft());
    }
}

TEST_CASE ("A click on a strip's fader doesn't leave the strip in use once the pointer has gone; the Tab key brings it into use, and "
           "goes on to its record switch")
{
    MixerScreen screen;
    const auto tracks = phazite::ensureTracks (*screen.song, 2);

    for (const auto track : tracks)
        phazite::setTrackInput (screen.context, track, "1");

    screen.open();
    screen.showAll();
    auto& strip = screen.stripOf (tracks[0]);
    auto* fader = dynamic_cast<juce::Slider*> (phazite::test::findComponentWithTitle (strip, "Volume"));
    REQUIRE (fader != nullptr);
    phazite::test::Mouse mouse (*screen.mixer);
    const auto thumb = screen.mixer->getLocalPoint (
        fader, juce::Point<int> (fader->getWidth() / 2, juce::roundToInt (fader->getPositionOfValue (fader->getValue()))));
    mouse.click (thumb);
    REQUIRE (fader->hasKeyboardFocus (true));
    CHECK (strip.isInUse()); // under the pointer
    mouse.moveTo ({ 1000, 300 });
    CHECK (phazite::test::runTimersUntil ([&strip] { return ! strip.isInUse(); }));
    CHECK (fader->hasKeyboardFocus (true));

    // By the Tab key, first to the switch every strip has, then to the one that shows only now.
    screen.mixer->grabKeyboardFocus();

    for (int i = 0; i < 20 && ! strip.hasKeyboardFocus (true); ++i)
        screen.window->pressKey (juce::KeyPress (juce::KeyPress::tabKey));

    REQUIRE (strip.hasKeyboardFocus (true));
    CHECK (strip.isInUse());
    CHECK (dynamic_cast<phazite::ui::TrackSwitch*> (juce::Component::getCurrentlyFocusedComponent()) != nullptr);
    screen.window->pressKey (juce::KeyPress (juce::KeyPress::tabKey));
    CHECK (dynamic_cast<phazite::ui::ArmButton*> (juce::Component::getCurrentlyFocusedComponent()) != nullptr);
    CHECK (strip.isInUse());

    // Its track deleted, the strip goes with the focus in it: its parts first, while it is whole.
    phazite::test::LeavingWatch watch;
    juce::Component::getCurrentlyFocusedComponent()->addComponentListener (&watch);
    phazite::deleteTracks (*screen.song, { tracks[0] }, nullptr);
    phazite::test::dispatchPendingMessages();
    CHECK (watch.leftFirst);
}

TEST_CASE ("A strip's highest peak is of all that played since the song started, its strip there or not, and a click starts it again")
{
    // Kept by the strips' own meters it was of what they had seen: a track that clipped while the playlist showed said nothing in
    // the mixer (a reviewer, 2026-12-22).
    phazite::test::TestSong song;
    const auto track = song.addTrack ("Tone");
    const auto device = phazite::test::addTestDevice (*phazite::findSong (song.context), track, phazite::test::TestFrequency::typeID);
    phazite::test::setValueAsControl (*phazite::findSong (song.context), { device, "frequency" }, 10000.0f); // half of full scale
    const auto setVolume = [&song, track] (float decibels)
    { phazite::getVolume (song.context, track).setValue (phazite::decibelsToFaderPosition (decibels)); };

    phazite::test::EnginePlayback playback;
    song.run ("transport.playStop");
    playback.play (0.5);
    setVolume (-24.0f);
    playback.play (0.5);

    // The strip made now.
    phazite::CommandRegistry registry;
    phazite::ui::CommandBridge commands { registry };
    phazite::ui::ChannelStrip strip { commands, song.context, track };
    phazite::test::TestWindow window { strip, phazite::ui::ChannelStrip::width, 600 };
    auto* peak = phazite::test::findAll<phazite::ui::strip::PeakNumber> (strip).getFirst();
    REQUIRE (peak != nullptr);
    juce::SharedResourcePointer<phazite::ui::DisplayTicker> ticker;
    const auto says = [&] (const char* text)
    {
        for (int i = 0; i < 8; ++i)
            ticker->tickNow();

        INFO (peak->getDescription() << " for " << text);
        return peak->getDescription() == text;
    };
    CHECK (says ("-6.0 dB"));

    // A jump while it plays is no start.
    phazite::movePlayhead (song.context, phazite::BeatPosition::fromBeats (8.0));
    playback.play (0.3);
    CHECK (says ("-6.0 dB"));

    // Clicked, it starts again from what plays next.
    phazite::test::Mouse mouse (*peak);
    mouse.click (peak->getLocalBounds().getCentre());
    playback.play (0.3);
    CHECK (says ("-30.0 dB"));

    // A stop keeps it, and a new start begins it again.
    setVolume (0.0f);
    playback.play (0.3);
    setVolume (-24.0f);
    playback.play (0.3);
    song.run ("transport.playStop");
    playback.play (0.3);
    CHECK (says ("-6.0 dB"));
    song.run ("transport.playStop");
    playback.play (0.3);
    CHECK (says ("-30.0 dB"));
}

TEST_CASE ("A folder's strip says how many tracks it holds, and a click on that folds them away, as its row in the playlist does")
{
    MixerScreen screen;
    auto& song = *screen.song;
    const auto tracks = phazite::ensureTracks (song, 3);
    const auto folder = phazite::groupIntoFolder (song, { tracks[0], tracks[1] }, nullptr);
    REQUIRE (folder.isValid());
    song.getHistory().clear();
    screen.open();

    const auto shows = [&screen] (phazite::TrackID track)
    {
        for (auto* strip : phazite::test::findAll<phazite::ui::ChannelStrip> (*screen.mixer))
            if (strip->getTrack() == track)
                return true;

        return false;
    };

    auto& input = inputOf (screen.stripOf (folder));
    CHECK (input.getButtonText() == juce::String ("2 tracks"));
    REQUIRE (shows (tracks[0]));
    REQUIRE (shows (tracks[2]));

    REQUIRE (input.onClicked != nullptr);
    input.onClicked (false);
    phazite::test::dispatchPendingMessages();
    CHECK_FALSE (shows (tracks[0]));
    CHECK_FALSE (shows (tracks[1]));
    CHECK (shows (tracks[2]));
    CHECK (phazite::getTrackRow (screen.context, folder)->collapsed);
    CHECK_FALSE (song.getHistory().canUndo()); // how the song shows, not an undo step
    screen.showAll();
    CHECK (input.getTooltip().contains ("Shows the folder's tracks"));

    // Unfolded in the playlist: here too.
    phazite::setCollapsed (screen.context, folder, false);
    phazite::test::dispatchPendingMessages();
    CHECK (shows (tracks[0]));
    CHECK (shows (tracks[1]));
}

TEST_CASE ("Every fader stands level with the master's, whose decibels serve them all, and a line runs across to them while one is held")
{
    // The owner, 2026-12-22: "what if those faders line up with the master one, and the master fader does have the db text
    // markers". In a strip selected and one not, a folder's, and whatever each holds.
    MixerScreen screen;
    auto& song = *screen.song;
    const auto tracks = phazite::ensureTracks (song, 3);
    REQUIRE (phazite::groupIntoFolder (song, { tracks[2] }, nullptr).isValid());
    REQUIRE (phazite::test::addTrackNamed (song, "Reverb").isValid());

    for (int i = 0; i < 5; ++i)
        REQUIRE (phazite::test::addOwnDevice (song, tracks[0], phazite::devices::Reverb::typeID).isValid());

    screen.open();
    getSelection (screen.context).selectOnly (tracks[1]);
    screen.showAll();
    auto* masterFader = dynamic_cast<juce::Slider*> (phazite::test::findComponentWithTitle (*screen.mixer, "Master volume"));
    REQUIRE (masterFader != nullptr);

    for (const auto height : { 600, 400, 300 })
    {
        CAPTURE (height);
        screen.window->setSize (1400, height);
        const auto place = screen.mixer->getLocalArea (masterFader, masterFader->getLocalBounds());
        const auto strips = phazite::test::findAll<phazite::ui::ChannelStrip> (*screen.mixer);
        REQUIRE (strips.size() == 5);

        for (auto* strip : strips)
        {
            auto* fader = dynamic_cast<juce::Slider*> (phazite::test::findComponentWithTitle (*strip, "Volume"));
            REQUIRE (fader != nullptr);
            const auto own = screen.mixer->getLocalArea (fader, fader->getLocalBounds());
            CHECK (own.getY() == place.getY());
            CHECK (own.getHeight() == place.getHeight());

            for (const auto decibels : { 6.0f, 0.0f, -12.0f })
                CHECK (fader->getPositionOfValue (phazite::decibelsToFaderPosition (decibels))
                       == doctest::Approx (masterFader->getPositionOfValue (phazite::decibelsToFaderPosition (decibels))));
        }
    }

    // Held, the first track's fader has a line from it to the master's numbers, on the thumb's row; let go, none.
    screen.window->setSize (1400, 600);
    auto& strip = screen.stripOf (tracks[0]);
    auto* fader = dynamic_cast<juce::Slider*> (phazite::test::findComponentWithTitle (strip, "Volume"));
    REQUIRE (fader != nullptr);

    const auto findLine = [&screen]() -> std::optional<juce::Rectangle<int>>
    {
        for (auto* each : phazite::test::findAll<juce::Component> (*screen.mixer))
            if (each->isVisible() && each->getHeight() == 1 && each->getWidth() > 200)
                return screen.mixer->getLocalArea (each, each->getLocalBounds());

        return std::nullopt;
    };

    CHECK_FALSE (findLine().has_value());
    phazite::test::Mouse mouse (*fader);
    const juce::Point<int> thumb (fader->getWidth() / 2, juce::roundToInt (fader->getPositionOfValue (fader->getValue())));
    mouse.press (thumb);
    mouse.dragTo (thumb.translated (0, 30));
    const auto line = findLine();
    REQUIRE (line.has_value());
    const auto thumbY = screen.mixer->getLocalPoint (fader, juce::Point<float> (0.0f, fader->getPositionOfValue (fader->getValue()))).y;
    CHECK (std::abs ((float) line->getY() - thumbY) <= 1.0f);
    CHECK (line->getX() >= screen.mixer->getLocalArea (&strip, strip.getLocalBounds()).getRight() - 4);
    CHECK (line->getRight() <= screen.mixer->getLocalArea (masterFader, masterFader->getLocalBounds()).getX());

    // Escape puts the thumb back where it was, and the line goes with it, the button still down.
    const auto pressedY = screen.mixer->getLocalPoint (fader, thumb).y;
    screen.window->pressKey (juce::KeyPress (juce::KeyPress::escapeKey));
    CHECK (phazite::test::runTimersUntil (
        [&]
        {
            const auto now = findLine();
            return now.has_value() && std::abs (now->getY() - pressedY) <= 1;
        }));
    mouse.release();
    CHECK_FALSE (findLine().has_value());
}

TEST_CASE ("A strip lists its devices a line each, with no knobs, over a fader as tall in every strip")
{
    // The owner (2026-10-30): the mixer showed knobs for effects' parameters, and a strip with many effects squeezed its
    // fader shorter than its neighbours'.
    auto song = phazite::createSong();
    const auto busy = phazite::ensureTracks (*song, 2)[0];

    for (int i = 0; i < 6; ++i)
        phazite::test::addOwnDevice (*song, busy, phazite::devices::Reverb::typeID);

    phazite::ProjectContext context { phazite::test::getEngineContext() };
    setSong (context, song.get());
    phazite::CommandRegistry registry;
    phazite::ui::CommandBridge commands { registry };
    phazite::ui::MixerView mixer { commands, context };
    phazite::test::TestWindow window { mixer, 900, 700 };
    phazite::test::dispatchPendingMessages();

    for (const auto height : { 700, 420 })
    {
        CAPTURE (height);
        window.setSize (900, height);
        const auto strips = phazite::test::findAll<phazite::ui::ChannelStrip> (mixer);
        REQUIRE (strips.size() == 2);

        const auto fader = [] (juce::Component& strip)
        {
            auto* found = phazite::test::findComponentWithTitle (strip, "Volume");
            REQUIRE (found != nullptr);
            return found->getHeight();
        };

        CHECK (fader (*strips[0]) == fader (*strips[1]));
        CHECK (fader (*strips[0]) > height / 2); // most of the strip's height, for a fine setting

        // The busy strip's six effects, each a line with its switch and name only; they scroll in what is left.
        auto* effects = phazite::test::findComponentWithTitle (*strips[0], "Effects");
        REQUIRE (effects != nullptr);
        CHECK (phazite::test::findAll<phazite::ui::Knob> (*effects).isEmpty());
        CHECK (effects->getHeight() <= 7 * phazite::ui::strip::rowPitch);
        phazite::test::checkChildrenApart (*strips[0]);
    }

    setSong (context, nullptr);
}

TEST_CASE ("A strip's sends and its output are one list of where its sound goes, at its foot, under its effects; too full, they scroll")
{
    // The owner, 2026-12-22: the output is a send too, in a way. Each send has a row, right over the output's, which stands in
    // the same place in every strip.
    MixerScreen screen;
    auto& song = *screen.song;
    const auto tracks = phazite::ensureTracks (song, 3);

    for (int i = 0; i < 4; ++i)
        REQUIRE (phazite::test::addOwnDevice (song, tracks[1], phazite::devices::Reverb::typeID).isValid());

    const auto space = phazite::test::addTrackNamed (song, "Space"), echo = phazite::test::addTrackNamed (song, "Echo");
    REQUIRE (space.isValid());
    REQUIRE (echo.isValid());

    for (const auto track : { tracks[1], tracks[2] })
        for (const auto to : { space, echo })
            REQUIRE (phazite::addSend (song, track, to, false).isValid());

    screen.open();
    screen.showAll();

    const auto rowsOf = [&screen] (phazite::TrackID track)
    {
        std::vector<juce::Rectangle<int>> places;
        auto& strip = screen.stripOf (track);

        for (auto* send : phazite::test::findAll<phazite::ui::strip::SendRow> (strip))
            places.push_back (strip.getLocalArea (send, send->getLocalBounds()));

        std::sort (places.begin(), places.end(), [] (const auto& a, const auto& b) { return a.getY() < b.getY(); });
        return places;
    };

    const auto outputOf = [&screen] (phazite::TrackID track)
    {
        auto* out = phazite::test::findComponentWithTitle (screen.stripOf (track), "Output");
        REQUIRE (out != nullptr);
        return out->getBounds();
    };

    // No send, no row; two, two rows, as far apart as every row, the last right over the output's.
    CHECK (rowsOf (tracks[0]).empty());

    for (const auto track : { tracks[1], tracks[2] })
    {
        const auto rows = rowsOf (track);
        REQUIRE (rows.size() == 2);
        CHECK (rows[1].getY() - rows[0].getY() == phazite::ui::strip::rowPitch);
        CHECK (outputOf (track).getY() - rows[1].getY() == phazite::ui::strip::rowPitch);
        CHECK (rows[0].getX() == outputOf (track).getX());
        CHECK (outputOf (track) == outputOf (tracks[0]));
        phazite::test::checkChildrenApart (screen.stripOf (track));
    }

    // Too low for four effects and two sends: the sends follow the effects, none over another, and they scroll together.
    screen.window->setSize (1400, 240);
    screen.showAll();
    auto* view = phazite::test::findAll<juce::Viewport> (screen.stripOf (tracks[1])).getFirst();
    REQUIRE (view != nullptr);
    CHECK (view->getViewedComponent()->getHeight() > view->getHeight());
    phazite::test::checkChildrenApart (*view->getViewedComponent());
}

TEST_CASE ("A selected strip stands lighter than the others, whole, with what is on it, and less so shown below; what it says reads")
{
    // The owner, 2026-12-22: "Lighter strip as the highlight makes more sense to me and is easily understandable". It was a wash
    // of the track's colour on its name, as little as 1.15:1 against its neighbours. No outline: that is the keyboard's focus.
    phazite::ui::LookAndFeel lookAndFeel;
    MixerScreen screen;
    const auto tracks = phazite::ensureTracks (*screen.song, 1);
    REQUIRE (phazite::test::addOwnDevice (*screen.song, tracks[0], phazite::devices::Reverb::typeID).isValid());
    screen.open();
    screen.window->setLookAndFeel (&lookAndFeel);
    const juce::ScopeGuard noLook { [&screen] { screen.window->setLookAndFeel (nullptr); } };
    screen.showAll();
    auto& strip = screen.stripOf (tracks[0]);

    for (const auto theme : { phazite::ui::ThemeName::dark, phazite::ui::ThemeName::light, phazite::ui::ThemeName::porcelainDark,
                              phazite::ui::ThemeName::porcelainLight, phazite::ui::ThemeName::slateDark, phazite::ui::ThemeName::slateLight,
                              phazite::ui::ThemeName::highContrast })
    {
        CAPTURE (static_cast<int> (theme));
        strip.setSelected (false);
        strip.setShownBelow (false);
        lookAndFeel.setTheme (theme);
        screen.window->sendLookAndFeelChange();
        const auto plain = phazite::ui::getPalette (theme).surfaceRaised;

        // Its plate, half-way down, right of the rows and left of the fader's column.
        const auto plate = [&strip]
        {
            return strip.createComponentSnapshot (strip.getLocalBounds())
                .getPixelAt (phazite::ui::strip::plateInset + 3, strip.getHeight() / 2);
        };

        CHECK (plate() == plain);
        strip.setSelected (true);
        const auto selected = plate();
        CHECK (selected == phazite::ui::getLiftedSurface (plain, theme, phazite::ui::Lift::selected));
        CHECK (selected.getPerceivedBrightness() > plain.getPerceivedBrightness());

        // All that stands on it with it: its palette's text and muted text read on it.
        const auto& p = phazite::ui::getPalette (strip);
        CHECK (p.surfaceRaised == selected);
        CHECK (phazite::ui::getContrastRatio (p.text, selected) >= 4.5);
        CHECK (phazite::ui::getContrastRatio (p.textMuted, selected) >= 4.5);

        // Shown below without being selected: between the two.
        strip.setSelected (false);
        strip.setShownBelow (true);
        const auto shown = plate();
        CHECK (shown == phazite::ui::getLiftedSurface (plain, theme, phazite::ui::Lift::shown));
        CHECK (shown.getPerceivedBrightness() < selected.getPerceivedBrightness());

        // The theme switched while it stands lifted: the lifted look goes with it.
        strip.setSelected (true);
        lookAndFeel.setTheme (phazite::ui::ThemeName::slateDark);
        screen.window->sendLookAndFeelChange();
        CHECK (plate()
               == phazite::ui::getLiftedSurface (phazite::ui::getPalette (phazite::ui::ThemeName::slateDark).surfaceRaised,
                                                 phazite::ui::ThemeName::slateDark, phazite::ui::Lift::selected));

        // The routing's outline, faint, on one that isn't selected.
        strip.setSelected (false);
        strip.setShownBelow (false);
        const auto edge = [&strip]
        {
            return strip.createComponentSnapshot (strip.getLocalBounds())
                .getPixelAt (phazite::ui::strip::plateInset, strip.getHeight() / 2);
        };
        const auto bare = edge();
        strip.setRelated (true);
        CHECK (edge() != bare);
        strip.setRelated (false);
    }
}

TEST_CASE ("An EQ's and a filter's slot show their curve, worked out again as a band is moved, and no other slot has one")
{
    // The owner, 2026-12-22: what the mixer's list shows that the Devices view can't, on every track at once.
    MixerScreen screen;
    auto& song = *screen.song;
    const auto track = phazite::ensureTracks (song, 1)[0];
    const auto eq = phazite::test::addOwnDevice (song, track, phazite::devices::Equalizer::typeID);
    REQUIRE (phazite::test::addOwnDevice (song, track, phazite::devices::Reverb::typeID).isValid());
    REQUIRE (eq.isValid());
    screen.open();
    screen.showAll();
    auto& strip = screen.stripOf (track);

    // The part of a slot between its name and its switch, as it is painted.
    const auto paintedBeside = [&strip] (const juce::String& device)
    {
        auto* name = phazite::test::findComponentWithTitle (strip, device);
        REQUIRE (name != nullptr);
        auto* slot = name->getParentComponent();
        return slot->createComponentSnapshot (
            slot->getLocalBounds().withTrimmedLeft (slot->getWidth() / 2).withTrimmedRight (phazite::ui::strip::slotPowerWidth + 2));
    };

    const auto colours = [] (const juce::Image& image)
    {
        std::set<juce::uint32> found;

        for (int y = 5; y < image.getHeight() - 5; ++y)
            for (int x = 0; x < image.getWidth(); ++x)
                found.insert (image.getPixelAt (x, y).getARGB());

        return found.size();
    };

    CHECK (colours (paintedBeside ("EQ")) > colours (paintedBeside ("Reverb"))); // a line on it

    // Its bands switched on and up: the line rises.
    const auto before = paintedBeside ("EQ");
    auto handle = phazite::getDeviceHandle (screen.context, eq);

    for (const auto* id : { "band1On", "band2On", "band3On", "band4On" })
        handle.getParameter (id).setValue (1.0f);

    for (const auto* id : { "band1Gain", "band2Gain", "band3Gain", "band4Gain" })
        handle.getParameter (id).setValue (12.0f);

    REQUIRE (handle.getParameter ("band2Gain").getBaseValue() == doctest::Approx (12.0f));
    CHECK (phazite::test::runTimersUntil (
        [&]
        {
            const auto after = paintedBeside ("EQ");

            for (int y = 0; y < after.getHeight(); ++y)
                for (int x = 0; x < after.getWidth(); ++x)
                    if (after.getPixelAt (x, y) != before.getPixelAt (x, y))
                        return true;

            return false;
        }));
}

TEST_CASE ("A strip's effects have their switches in one column, whatever their names and whatever else their slots show")
{
    // The owner, 2026-11-19: "those green bubble should be steady at a specific x location, and not shift". A slot with a
    // reduction meter took the meter off its right first, which put its switch further left than its neighbours'.
    auto song = phazite::createSong();
    const auto track = phazite::ensureTracks (*song, 1)[0];
    phazite::ProjectContext context { phazite::test::getEngineContext() };
    setSong (context, song.get());
    phazite::test::addOwnDevice (*song, track, phazite::devices::Equalizer::typeID);
    const auto container = phazite::addContainer (context, track);
    REQUIRE (container.isValid());
    phazite::renameContainer (context, container, "A container with a name far longer than its slot");
    phazite::test::addOwnDevice (*song, track, phazite::devices::Compressor::typeID);

    // Played by Phazite's engine, which the devices' readings come from.
    phazite::test::EnginePlayback playback;
    playback.play (0.05);
    phazite::CommandRegistry registry;
    phazite::ui::CommandBridge commands { registry };
    phazite::ui::ChannelStrip strip { commands, context };
    phazite::test::TestWindow window { strip, phazite::ui::ChannelStrip::width, 700 };
    strip.setTrack (track);
    phazite::test::dispatchPendingMessages();

    auto* effects = phazite::test::findComponentWithTitle (strip, "Effects");
    REQUIRE (effects != nullptr);
    const auto switches = phazite::test::findAll<phazite::ui::PowerSwitch> (*effects);
    REQUIRE (switches.size() == 3);

    // The compressor's slot shows how far it turns the sound down: along its foot, short of its switch.
    auto* meter = phazite::test::findComponentWithTitle (*effects, "Gain reduction");
    REQUIRE (meter != nullptr);
    auto* meterSwitch = phazite::test::findAll<phazite::ui::PowerSwitch> (*meter->getParentComponent()).getFirst();
    REQUIRE (meterSwitch != nullptr);
    const auto inStrip = [&strip] (juce::Component& c) { return strip.getLocalArea (&c, c.getLocalBounds()); };
    CHECK (inStrip (*meter).getRight() <= inStrip (*meterSwitch).getX());

    for (auto* powerSwitch : switches)
    {
        CHECK (powerSwitch->isShowing());
        CHECK (inStrip (*powerSwitch).getX() == inStrip (*switches[0]).getX());
        CHECK (inStrip (*powerSwitch).getWidth() == inStrip (*switches[0]).getWidth());
    }

    setSong (context, nullptr);
}

TEST_CASE ("A slot made before its device plays gets its meter of how far the device turns the sound down once it plays")
{
    // A device's slot can be made before what plays the song plays the device (the song not yet played; a device replaced
    // from its slot's menu, whose slots are shown again at once, before the song's next plan): the slot, kept as the strip
    // shows its channel again later, gets its meter then.
    auto song = phazite::createSong();
    const auto track = phazite::ensureTracks (*song, 1)[0];
    phazite::ProjectContext context { phazite::test::getEngineContext() };
    setSong (context, song.get());
    const auto eq = phazite::test::addOwnDevice (*song, track, phazite::devices::Equalizer::typeID);
    phazite::test::addOwnDevice (*song, track, phazite::devices::Compressor::typeID);
    phazite::CommandRegistry registry;
    phazite::ui::CommandBridge commands { registry };
    phazite::ui::ChannelStrip strip { commands, context };
    phazite::test::TestWindow window { strip, phazite::ui::ChannelStrip::width, 700 };
    strip.setTrack (track);
    phazite::test::dispatchPendingMessages();

    auto* effects = phazite::test::findComponentWithTitle (strip, "Effects");
    REQUIRE (effects != nullptr);
    auto* compressorName = phazite::test::findComponentWithTitle (*effects, "Compressor");
    REQUIRE (compressorName != nullptr);
    REQUIRE (phazite::test::findComponentWithTitle (*effects, "Gain reduction") == nullptr); // nothing plays it yet

    // Played; then the channel shown again, for an edit of its own.
    phazite::test::EnginePlayback playback;
    playback.play (0.05);
    phazite::setDeviceOn (context, eq, false);
    phazite::test::dispatchPendingMessages();
    REQUIRE (phazite::test::runTimersUntil ([&strip] { return ! strip.isRefreshDue(); }));

    REQUIRE (phazite::test::findComponentWithTitle (*effects, "Compressor") == compressorName); // the same slot
    auto* meter = phazite::test::findComponentWithTitle (*effects, "Gain reduction");
    REQUIRE (meter != nullptr);
    CHECK (meter->getParentComponent() == compressorName); // on the slot's button, which is the whole slot
    CHECK (meter->isVisible());
    CHECK_FALSE (meter->getBounds().isEmpty());

    setSong (context, nullptr);
}

TEST_CASE ("A strip says how many tracks come into its channel, by a send or an output, and asks for something while nothing does")
{
    MixerScreen screen;
    auto& song = *screen.song;
    const auto tracks = phazite::ensureTracks (song, 2);
    phazite::setTrackName (song, tracks[0], "Lead");
    phazite::setTrackName (song, tracks[1], "Pad");
    const auto reverb = phazite::test::addTrackNamed (song, "Reverb");
    screen.open();
    auto& input = inputOf (screen.stripOf (reverb));
    CHECK (input.getButtonText() == juce::String ("+ Input"));

    // Each once, a send or an output, and one that does both; and beside the track's own sound.
    REQUIRE (phazite::addSend (song, tracks[0], reverb, false).isValid());
    screen.showAll();
    CHECK (input.getButtonText() == juce::String ("From 1 track"));
    CHECK (input.getTooltip().contains ("Lead"));
    phazite::setOutput (screen.context, tracks[1], reverb);
    REQUIRE (phazite::addSend (song, tracks[1], reverb, false).isValid());
    screen.showAll();
    CHECK (input.getButtonText() == juce::String ("From 2 tracks"));
    phazite::test::setOwnInstrument (song, reverb, phazite::devices::Synth::typeID);
    screen.showAll();
    CHECK (input.getButtonText() == juce::String ("Synth + 2 in"));
    CHECK (input.getTooltip().contains ("Lead and Pad"));

    // A folder's own tracks aren't what comes in from elsewhere.
    const auto bus = phazite::groupIntoFolder (song, { tracks[0] }, nullptr);
    REQUIRE (phazite::addSend (song, tracks[1], bus, false).isValid());
    screen.showAll();
    CHECK (inputOf (screen.stripOf (bus)).getButtonText() == juce::String ("1 track + 1 in"));
}

TEST_CASE ("A device's Replace opens what can take its place as a submenu, as Automate does, and choosing one there replaces it")
{
    // The owner, 2026-11-19: "the replace... item for the effect or instrument menu should be a hover to expand the options (like
    // the automate option above it), rather than requiring a click to access".
    auto song = phazite::createSong();
    const auto track = phazite::ensureTracks (*song, 1)[0];
    phazite::ProjectContext context { phazite::test::getEngineContext() };
    setSong (context, song.get());
    phazite::test::setOwnInstrument (*song, track, phazite::devices::Synth::typeID);
    phazite::test::addOwnDevice (*song, track, phazite::devices::Reverb::typeID);
    phazite::CommandRegistry registry;
    phazite::ui::CommandBridge commands { registry };
    phazite::ui::ChannelStrip strip { commands, context };
    phazite::test::TestWindow window { strip, phazite::ui::ChannelStrip::width, 700 };
    strip.setTrack (track);

    const auto menuOf = [&] (const phazite::DeviceSlot& device, phazite::ui::DevicePlace place)
    { return phazite::ui::makeDeviceMenu (context, commands, device, place, track, 0, 1, false, strip, nullptr); };

    // An effect: the other effects, as the add menu has them, and no item that opens another menu.
    {
        const auto menu = menuOf (phazite::getEffects (context, track).front(), phazite::ui::DevicePlace::effect);
        const auto* replace = phazite::test::findMenuItem (menu, { "Replace" });
        REQUIRE (replace != nullptr);
        CHECK (replace->subMenu != nullptr);
        CHECK (phazite::test::findMenuItem (menu, { "Replace..." }) == nullptr);
        CHECK (phazite::test::findMenuItem (menu, { "Replace", "Synth" }) == nullptr);
        REQUIRE (phazite::test::runMenuItem (menu, { "Replace", "Delay" }));
        REQUIRE (phazite::getEffects (context, track).size() == 1);
        CHECK (phazite::getEffects (context, track).front().name == juce::String ("Delay"));
    }

    // The instrument: the instruments, an instrument container first.
    {
        const auto instrument = phazite::getInstrument (context, track);
        REQUIRE (instrument.has_value());
        const auto menu = menuOf (*instrument, phazite::ui::DevicePlace::instrument);
        juce::PopupMenu::MenuItemIterator first (*phazite::test::findMenuItem (menu, { "Replace" })->subMenu);
        REQUIRE (first.next());
        CHECK (first.getItem().text == juce::String ("Container"));
        REQUIRE (phazite::test::runMenuItem (menu, { "Replace", "Sampler" }));
        CHECK (phazite::getInstrument (context, track)->name == juce::String ("Sampler"));
    }

    setSong (context, nullptr);
}

TEST_CASE ("A right-click on a strip's fader shows its menu at the pointer, not beside the whole fader")
{
    // The owner, 2026-11-19: a right-click's menu "appears way off target from where it should be (near your pointer...)".
    phazite::ui::LookAndFeel lookAndFeel;
    juce::LookAndFeel::setDefaultLookAndFeel (&lookAndFeel);
    const juce::ScopeGuard noLook { [] { juce::LookAndFeel::setDefaultLookAndFeel (nullptr); } };
    const phazite::test::ScopedDisplay display; // JUCE places a menu on its display
    auto song = phazite::createSong();
    phazite::ensureTracks (*song, 2);
    phazite::ProjectContext context { phazite::test::getEngineContext() };
    setSong (context, song.get());
    phazite::CommandRegistry registry;
    phazite::ui::CommandBridge commands { registry };
    phazite::ui::MixerView mixer { commands, context };
    phazite::test::TestWindow window { mixer, 900, 700 };
    phazite::ui::setPopupsInside (window); // as in the main window, on frosted glass
    phazite::test::dispatchPendingMessages();

    const auto strips = phazite::test::findAll<phazite::ui::ChannelStrip> (mixer);
    REQUIRE (! strips.isEmpty());
    auto* fader = phazite::test::findComponentWithTitle (*strips[0], "Volume");
    REQUIRE (fader != nullptr);

    // Low on it.
    const juce::Point<int> at (fader->getWidth() / 2, fader->getHeight() - 8);
    phazite::test::Mouse mouse (*fader);
    mouse.press (at, juce::ModifierKeys::rightButtonModifier);
    CHECK (phazite::test::isMenuShownAt (fader->localPointToGlobal (at)));
    juce::PopupMenu::dismissAllActiveMenus();
    mouse.release();
    phazite::test::dispatchPendingMessages();
    setSong (context, nullptr);
}

TEST_CASE ("The mixer's strips stand in the playlist's order, and what the selected channel sends to is outlined")
{
    auto song = phazite::createSong();
    const auto tracks = phazite::ensureTracks (*song, 2);
    const auto reverb = phazite::test::addTrackNamed (*song, "Reverb");
    phazite::moveTracksAfter (*song, { reverb }, {}); // first in the playlist, and so in the mixer

    phazite::ProjectContext context { phazite::test::getEngineContext() }; // the open project, as the app has it
    setSong (context, song.get());
    auto& selection = getSelection (context);
    phazite::CommandRegistry registry;
    phazite::ui::CommandBridge commands { registry };
    phazite::ui::MixerView mixer { commands, context };
    phazite::test::TestWindow window { mixer, 900, 600 };
    phazite::test::dispatchPendingMessages();

    const auto strips = phazite::test::findAll<phazite::ui::ChannelStrip> (mixer);
    REQUIRE (strips.size() == 3);
    CHECK (strips[0]->getTrack() == reverb);
    CHECK (strips[1]->getTrack() == tracks[0]);
    CHECK (strips[1]->getX() == strips[0]->getRight());

    // Selecting a track that sends to the reverb outlines the reverb's strip, and the other way round.
    REQUIRE (phazite::addSend (*song, tracks[0], reverb, false).isValid());
    selection.selectOnly (tracks[0]);
    phazite::test::dispatchPendingMessages();
    CHECK (strips[0]->isRelated());
    CHECK_FALSE (strips[2]->isRelated());

    selection.selectOnly (reverb);
    phazite::test::dispatchPendingMessages();
    CHECK (strips[1]->isRelated());
    CHECK_FALSE (strips[2]->isRelated());

    selection.deselectAll();
    setSong (context, nullptr);
}

TEST_CASE ("The mixer has no row of its own: a slim column after the strips adds a track, and a sidechain outlines both its ends")
{
    auto song = phazite::createSong();
    phazite::ensureTracks (*song, 2);
    phazite::ProjectContext context { phazite::test::getEngineContext() }; // the open project, as the app has it
    setSong (context, song.get());
    const auto tracks = phazite::getAllPlaylistTracks (context);
    REQUIRE (tracks.size() == 2);
    phazite::CommandRegistry registry;
    phazite::ui::CommandBridge commands { registry };
    phazite::ui::MixerView mixer { commands, context };
    phazite::test::TestWindow window { mixer, 900, 600 };
    phazite::test::dispatchPendingMessages();

    // The strips start at the mixer's top, and the column, as tall as they are, stands after the last of them.
    const auto strips = phazite::test::findAll<phazite::ui::ChannelStrip> (mixer);
    REQUIRE (strips.size() == 2);
    CHECK (strips[0]->getScreenY() == mixer.getScreenY());
    auto* add = phazite::test::findComponentWithTitle (mixer, "New Track");
    REQUIRE (add != nullptr);
    CHECK (add->isShowing());
    CHECK (add->getScreenX() >= strips[1]->getScreenBounds().getRight());
    CHECK (add->getHeight() == strips[1]->getHeight());
    phazite::test::Mouse mouse (*add);
    mouse.click (add->getLocalBounds().getCentre());
    phazite::test::dispatchPendingMessages();
    const auto now = phazite::getAllPlaylistTracks (context);
    REQUIRE (now.size() == 3);
    CHECK (now[0] == tracks[0]);
    CHECK (now[1] == tracks[1]); // the new one last, where the column stands, and selected
    CHECK (context.getSongSelection().isSelected (now[2]));
    CHECK (phazite::describeUndo (song.get()) == juce::String ("Undo Add Track"));
    phazite::undo (*song);
    phazite::test::dispatchPendingMessages();

    // A sidechain links its two ends: selecting the kick outlines the bass that ducks under it, and the other way round.
    phazite::duckUnder (context, tracks[1], tracks[0]);
    auto& selection = context.getSongSelection();
    selection.selectOnly (tracks[0]);
    phazite::test::dispatchPendingMessages();
    CHECK (strips[1]->isRelated());

    selection.selectOnly (tracks[1]);
    phazite::test::dispatchPendingMessages();
    CHECK (strips[0]->isRelated());

    selection.clear();
    setSong (context, nullptr);
}

namespace
{
// A mixer of many tracks in a window that shows a few of them, as the app has it.
struct BigMixer
{
    explicit BigMixer (int numTracks)
    {
        tracks = phazite::ensureTracks (*song, numTracks);
        song->getHistory().clear();
        setSong (context, song.get());
        phazite::test::dispatchPendingMessages();
        channels = dynamic_cast<juce::Viewport*> (phazite::test::findComponentWithTitle (mixer, "Channels"));
        REQUIRE (channels != nullptr);
    }

    ~BigMixer() { setSong (context, nullptr); }

    phazite::ui::ChannelStrip* stripOf (phazite::TrackID track)
    {
        for (auto* strip : phazite::test::findAll<phazite::ui::ChannelStrip> (mixer))
            if (strip->getTrack() == track)
                return strip;

        return nullptr;
    }

    phazite::Song::Ptr song = phazite::createSong();
    std::vector<phazite::TrackID> tracks;
    phazite::ProjectContext context { phazite::test::getEngineContext() }; // the open project, as the app has it
    phazite::CommandRegistry registry;
    phazite::ui::CommandBridge commands { registry };
    phazite::ui::MixerView mixer { commands, context };
    phazite::test::TestWindow window { mixer, 900, 600 };
    juce::Viewport* channels = nullptr;
};
} // namespace

TEST_CASE ("The mixer makes strips as their channels scroll into view, and keeps the one whose fader is dragged while it scrolls away")
{
    BigMixer screen (40);

    // The channels in view and one more, not the last; a screen reader hears how many there are.
    CHECK (phazite::test::findAll<phazite::ui::ChannelStrip> (screen.mixer).size() < 12);
    REQUIRE (screen.stripOf (screen.tracks.front()) != nullptr);
    CHECK (screen.stripOf (screen.tracks.back()) == nullptr);
    CHECK (screen.channels->getDescription().contains ("of 40"));

    // The first track's fader dragged up, and the mixer scrolled to its end meanwhile, as the wheel would scroll it.
    juce::Component::SafePointer<phazite::ui::ChannelStrip> first (screen.stripOf (screen.tracks.front()));
    auto* fader = phazite::test::findComponentWithTitle (*first, "Volume");
    REQUIRE (fader != nullptr);
    const auto before = phazite::getVolume (screen.context, screen.tracks.front()).getValue();
    phazite::test::Mouse mouse (*fader);
    const auto centre = fader->getLocalBounds().getCentre();
    mouse.press (centre);
    mouse.dragTo (centre.translated (0, -20));
    screen.channels->setViewPosition (screen.channels->getViewedComponent()->getWidth(), 0);
    phazite::test::dispatchPendingMessages();
    REQUIRE (screen.stripOf (screen.tracks.back()) != nullptr);
    CHECK (first != nullptr); // kept, with its fader, while it is dragged
    mouse.dragTo (centre.translated (0, -40));
    mouse.release();
    const auto after = phazite::getVolume (screen.context, screen.tracks.front()).getValue();
    CHECK (after > before);

    // One undo step, which puts it back.
    phazite::undo (*screen.song);
    CHECK (juce::exactlyEqual (phazite::getVolume (screen.context, screen.tracks.front()).getValue(), before));

    // Once it is let go, and the keys have gone elsewhere, its strip goes as the mixer scrolls; back in view, the channel has
    // a strip again, which shows it as it is now.
    REQUIRE (first != nullptr);
    screen.mixer.grabKeyboardFocus();
    screen.channels->setViewPosition (screen.channels->getViewPositionX() - 1, 0);
    CHECK (first == nullptr);
    screen.channels->setViewPosition (0, 0);
    phazite::test::dispatchPendingMessages();
    auto* again = screen.stripOf (screen.tracks.front());
    REQUIRE (again != nullptr);
    auto* name = phazite::test::findAll<juce::Label> (*again).getFirst();
    REQUIRE (name != nullptr);
    CHECK (name->getText() == phazite::getChannel (screen.context, screen.tracks.front())->name);
}

TEST_CASE ("A turn of the wheel scrolling the mixer sideways goes on past the knobs and faders that slide under the pointer, which turn "
           "in a turn begun on them")
{
    BigMixer screen (40);
    phazite::ui::WheelBurst::endAll();
    const auto pans = [&screen]
    {
        std::vector<float> values;

        for (const auto track : screen.tracks)
            values.push_back (phazite::getChannelPan (*screen.song, track));

        return values;
    };

    const auto isControl = [] (juce::Component* c)
    {
        return c != nullptr
               && (dynamic_cast<phazite::ui::ValueSlider*> (c) != nullptr
                   || c->findParentComponentOfClass<phazite::ui::ValueSlider>() != nullptr);
    };

    // The pointer on the pan knobs' row, where no control is: a turn begun there scrolls the strips.
    auto* firstKnob = phazite::test::findComponentWithTitle (*screen.stripOf (screen.tracks.front()), "Pan");
    REQUIRE (firstKnob != nullptr);
    const auto row = screen.mixer.getLocalPoint (firstKnob, firstKnob->getLocalBounds().getCentre()).y;
    std::optional<juce::Point<int>> start;

    for (int x = 0; x < screen.channels->getWidth() && ! start.has_value(); ++x)
        if (const juce::Point<int> at (x, row); ! isControl (screen.mixer.getComponentAt (at)))
            start = at;

    REQUIRE (start.has_value());
    const auto initial = pans();
    phazite::test::Mouse mouse (screen.mixer);

    // A notch, and what the app does before the next: JUCE's moves as the strips slide under the pointer, and the strips made
    // as they come into view.
    const auto turn = [&mouse] (juce::Point<int> at, float delta)
    {
        mouse.wheel (at, delta);
        phazite::test::dispatchPendingMessages();
    };

    // A turn of 30 notches from there, passing over knobs and faders: none turns, and the strips go on scrolling.
    const auto scrollPast = [&]
    {
        auto overControls = 0;

        for (int notch = 0; notch < 30; ++notch)
        {
            overControls += isControl (screen.mixer.getComponentAt (*start)) ? 1 : 0;
            const auto before = screen.channels->getViewPositionX();
            turn (*start, -(float) phazite::ui::wheelNotch);
            CHECK (screen.channels->getViewPositionX() > before);
        }

        CHECK (overControls > 0);
        CHECK (pans() == initial);
        CHECK_FALSE (screen.song->getHistory().canUndo());
    };

    scrollPast();

    // The same with every notch at the same time, as a fast wheel's on Windows, whose notches share the time of the message
    // they came in (a step of 10 to 16 ms): a notch is told from the one before by the desktop's count, not by its time.
    phazite::ui::WheelBurst::endAll();
    screen.channels->setViewPosition (0, 0);
    phazite::test::dispatchPendingMessages();
    REQUIRE_FALSE (isControl (screen.mixer.getComponentAt (*start)));
    mouse.moveTo (*start); // a moment later than the last notch: the time every notch of this turn has
    mouse.setEventInterval (0);
    scrollPast();
    mouse.setEventInterval (20);

    // Rested, and the pointer moved onto a pan knob in view: a turn there turns it, one step to undo, and the strips stay.
    phazite::ui::WheelBurst::endAll();
    const auto shownArea = screen.mixer.getLocalArea (screen.channels, screen.channels->getLocalBounds());
    juce::Component* knob = nullptr;
    phazite::TrackID knobsTrack;

    for (auto* strip : phazite::test::findAll<phazite::ui::ChannelStrip> (screen.mixer))
        if (auto* pan = phazite::test::findComponentWithTitle (*strip, "Pan");
            knob == nullptr && pan != nullptr && shownArea.contains (screen.mixer.getLocalArea (pan, pan->getLocalBounds())))
        {
            knob = pan;
            knobsTrack = strip->getTrack();
        }

    REQUIRE (knob != nullptr);
    const auto onKnob = screen.mixer.getLocalPoint (knob, knob->getLocalBounds().getCentre());
    mouse.setEventInterval (phazite::ui::WheelLatch::nudgeMilliseconds + 20);
    mouse.moveTo (onKnob);
    mouse.setEventInterval (20);
    const auto still = screen.channels->getViewPositionX();
    turn (onKnob, (float) phazite::ui::wheelNotch);
    turn (onKnob, (float) phazite::ui::wheelNotch);
    phazite::ui::WheelBurst::endAll();
    CHECK (phazite::getChannelPan (*screen.song, knobsTrack) > 0.0f);
    CHECK (screen.channels->getViewPositionX() == still);
    phazite::undo (*screen.song);
    CHECK (pans() == initial);
    CHECK_FALSE (screen.song->getHistory().canUndo());
}

namespace
{
// A track sending to a reverb's, after its fader, in its strip, as the mixer shows it, its history empty.
struct StripScreen
{
    StripScreen()
    {
        song.addEffectTrack (track, "phaziteReverb", -6.0f);
        strip.setTrack (track);
        showAll();
        getSong().getHistory().clear();
    }

    phazite::Song& getSong() const { return *phazite::findSong (song.context); }

    // The strip brought up to date with what the song told it.
    void showAll()
    {
        phazite::test::dispatchPendingMessages();
        REQUIRE (phazite::test::runTimersUntil ([this] { return ! strip.isRefreshDue(); }));
    }

    juce::TextButton* findButton (const juce::String& text)
    {
        for (auto* button : phazite::test::findAll<juce::TextButton> (strip))
            if (button->isShowing() && button->getButtonText() == text)
                return button;

        return nullptr;
    }

    phazite::test::TestSong song;
    const phazite::TrackID track = song.addTrack ("Voice");
    phazite::CommandRegistry registry;
    phazite::ui::CommandBridge commands { registry };
    phazite::ui::ChannelStrip strip { commands, song.context };
    phazite::test::TestWindow window { strip, phazite::ui::ChannelStrip::width, 800 };
};
} // namespace

TEST_CASE ("A strip's pan dragged is one undo step, Escape in the middle of the drag puts it back, and a double-click centres it")
{
    StripScreen screen;
    auto& history = screen.getSong().getHistory();
    auto* knob = phazite::test::findComponentWithTitle (screen.strip, "Pan");
    REQUIRE (knob != nullptr);
    const auto panOf = [&screen] { return phazite::getPan (screen.song.context, screen.track).getValue(); };
    const auto centred = panOf();
    phazite::test::Mouse mouse (*knob);
    const auto middle = knob->getLocalBounds().getCentre();

    // Dragged to the right and let go: the pan moves with it, as one step, which Undo puts back.
    mouse.press (middle);
    mouse.dragTo (middle.translated (6, 0));
    mouse.dragTo (middle.translated (20, 0));
    mouse.release();
    mouse.pause();
    const auto dragged = panOf();
    CHECK (dragged > centred);
    REQUIRE (history.canUndo());
    phazite::undo (screen.getSong());
    CHECK (panOf() == doctest::Approx (centred));
    CHECK_FALSE (history.canUndo());
    history.clear();

    // Escape in the middle of the drag: what it moved goes back, leaving nothing to undo or redo; the mouse moves nothing more
    // until it goes up.
    mouse.press (middle);
    mouse.dragTo (middle.translated (6, 0));
    mouse.dragTo (middle.translated (20, 0));
    CHECK (panOf() > centred);
    screen.window.pressKey (juce::KeyPress (juce::KeyPress::escapeKey));
    mouse.dragTo (middle.translated (30, 0));
    mouse.release();
    mouse.pause();
    CHECK (panOf() == doctest::Approx (centred));
    CHECK_FALSE (history.canUndo());
    CHECK_FALSE (history.canRedo());

    // Dragged, then double-clicked: centred again, a step of its own, which Undo takes back to where the drag left it.
    mouse.press (middle);
    mouse.dragTo (middle.translated (6, 0));
    mouse.dragTo (middle.translated (20, 0));
    mouse.release();
    mouse.pause();
    REQUIRE (panOf() > centred);
    const auto left = panOf();
    mouse.doubleClick (middle);
    CHECK (panOf() == doctest::Approx (centred));
    phazite::undo (screen.getSong());
    CHECK (panOf() == doctest::Approx (left));
}

TEST_CASE ("A send's row is dragged for how much goes there, and its menu takes it before the fader and removes it, each one undo step")
{
    StripScreen screen;
    const auto sends = [&screen] { return phazite::getSends (screen.song.context, screen.track); };
    REQUIRE (sends().size() == 1);
    REQUIRE_FALSE (sends()[0].preFader);
    screen.showAll();

    const auto findRow = [&screen] { return phazite::test::findAll<phazite::ui::strip::SendRow> (screen.strip).getFirst(); };
    auto* row = findRow();
    REQUIRE (row != nullptr);
    auto& history = screen.getSong().getHistory();
    history.clear();
    const auto levelOf = [&screen, &sends] { return phazite::getSendLevel (screen.song.context, sends()[0].id).getValue(); };
    const auto before = levelOf();

    // Dragged sideways: more goes there, as one step.
    phazite::test::Mouse mouse (*row);
    const auto middle = row->getLocalBounds().getCentre();
    mouse.press (middle);
    mouse.dragTo (middle.translated (10, 0));
    mouse.dragTo (middle.translated (30, 0));
    mouse.release();
    mouse.pause();
    CHECK (levelOf() > before);
    phazite::undo (screen.getSong());
    CHECK (levelOf() == doctest::Approx (before));
    CHECK_FALSE (history.canUndo());

    // What its menu's items do, by their words.
    const auto choose = [&findRow] (const juce::String& text)
    {
        auto* now = findRow();
        REQUIRE (now != nullptr);
        auto menu = now->makeMenu();

        for (juce::PopupMenu::MenuItemIterator it (menu); it.next();)
        {
            if (it.getItem().text == text)
            {
                REQUIRE (it.getItem().action != nullptr);
                const auto action = it.getItem().action;
                action();
                return;
            }
        }

        FAIL ("no such item");
    };

    // Taken before the fader: its row says so. And after it again.
    choose ("Before the Fader");
    CHECK (sends()[0].preFader);
    screen.showAll();
    CHECK (findRow()->getCaption().contains ("pre"));
    phazite::undo (screen.getSong());
    CHECK_FALSE (sends()[0].preFader);
    screen.showAll();
    CHECK_FALSE (findRow()->getCaption().contains ("pre"));

    // Removed: the row goes, and an Undo brings both back.
    choose ("Remove Send");
    CHECK (sends().empty());
    screen.showAll();
    CHECK (findRow() == nullptr);
    phazite::undo (screen.getSong());
    screen.showAll();
    CHECK (sends().size() == 1);
    CHECK (findRow() != nullptr);
}

TEST_CASE ("A strip's arm switch, clicked, arms the track that has an input and disarms it, which is neither an undo step nor an "
           "unsaved change")
{
    StripScreen screen;
    auto& context = screen.song.context;
    REQUIRE (phazite::canRecordAudio (context, screen.track));
    phazite::setTrackInput (context, screen.track, "1");
    REQUIRE (phazite::getTrackInput (context, screen.track) == juce::String ("1"));
    screen.song.saveWithPluginStates();
    screen.getSong().getHistory().clear();
    auto& project = screen.song.getProject();
    REQUIRE_FALSE (project.hasUnsavedChanges());
    screen.strip.setSelected (true); // in use, so that it offers the switch while the track isn't armed
    screen.showAll();

    auto* arm = phazite::test::findAll<phazite::ui::ArmButton> (screen.strip).getFirst();
    REQUIRE (arm != nullptr);
    REQUIRE (arm->isShowing());
    CHECK_FALSE (phazite::isArmed (context, screen.track));

    phazite::test::Mouse mouse (*arm);
    mouse.click (arm->getLocalBounds().getCentre());
    CHECK (phazite::isArmed (context, screen.track));
    CHECK (arm->getToggleState());
    CHECK_FALSE (screen.getSong().getHistory().canUndo());
    phazite::test::dispatchPendingMessages();
    CHECK_FALSE (project.hasUnsavedChanges());

    mouse.click (arm->getLocalBounds().getCentre());
    CHECK_FALSE (phazite::isArmed (context, screen.track));
    CHECK_FALSE (arm->getToggleState());
    CHECK_FALSE (screen.getSong().getHistory().canUndo());
    phazite::test::dispatchPendingMessages();
    CHECK_FALSE (project.hasUnsavedChanges());
}

TEST_CASE ("A track given notes while it is armed keeps its arm switch and says its input until it is disarmed, by a click or Arm Track")
{
    // Audio and notes don't share a track (canTrackHold()), so a track given a MIDI clip can't record audio any more; the
    // recorder still had it armed, and recorded onto it at the next Record, while its switch and its strip's input line were
    // gone and Arm Track left it out.
    StripScreen screen;
    auto& context = screen.song.context;
    auto& song = screen.getSong();
    phazite::setTrackInput (context, screen.track, "1");
    phazite::setArmed (context, screen.track, true);
    REQUIRE (phazite::isArmed (context, screen.track));
    screen.showAll();
    auto* arm = phazite::test::findAll<phazite::ui::ArmButton> (screen.strip).getFirst();
    REQUIRE (arm != nullptr);
    REQUIRE (arm->isShowing());
    CHECK (inputOf (screen.strip).getTooltip().contains ("Click to choose another input"));

    const auto givenNotes = [&]
    {
        const phazite::UndoStep step (song, "Add Clip");
        REQUIRE (phazite::test::addMidiClip (song, screen.track, { phazite::test::at (0.0), phazite::test::at (4.0) }).isValid());
    };

    givenNotes();
    screen.strip.setTrack (screen.track); // shown again whole, as a strip made now would show it
    screen.showAll();
    REQUIRE_FALSE (phazite::canRecordAudio (context, screen.track));
    CHECK (phazite::isArmed (context, screen.track));
    CHECK (arm->isShowing());
    CHECK (arm->getToggleState());
    CHECK (inputOf (screen.strip).getButtonText() == juce::String ("In 1"));
    CHECK (inputOf (screen.strip).getTooltip().contains ("Records from In 1"));
    CHECK_FALSE (inputOf (screen.strip).getTooltip().contains ("another input")); // which its menu greys, now that it has notes

    // A click disarms it, and the switch goes: a track with notes records none.
    phazite::test::Mouse (*arm).click (arm->getLocalBounds().getCentre());
    CHECK_FALSE (phazite::isArmed (context, screen.track));
    screen.showAll();
    CHECK_FALSE (arm->isShowing());
    CHECK (inputOf (screen.strip).getButtonText() == juce::String ("+ Instrument")); // what its notes need, not the input it had

    // Arm Track disarms one armed before it was given notes too, and arms none that can't record.
    phazite::undo (song);
    phazite::setArmed (context, screen.track, true);
    REQUIRE (phazite::isArmed (context, screen.track));
    givenNotes();
    getSelection (context).selectOnly (screen.track);
    screen.song.run ("track.arm");
    CHECK_FALSE (phazite::isArmed (context, screen.track));
    const auto* arming = screen.song.commands.find ("track.arm");
    REQUIRE (arming != nullptr);
    CHECK_FALSE (phazite::CommandRegistry::isEnabled (*arming)); // nothing to arm there now
}

TEST_CASE ("The Tab key goes on from the last strip in view to the next channel's, which scrolls into view")
{
    BigMixer screen (40);
    const auto view = screen.channels->getViewArea();
    const auto lastWhole = view.getRight() / phazite::ui::ChannelStrip::width - 1;
    auto* last = screen.stripOf (screen.tracks[(size_t) lastWhole]);
    REQUIRE (last != nullptr);
    REQUIRE (view.contains (last->getBounds()));
    auto* fader = phazite::test::findComponentWithTitle (*last, "Volume");
    REQUIRE (fader != nullptr);
    fader->grabKeyboardFocus();

    const auto next = screen.tracks[(size_t) lastWhole + 1];
    const auto nextHasFocus = [&] { return screen.stripOf (next) != nullptr && screen.stripOf (next)->hasKeyboardFocus (true); };

    for (int i = 0; i < 60 && ! nextHasFocus(); ++i)
        screen.window.pressKey (juce::KeyPress (juce::KeyPress::tabKey));

    REQUIRE (nextHasFocus());
    phazite::test::dispatchPendingMessages(); // it scrolls into view as the focus has moved
    CHECK (screen.channels->getViewArea().contains (screen.stripOf (next)->getBounds()));
    CHECK (screen.stripOf (screen.tracks[(size_t) lastWhole + 2]) != nullptr); // the one after it, for the Tab key to go on to
}

TEST_CASE ("A send that would make a loop isn't made, whatever offers it")
{
    // R1 sends to R3 and R2 to R1: R2's sound reaches R3, so a send from R3 to R2 would bring it back.
    auto song = phazite::createSong();
    const auto r1 = phazite::test::addTrackNamed (*song, "R1");
    const auto r2 = phazite::test::addTrackNamed (*song, "R2");
    const auto r3 = phazite::test::addTrackNamed (*song, "R3");
    REQUIRE (phazite::addSend (*song, r1, r3, false).isValid());
    REQUIRE (phazite::addSend (*song, r2, r1, false).isValid());
    CHECK_FALSE (phazite::addSend (*song, r3, r2, false).isValid());
    CHECK_FALSE (phazite::addSend (*song, r3, r1, false).isValid());
    CHECK (phazite::getSends (*song, r3).empty());

    // Without the loop, it is made.
    const auto track = phazite::ensureTracks (*song, 1)[0];
    CHECK (phazite::addSend (*song, track, r2, false).isValid());
}

TEST_CASE ("A mixer strip's marks while off, the arm's sign, a muted switch's symbol and a device's power switch, read at least 3:1 "
           "at rest, selected and shown below, dark and light")
{
    // Drawn in the text colour, muted (TrackTint::markInk), as a track header's are in its ink: the strip's accent wash pulled
    // a tick box's edge under 3:1 on a selected strip.
    phazite::ui::LookAndFeel lookAndFeel;
    MixerScreen screen;
    auto& song = *screen.song;
    const auto tracks = phazite::ensureTracks (song, 2);

    // Both tracks muted and playing a synth, so that their record signs show, one of them off (MIDI keyboards arm one track
    // that plays an instrument), with an equalizer switched off.
    for (const auto& type : phazite::getDeviceTypes (screen.context))
        if (type.identity.identifier == phazite::devices::Synth::typeID)
            for (const auto track : tracks)
                phazite::chooseInstrument (screen.context, track, type);

    for (const auto track : tracks)
    {
        phazite::toggleMute (screen.context, track);
        const auto eq = phazite::test::addOwnDevice (song, track, phazite::devices::Equalizer::typeID);
        REQUIRE (eq.isValid());
        phazite::setDeviceOn (screen.context, eq, false);
    }

    screen.open();
    screen.window->setLookAndFeel (&lookAndFeel);
    const juce::ScopeGuard noLook { [&screen] { screen.window->setLookAndFeel (nullptr); } };
    screen.showAll();

    for (const auto theme :
         { phazite::ui::ThemeName::dark, phazite::ui::ThemeName::light, phazite::ui::ThemeName::porcelainDark,
           phazite::ui::ThemeName::porcelainLight, phazite::ui::ThemeName::slateDark, phazite::ui::ThemeName::slateLight })
    {
        CAPTURE (static_cast<int> (theme));
        lookAndFeel.setTheme (theme);
        screen.window->sendLookAndFeelChange();
        auto offArms = 0, offSwitches = 0;

        for (const auto& [isSelected, isShownBelow] : { std::pair (false, false), std::pair (true, false), std::pair (false, true) })
        {
            CAPTURE (isSelected);
            CAPTURE (isShownBelow);

            for (const auto track : tracks)
            {
                auto& strip = screen.stripOf (track);
                strip.setSelected (isSelected);
                strip.setShownBelow (isShownBelow);

                const auto lights = phazite::test::findAll<phazite::ui::TrackSwitch> (strip);
                REQUIRE (lights.size() == 1);
                CHECK (phazite::test::getMarkContrast (strip, *lights.getFirst()) >= 3.0);

                for (auto* arm : phazite::test::findAll<phazite::ui::ArmButton> (strip))
                {
                    if (arm->isVisible() && ! arm->getToggleState())
                    {
                        CHECK (phazite::test::getMarkContrast (strip, *arm) >= 3.0);
                        ++offArms;
                    }
                }

                for (auto* power : phazite::test::findAll<phazite::ui::PowerSwitch> (strip))
                {
                    if (power->isVisible() && ! power->getToggleState())
                    {
                        CHECK (phazite::test::getMarkContrast (strip, *power) >= 3.0);
                        ++offSwitches;
                    }
                }
            }
        }

        CHECK (offArms >= 1); // an arm that is off shows on a selected strip alone
        CHECK (offSwitches >= 6);
    }
}

TEST_CASE ("A mixer strip's lit switches, playing or soloed and a device's on, and its lit arm read at least 3:1 at rest, "
           "selected and shown below, in every look, dark and light")
{
    // As a track header's (tests/PlaylistTests.cpp): a switch's key filled in its colour (ui::getSwitchLitFill()), the arm's
    // light a disc, in the light mode edged a pixel inside it in its own deeper hue (SwitchTint::litEdge). Measured on their
    // own pixels (readLitLight()).
    phazite::ui::LookAndFeel lookAndFeel;
    MixerScreen screen;
    auto& song = *screen.song;
    const auto tracks = phazite::ensureTracks (song, 2);

    for (const auto& type : phazite::getDeviceTypes (screen.context))
        if (type.identity.identifier == phazite::devices::Synth::typeID)
            for (const auto track : tracks)
                phazite::chooseInstrument (screen.context, track, type);

    for (const auto track : tracks)
        REQUIRE (phazite::test::addOwnDevice (song, track, phazite::devices::Equalizer::typeID).isValid());

    phazite::setMidiArmed (screen.context, tracks[0], true);
    screen.open();
    screen.window->setLookAndFeel (&lookAndFeel);
    const juce::ScopeGuard noLook { [&screen] { screen.window->setLookAndFeel (nullptr); } };
    screen.showAll();

    const auto checkLit = [] (juce::Component& strip, juce::Component& light)
    {
        const auto reading = phazite::test::readLitLight (strip, light);
        CAPTURE (light.getTitle());
        CAPTURE (reading.readable);
        CAPTURE (reading.needed);
        CHECK (reading.readable >= reading.needed);
    };

    for (const auto soloed : { false, true })
    {
        if (soloed)
            for (const auto track : tracks)
                phazite::toggleSolo (screen.context, track);

        phazite::test::dispatchPendingMessages();

        for (const auto theme : { phazite::ui::ThemeName::dark, phazite::ui::ThemeName::light, phazite::ui::ThemeName::porcelainDark,
                                  phazite::ui::ThemeName::porcelainLight, phazite::ui::ThemeName::slateDark,
                                  phazite::ui::ThemeName::slateLight, phazite::ui::ThemeName::highContrast })
        {
            CAPTURE (soloed);
            CAPTURE (static_cast<int> (theme));
            lookAndFeel.setTheme (theme);
            screen.window->sendLookAndFeelChange();
            auto armed = 0, powered = 0;

            for (const auto& [isSelected, isShownBelow] : { std::pair (false, false), std::pair (true, false), std::pair (false, true) })
            {
                CAPTURE (isSelected);
                CAPTURE (isShownBelow);

                for (const auto track : tracks)
                {
                    auto& strip = screen.stripOf (track);
                    strip.setSelected (isSelected);
                    strip.setShownBelow (isShownBelow);

                    const auto lights = phazite::test::findAll<phazite::ui::TrackSwitch> (strip);
                    REQUIRE (lights.size() == 1);
                    checkLit (strip, *lights.getFirst());

                    for (auto* arm : phazite::test::findAll<phazite::ui::ArmButton> (strip))
                    {
                        if (arm->isVisible() && arm->getToggleState())
                        {
                            checkLit (strip, *arm);
                            ++armed;
                        }
                    }

                    for (auto* power : phazite::test::findAll<phazite::ui::PowerSwitch> (strip))
                    {
                        if (power->isShowing() && power->getToggleState())
                        {
                            checkLit (strip, *power);
                            ++powered;
                        }
                    }
                }
            }

            CHECK (armed >= 3);
            CHECK (powered >= 6);
        }
    }
}

TEST_CASE ("A mixer strip shows its track's colour as a mark across its top, as wide as what it holds and centred on it, and its "
           "corners nest in the mixer's card")
{
    // The same mark a header has down its left in the playlist (ui/theme/Materials.h: drawTrackMark()), where a bar of the
    // colour ran along the strip's whole top. The owner, 2026-12-17: the short mark over the name, which the switches pushed
    // left, was "small and off centre: it should fill the full width, minus some padding"; and a strip's corners nest in the
    // mixer's card's, as Apple nests corners (getNestedCorner()).
    phazite::ui::LookAndFeel lookAndFeel;
    MixerScreen screen;
    const auto tracks = phazite::ensureTracks (*screen.song, 1);
    phazite::setTrackColours (screen.context, tracks, phazite::TrackColourKey::vermilion);
    screen.open();
    screen.window->setLookAndFeel (&lookAndFeel);
    const juce::ScopeGuard noLook { [&screen] { screen.window->setLookAndFeel (nullptr); } };
    screen.showAll();
    phazite::test::dispatchPendingMessages();

    for (const auto theme : { phazite::ui::ThemeName::dark, phazite::ui::ThemeName::porcelainLight, phazite::ui::ThemeName::slateDark })
    {
        CAPTURE (static_cast<int> (theme));
        lookAndFeel.setTheme (theme);
        screen.window->sendLookAndFeelChange();
        auto& strip = screen.stripOf (tracks[0]);
        const auto hue = phazite::ui::getTrackHue (phazite::TrackColourKey::vermilion, theme);
        const auto image = strip.createComponentSnapshot (strip.getLocalBounds(), true, 1.0f);
        juce::Label* name = nullptr;

        for (auto* label : phazite::test::findAll<juce::Label> (strip))
            if (label->getText() == phazite::getTrackRow (screen.context, tracks[0])->name)
                name = label;

        REQUIRE (name != nullptr);

        // The mark across the strip's top, in from either side as far as what the strip holds (its name's left, the switches'
        // right), so centred on the strip, not on the name the switches push left; under it, the strip's top no longer in the
        // colour.
        const auto markY = phazite::ui::TrackStrip::inset + phazite::ui::TrackStrip::width / 2;
        const auto inset = phazite::ui::Space::xs + phazite::ui::strip::plateInset;
        CHECK (name->getX() == inset + phazite::ui::Space::xs);
        CHECK (image.getPixelAt (strip.getWidth() / 2, markY) == hue);
        CHECK (image.getPixelAt (inset + 3, markY) == hue);
        CHECK (image.getPixelAt (strip.getWidth() - inset - 4, markY) == hue);
        CHECK (image.getPixelAt (inset - 2, markY) != hue);
        CHECK (image.getPixelAt (strip.getWidth() - inset + 1, markY) != hue);
        CHECK (image.getPixelAt (strip.getWidth() / 2, 1) != hue);
        CHECK (name->getBounds().getCentreX() < strip.getWidth() / 2); // the name, which the switches push left

        // Its corners, the card's less the plate's gap from the card's edge: a point in the top left corner, inside a control's
        // corner and outside Porcelain's, is the plate in Classic and Slate and the mixer's ground in Porcelain.
        const auto look = phazite::ui::getLook (theme);
        const auto corner = phazite::ui::getNestedCorner (look, (float) phazite::ui::strip::plateInset);
        CHECK (corner
               == doctest::Approx (look == phazite::ui::Look::porcelain ? phazite::ui::Porcelain::plateRadius - 2.0f
                                   : look == phazite::ui::Look::slate   ? phazite::ui::getShapeCorner (look, phazite::ui::cornerRadius)
                                                                        : phazite::ui::cornerRadius));
        const auto inCorner = image.getPixelAt (phazite::ui::strip::plateInset + 1, 1);
        CHECK ((inCorner.getAlpha() == 0) == (look == phazite::ui::Look::porcelain));

        // The master's the same.
        auto* master = phazite::test::findAll<phazite::ui::MasterStrip> (*screen.mixer).getFirst();
        REQUIRE (master != nullptr);
        const auto masterImage = master->createComponentSnapshot (master->getLocalBounds(), true, 1.0f);
        CHECK ((masterImage.getPixelAt (phazite::ui::strip::plateInset + 1, 1).getAlpha() == 0) == (look == phazite::ui::Look::porcelain));
    }
}

TEST_CASE ("What a strip says comes in opens the menu of what can, and a right-click on it the instrument's own")
{
    MixerScreen screen;
    const auto tracks = phazite::ensureTracks (*screen.song, 2);
    phazite::setTrackName (*screen.song, tracks[1], "Pad");
    phazite::test::setOwnInstrument (*screen.song, tracks[0], phazite::devices::Synth::typeID);
    screen.open();
    auto& input = inputOf (screen.stripOf (tracks[0]));
    CHECK (input.getButtonText() == "Synth");
    const auto menu = phazite::ui::makeInputMenu (screen.context, screen.commands, tracks[0], input);
    CHECK (phazite::test::findMenuItem (menu, { "Instrument", "Sampler" }) != nullptr);
    CHECK (phazite::test::findMenuItem (menu, { "Another Track", "Pad" }) != nullptr);
    CHECK (phazite::test::findMenuItem (menu, { "Remove Synth" }) != nullptr);

    // Shown in the Devices view, which follows what is selected.
    REQUIRE (phazite::test::runMenuItem (menu, { "Show Synth in Devices" }));
    const auto selected = screen.context.getSongSelection().getDevices();
    REQUIRE (selected.size() == 1);
    CHECK (selected[0] == phazite::getInstrument (screen.context, tracks[0])->id);

    // A right-click: its own menu, as on an effect's name, for it alone, whatever device was selected (Save Preset... and Group
    // into Container act on the selected ones).
    const auto elsewhere = phazite::test::addOwnDevice (*screen.song, tracks[1], phazite::devices::Reverb::typeID);
    screen.context.getSongSelection().selectOnly (elsewhere);
    phazite::ui::setPopupsInside (*screen.window);
    phazite::test::Mouse mouse (input);
    const auto at = input.getLocalBounds().getCentre();
    mouse.click (at, juce::ModifierKeys::rightButtonModifier);
    phazite::test::dispatchPendingMessages();
    CHECK (phazite::test::isMenuShownAt (input.localPointToGlobal (at)));
    CHECK (screen.context.getSongSelection().getDevices() == selected);
    juce::PopupMenu::dismissAllActiveMenus();
    phazite::test::dispatchPendingMessages();

    // Presets, what can take its place, and Remove.
    const auto own = phazite::ui::makeDeviceMenu (screen.context, screen.commands, *phazite::getInstrument (screen.context, tracks[0]),
                                                  phazite::ui::DevicePlace::instrument, tracks[0], 0, 1, false, input, {});
    CHECK (phazite::test::findMenuItem (own, { "Remove" }) != nullptr);
    REQUIRE (phazite::test::runMenuItem (own, { "Replace", "Sampler" }));
    CHECK (phazite::test::dispatchMessagesUntil ([&input] { return input.getButtonText() == "Sampler"; }));

    // Another track taken in from here is a send of that one's, made in one step.
    const auto again = phazite::ui::makeInputMenu (screen.context, screen.commands, tracks[0], input);
    REQUIRE (phazite::test::runMenuItem (again, { "Another Track", "Pad" }));
    CHECK (phazite::getSends (screen.context, tracks[1]).size() == 1);
    CHECK (phazite::test::dispatchMessagesUntil ([&input] { return input.getButtonText() == "Sampler + 1 in"; }));
}

TEST_CASE ("What a strip says comes in says what a click there does too, and of a bus what a right-click does, which opens that menu")
{
    MixerScreen screen;
    auto& song = *screen.song;
    const auto tracks = phazite::ensureTracks (song, 3);
    phazite::setTrackName (song, tracks[2], "Pad");
    const auto bus = phazite::groupIntoFolder (song, { tracks[0] }, nullptr);
    const auto sound = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("Drums.wav");
    REQUIRE (phazite::test::addAudioClip (song, tracks[1], "Drums", sound, 0.0, 1.0).isValid());
    phazite::addSendTo (screen.context, tracks[2], bus);
    screen.open();
    CHECK (inputOf (screen.stripOf (tracks[1])).getTooltip().contains ("Click to choose what else comes in"));

    // A bus: its own tracks fold at a click, so what else comes in is a right-click away.
    auto& ofBus = inputOf (screen.stripOf (bus));
    CHECK (ofBus.getButtonText() == juce::String ("1 track + 1 in"));
    CHECK (ofBus.getTooltip().contains ("Pad"));
    CHECK (ofBus.getTooltip().contains ("Right-click to choose what else comes in"));
    phazite::ui::setPopupsInside (*screen.window);
    phazite::test::Mouse mouse (ofBus);
    const auto at = ofBus.getLocalBounds().getCentre();
    mouse.click (at, juce::ModifierKeys::rightButtonModifier);
    phazite::test::dispatchPendingMessages();
    CHECK (phazite::test::isMenuShown());
    juce::PopupMenu::dismissAllActiveMenus();
    CHECK_FALSE (phazite::getTrackRow (screen.context, bus)->collapsed);
    phazite::test::dispatchPendingMessages();

    // Notes that nothing plays, with another track coming in: both said.
    const auto notes = phazite::ensureTracks (song, 4).back();
    REQUIRE (phazite::test::addMidiClip (song, notes, { phazite::test::at (0.0), phazite::test::at (4.0) }).isValid());
    phazite::addSendTo (screen.context, tracks[2], notes);
    screen.showAll();
    auto& needs = inputOf (screen.stripOf (notes));
    CHECK (needs.getButtonText() == juce::String ("+ Instrument"));
    CHECK (needs.getTooltip().contains ("Pad"));
    CHECK (needs.getTooltip().contains ("Right-click to choose what else comes in"));
}

TEST_CASE ("A track added at the end of a mixer scrolled there comes into view whole")
{
    MixerScreen screen;
    phazite::ensureTracks (*screen.song, 14);
    screen.open();
    auto* add = phazite::test::findComponentWithTitle (*screen.mixer, "New Track");
    REQUIRE (add != nullptr);
    auto* view = add->findParentComponentOfClass<juce::Viewport>();
    REQUIRE (view != nullptr);
    view->setViewPosition (view->getViewedComponent()->getWidth(), 0);
    phazite::test::dispatchPendingMessages();
    REQUIRE (view->getViewArea().getRight() == view->getViewedComponent()->getWidth());
    phazite::test::Mouse (*add).click (add->getLocalBounds().getCentre());
    phazite::test::dispatchPendingMessages();
    const auto tracks = phazite::getAllPlaylistTracks (screen.context);
    REQUIRE (tracks.size() == 15);
    const auto strip = view->getLocalArea (&screen.stripOf (tracks.back()), screen.stripOf (tracks.back()).getLocalBounds());
    CHECK (strip.getX() >= 0);
    CHECK (strip.getRight() <= view->getWidth());
}

TEST_CASE ("A track selected elsewhere comes whole into view in the mixer, as its row does in the playlist, once the mixer shows")
{
    // Known fault until 2026-12-22: the mixer never followed the selection, so a track chosen in the playlist, or with the arrow
    // keys, could stand cut by the master or out of sight.
    MixerScreen screen;
    const auto tracks = phazite::ensureTracks (*screen.song, 14);
    screen.open();
    auto& selection = screen.context.getSongSelection();
    auto* view = phazite::test::findComponentWithTitle (*screen.mixer, "New Track")->findParentComponentOfClass<juce::Viewport>();
    REQUIRE (view != nullptr);
    const auto isWhole = [&] (size_t index)
    {
        auto& strip = screen.stripOf (tracks[index]);
        const auto place = view->getLocalArea (&strip, strip.getLocalBounds());
        return place.getX() >= 0 && place.getRight() <= view->getWidth();
    };

    selection.selectOnly (tracks[12]);
    phazite::test::dispatchPendingMessages();
    CHECK (isWhole (12));

    // One in view already moves nothing, nor do several with one of them in view.
    const auto there = view->getViewPositionX();
    REQUIRE (there > 0);
    REQUIRE (isWhole (11));
    selection.selectOnly (tracks[11]);
    phazite::test::dispatchPendingMessages();
    CHECK (view->getViewPositionX() == there);
    selection.selectOnly (tracks[0]);
    selection.add (tracks[12]);
    phazite::test::dispatchPendingMessages();
    CHECK (view->getViewPositionX() == there);

    // Back to the first; then a press on a strip cut at the view's end, which selects it where it stands under the pointer.
    selection.selectOnly (tracks[1]);
    phazite::test::dispatchPendingMessages();
    CHECK (view->getViewPositionX() == phazite::ui::ChannelStrip::width);
    view->setViewPosition (0, 0);
    phazite::test::dispatchPendingMessages();
    const auto cut = (size_t) (view->getWidth() / phazite::ui::ChannelStrip::width);
    REQUIRE_FALSE (isWhole (cut));
    phazite::test::Mouse (screen.stripOf (tracks[cut])).click ({ 3, screen.stripOf (tracks[cut]).getHeight() / 2 });
    phazite::test::dispatchPendingMessages();
    CHECK (selection.getTracks() == std::vector { tracks[cut] });
    CHECK (view->getViewPositionX() == 0);

    // Selected while another tab shows: the mixer brings it into view as its own is chosen.
    auto* holder = screen.mixer->getParentComponent();
    holder->removeChildComponent (screen.mixer.get());
    selection.selectOnly (tracks[13]);
    phazite::test::dispatchPendingMessages();
    CHECK (view->getViewPositionX() == 0);
    holder->addAndMakeVisible (*screen.mixer);
    phazite::test::dispatchPendingMessages();
    CHECK (isWhole (13));

    // Scrolled away by hand and the tabs changed to and fro, the selection as it was: where it was left.
    view->setViewPosition (0, 0);
    holder->removeChildComponent (screen.mixer.get());
    holder->addAndMakeVisible (*screen.mixer);
    phazite::test::dispatchPendingMessages();
    CHECK (view->getViewPositionX() == 0);

    // The panel it is in hidden and shown again, its tab the same: JUCE tells the mixer nothing of that. A clip selected with
    // the track meanwhile leaves the track waiting.
    const auto clip = phazite::test::addMidiClip (*screen.song, tracks[2], { phazite::test::at (0.0), phazite::test::at (4.0) });
    holder->setVisible (false);
    selection.selectOnly (tracks[12]);
    phazite::test::dispatchPendingMessages();
    selection.add (clip);
    phazite::test::dispatchPendingMessages();
    REQUIRE (selection.isSelected (tracks[12]));
    CHECK (view->getViewPositionX() == 0);
    holder->setVisible (true);
    phazite::test::dispatchPendingMessages();
    CHECK (isWhole (12));

    // And once it was shown nothing waits: scrolled by hand and then laid out again, it stays there.
    view->setViewPosition (0, 0);
    screen.mixer->setSize (screen.mixer->getWidth(), screen.mixer->getHeight() - 20);
    phazite::test::dispatchPendingMessages();
    CHECK (view->getViewPositionX() == 0);
}

TEST_CASE ("A click on the master's strip selects the master, which stands lighter as any selected strip")
{
    phazite::ui::LookAndFeel lookAndFeel;
    juce::LookAndFeel::setDefaultLookAndFeel (&lookAndFeel);
    const juce::ScopeGuard noLook { [] { juce::LookAndFeel::setDefaultLookAndFeel (nullptr); } };
    MixerScreen screen;
    const auto track = phazite::ensureTracks (*screen.song, 1)[0];
    screen.open();
    auto* master = phazite::test::findAll<phazite::ui::MasterStrip> (*screen.mixer).getFirst();
    REQUIRE (master != nullptr);
    auto& selection = screen.context.getSongSelection();
    selection.selectOnly (track);
    phazite::test::dispatchPendingMessages();
    const auto plateOf = [] (juce::Component& strip) { return phazite::ui::getPalette (strip).surfaceRaised; };
    const auto atRest = plateOf (*master);
    CHECK (plateOf (screen.stripOf (track)) != atRest);

    phazite::test::Mouse mouse (*master);
    mouse.click ({ master->getWidth() / 2, 20 }); // on its name
    phazite::test::dispatchPendingMessages();
    CHECK (selection.isSelected (phazite::getMasterTrack (screen.context)));
    CHECK (phazite::getShownChannel (screen.context) == std::optional (phazite::TrackID())); // its devices show below
    CHECK (plateOf (*master) != atRest);
    CHECK (plateOf (screen.stripOf (track)) == atRest);
    CHECK (master->isInUse());

    // Another strip selected: the master's at rest again.
    selection.selectOnly (track);
    phazite::test::dispatchPendingMessages();
    CHECK (plateOf (*master) == atRest);

    // Its devices shown below without its being selected: lighter, but no more in use than a track's strip is then.
    mouse.moveTo ({ -400, 200 });
    master->setShownBelow (true);
    CHECK (plateOf (*master) != atRest);
    CHECK (phazite::test::runTimersUntil ([master] { return ! master->isInUse(); }));
}

TEST_CASE ("A frozen track's strip has the snowflake its header has, which plays it live again")
{
    MixerScreen screen;
    phazite::test::TemporaryFolder temp;
    screen.song->setCacheFolder (temp.folder.getChildFile ("Cache"));
    const auto track = phazite::ensureTracks (*screen.song, 1)[0];
    screen.open();
    auto& strip = screen.stripOf (track);
    auto* snowflake = phazite::test::findAll<phazite::ui::FrozenButton> (strip).getFirst();
    REQUIRE (snowflake != nullptr);
    CHECK_FALSE (snowflake->isVisible());

    phazite::freezeFromFile (*screen.song, track, phazite::test::writeSound (temp.folder.getChildFile ("Frozen.wav"), 1.0));
    phazite::test::dispatchPendingMessages();
    REQUIRE (phazite::isTrackFrozen (*screen.song, track));
    CHECK (strip.isRefreshDue());
    REQUIRE (phazite::test::runTimersUntil ([snowflake] { return snowflake->isVisible(); }));
    CHECK (snowflake->getTooltip().contains ("is frozen"));
    phazite::test::checkChildrenApart (strip);
    phazite::test::Mouse mouse (*snowflake);
    mouse.click (snowflake->getLocalBounds().getCentre());
    CHECK_FALSE (phazite::isTrackFrozen (*screen.song, track));
    phazite::test::dispatchPendingMessages();
    CHECK (phazite::test::runTimersUntil ([snowflake] { return ! snowflake->isVisible(); }));
}

TEST_CASE ("Mix as a Bus makes the selected folders buses, or plain ones again, but for one with effects, which stays a bus")
{
    MixerScreen screen;
    const auto tracks = phazite::ensureTracks (*screen.song, 2);
    phazite::addMixerCommands (screen.registry, getSelection (screen.context));
    auto& selection = screen.context.getSongSelection();
    const auto* command = screen.registry.find ("track.mixAsBus");
    REQUIRE (command != nullptr);
    selection.selectOnly (tracks[0]);
    CHECK_FALSE (phazite::CommandRegistry::isEnabled (*command)); // no folder

    const auto first = phazite::groupIntoFolder (*screen.song, { tracks[0] }, nullptr);
    const auto second = phazite::groupIntoFolder (*screen.song, { tracks[1] }, nullptr);
    selection.selectOnly (first);
    selection.add (second);
    const auto isBus = [&screen] (phazite::TrackID folder)
    { return phazite::getChannel (screen.context, folder)->kind == phazite::ChannelKind::bus; };
    CHECK (phazite::CommandRegistry::isEnabled (*command));
    CHECK (command->isTicked());
    phazite::test::UndoCheck undo (*screen.song);
    undo.check ("both plain", [&] { REQUIRE (screen.registry.invoke ("track.mixAsBus")); });
    CHECK_FALSE (isBus (first));
    CHECK_FALSE (isBus (second));
    CHECK_FALSE (command->isTicked());
    CHECK (undo.getNumSteps() == 1);
    undo.check ("both buses again", [&] { REQUIRE (screen.registry.invoke ("track.mixAsBus")); });
    CHECK (isBus (first));
    CHECK (isBus (second));
    undo.walkBackAndForth();

    // With an effect on one, the other alone changes; with that one alone selected, nothing can.
    phazite::test::addOwnDevice (*screen.song, first, phazite::devices::Reverb::typeID);
    CHECK (phazite::CommandRegistry::isEnabled (*command));
    REQUIRE (screen.registry.invoke ("track.mixAsBus"));
    CHECK (isBus (first));
    CHECK_FALSE (isBus (second));
    selection.selectOnly (first);
    CHECK_FALSE (phazite::CommandRegistry::isEnabled (*command));
}
