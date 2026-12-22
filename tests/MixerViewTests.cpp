// SPDX-License-Identifier: AGPL-3.0-or-later
// The mixer, as it lays out in the window (the inspector: InspectorTests.cpp).
#include "EnginePlayback.h"
#include "TestClips.h"
#include "TestDeviceValues.h"
#include "TestSong.h"
#include "UiTestHelpers.h"
#include "devices/dynamics/Compressor.h"
#include "devices/eq/Equalizer.h"
#include "devices/reverb/Reverb.h"
#include "devices/synth/Synth.h"
#include "model/arrangement/PlaylistModel.h"
#include "model/arrangement/internal/Tracks.h"
#include "model/commands/internal/Undo.h"
#include "model/mixer/ContainerModel.h"
#include "model/mixer/MixerModel.h"
#include "model/mixer/internal/Mixer.h"
#include "model/mixer/internal/Sidechain.h"
#include "model/project/ProjectContext.h"
#include "model/project/internal/Project.h"
#include "model/project/internal/ProjectContext.h"
#include "model/transport/RecordingModel.h"
#include "ui/components/ArmButton.h"
#include "ui/components/Controls.h"
#include "ui/components/PowerSwitch.h"
#include "ui/components/TrackSwitch.h"
#include "ui/components/WheelBurst.h"
#include "ui/components/WheelLatch.h"
#include "ui/mixer/ChannelStrip.h"
#include "ui/mixer/DeviceSlots.h"
#include "ui/mixer/MasterStrip.h"
#include "ui/mixer/MixerView.h"
#include "ui/mixer/StripParts.h"
#include "ui/theme/DesignTokens.h"
#include "ui/theme/LookAndFeel.h"
#include "ui/theme/Materials.h"
#include "ui/theme/Popups.h"
#include "ui/theme/TrackHue.h"

#include <algorithm>
#include <functional>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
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

bool anyLabelContains (juce::Component& parent, const juce::String& text)
{
    for (auto* label : phazite::test::findAll<juce::Label> (parent))
        if (label->getText().contains (text))
            return true;

    return false;
}
} // namespace

TEST_CASE ("A strip shows itself again only where what it shows changed: another track's edits that change what it shows, its own and "
           "a solo")
{
    // Three tracks with an EQ each; the first in a bus, sending to a return and with a compressor whose sidechain hears the
    // third; the second sending to the return too. The first's strip and the return's watched. Each strip reads what it
    // shows at a change of any track and skips showing it again where it is the same (ChannelStrip.h, Shown).
    MixerScreen screen;
    auto& song = *screen.song;
    const auto tracks = phazite::ensureTracks (song, 3);

    for (const auto track : tracks)
        phazite::test::addOwnDevice (song, track, phazite::devices::Equalizer::typeID);

    const auto bus = phazite::groupIntoFolder (song, { tracks[0] }, nullptr); // a bus, as every new folder is
    const auto reverb = phazite::addReturnTrack (song, "Reverb", nullptr);
    REQUIRE (bus.isValid());
    REQUIRE (reverb.isValid());
    REQUIRE (phazite::addSend (song, tracks[0], reverb, false).isValid());
    REQUIRE (phazite::addSend (song, tracks[1], reverb, false).isValid());
    const auto compressor = phazite::test::addOwnDevice (song, tracks[0], phazite::devices::Compressor::typeID);
    REQUIRE (compressor.isValid());
    phazite::setSidechainSource (song, compressor, tracks[2]);
    screen.open();
    auto& strip = screen.stripOf (tracks[0]);
    auto& returnStrip = screen.stripOf (reverb);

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

    // Another track's edits that do: the return it sends to renamed (its send's name), the bus it goes into (its Out), the
    // track its compressor's sidechain hears renamed (its slot's tooltip) and recoloured (its slot's stripe).
    CHECK (showsOnFirst ([&] { phazite::setTrackName (song, reverb, "Hall"); }));
    CHECK (phazite::test::findComponentWithTitle (strip, "Hall return") != nullptr);
    CHECK (showsOnFirst ([&] { phazite::setTrackName (song, bus, "Drums"); }));
    auto* out = dynamic_cast<juce::Button*> (phazite::test::findComponentWithTitle (strip, "Output"));
    REQUIRE (out != nullptr);
    CHECK (out->getButtonText().contains ("Drums"));
    CHECK (showsOnFirst ([&] { phazite::setTrackName (song, tracks[2], "Kick"); }));
    CHECK (anyTooltipContains (strip, "Listens to Kick"));
    CHECK (showsOnFirst ([&] { phazite::setTrackColour (song, tracks[2], phazite::TrackColourKey::reddishPurple); }));

    // A track that sends to the return renamed: the return's "from".
    CHECK (showsAgain ([&] { phazite::setTrackName (song, tracks[1], "Pad"); }, returnStrip));
    CHECK (anyLabelContains (returnStrip, "Pad"));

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

TEST_CASE ("A strip says which track it plays into and what plays into it; a return chooses its Out, and a bus sends to returns")
{
    // Lead plays into Fed (its saved output); Kick is in a bus, Drums; a return, Reverb.
    MixerScreen screen;
    auto& song = *screen.song;
    const auto tracks = phazite::ensureTracks (song, 3);
    const auto fed = tracks[0], lead = tracks[1], kick = tracks[2];
    phazite::setTrackName (song, fed, "Fed");
    phazite::setTrackName (song, lead, "Lead");
    phazite::setTrackName (song, kick, "Kick");
    const auto drums = phazite::groupIntoFolder (song, { kick }, nullptr);
    phazite::setTrackName (song, drums, "Drums");
    const auto reverb = phazite::addReturnTrack (song, "Reverb", nullptr);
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

    CHECK (outOf (lead)->getButtonText() == juce::String ("Out: Fed"));
    CHECK (anyLabelContains (screen.stripOf (fed), "Track, from Lead"));

    // Lead renamed: Fed's strip says so.
    phazite::setTrackName (song, lead, "Synth");
    screen.showAll();
    CHECK (anyLabelContains (screen.stripOf (fed), "Track, from Synth"));

    // The return's Out, which it can choose.
    CHECK (outOf (reverb)->getButtonText() == juce::String ("Out: Master"));
    CHECK (outOf (reverb)->isEnabled());

    // The bus has a send knob for the return.
    CHECK (phazite::test::findComponentWithTitle (screen.stripOf (drums), "Send to Reverb") != nullptr);

    // Fed's Out menu: the master, the bus, then under "Tracks" the others, Synth greyed with why (its sound already goes into
    // Fed), and a new bus.
    auto menu = phazite::ui::strip::makeOutputMenu (screen.context, screen.commands, fed);
    std::vector<juce::PopupMenu::Item> items;

    for (juce::PopupMenu::MenuItemIterator it (menu); it.next();)
        if (! it.getItem().isSeparator && ! it.getItem().isSectionHeader)
            items.push_back (it.getItem());

    REQUIRE (items.size() == 5);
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
    CHECK (outOf (fed)->getButtonText() == juce::String ("Out: Kick"));
    CHECK (anyLabelContains (screen.stripOf (kick), "Track, from Fed"));

    // A return's menu has no new bus.
    auto returnMenu = phazite::ui::strip::makeOutputMenu (screen.context, screen.commands, reverb);
    auto hasNewBus = false;

    for (juce::PopupMenu::MenuItemIterator it (returnMenu); it.next();)
        hasNewBus = hasNewBus || it.getItem().text.contains ("New Bus");

    CHECK_FALSE (hasNewBus);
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

    // Bus clicked twice: plain, then a bus again, each shown at once by the strip's own click.
    auto* busButton = dynamic_cast<juce::Button*> (phazite::test::findComponentWithTitle (strip, "Mix as a bus"));
    REQUIRE (busButton != nullptr);
    REQUIRE (busButton->onClick != nullptr);
    busButton->onClick();
    busButton->onClick();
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
    CHECK (differs ([] (Shown& s) { s.input = "Input: In 1"; }));
    CHECK (differs ([] (Shown& s) { s.muteSolo = phazite::MuteSolo {}; }));
    CHECK (differs ([] (Shown& s) { s.instrument.push_back ({}); }));
    CHECK (differs ([] (Shown& s) { s.effects.push_back ({}); }));
    CHECK (differs ([] (Shown& s) { s.sends.push_back ({}); }));
}

TEST_CASE ("A strip shows a track's instrument apart from its effects, and asks for one when its notes make no sound")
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

    // The texts of the buttons that show in a group of slots, as the user sees them.
    const auto buttonsIn = [&strip] (const juce::String& title)
    {
        juce::StringArray texts;

        if (auto* group = phazite::test::findComponentWithTitle (strip, title))
            for (auto* button : phazite::test::findAll<juce::TextButton> (*group))
                if (button->isVisible())
                    texts.add (button->getButtonText());

        return texts;
    };

    CHECK (buttonsIn ("Instrument") == juce::StringArray { "+ Instrument" });
    CHECK (buttonsIn ("Effects") == juce::StringArray { "+ Effect" });

    // Notes, and nothing to play them: the strip asks for an instrument.
    phazite::test::addMidiClip (*song, track, { phazite::BeatPosition(), phazite::BeatPosition::fromBeats (4.0) });
    CHECK (phazite::test::dispatchMessagesUntil ([&] { return buttonsIn ("Instrument") == juce::StringArray { "Choose instrument" }; }));

    // The instrument has its own slot, and effects go in theirs.
    const auto synth = phazite::test::setOwnInstrument (*song, track, phazite::devices::Synth::typeID);
    const auto reverb = phazite::test::addOwnDevice (*song, track, phazite::devices::Reverb::typeID);
    REQUIRE (synth.isValid());
    REQUIRE (reverb.isValid());
    const auto synthName = phazite::getDeviceName (*song, synth);
    const auto reverbName = phazite::getDeviceName (*song, reverb);
    CHECK (phazite::test::dispatchMessagesUntil ([&] { return buttonsIn ("Instrument").contains (synthName); }));
    CHECK_FALSE (buttonsIn ("Instrument").contains ("+ Instrument"));
    CHECK_FALSE (buttonsIn ("Instrument").contains (reverbName));
    CHECK (buttonsIn ("Effects").contains (reverbName));
    CHECK (buttonsIn ("Effects").contains ("+ Effect"));
    phazite::test::checkChildrenApart (strip);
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
        CHECK (fader (*strips[0]) == phazite::ui::strip::faderHeight);

        // The busy strip's six effects, each a line with its switch and name only; they scroll in what is left.
        auto* effects = phazite::test::findComponentWithTitle (*strips[0], "Effects");
        REQUIRE (effects != nullptr);
        CHECK (phazite::test::findAll<phazite::ui::Knob> (*effects).isEmpty());
        CHECK (effects->getHeight()
               <= 6 * (phazite::ui::strip::slotNameHeight + phazite::ui::Space::xs) + phazite::ui::strip::buttonHeight);
        phazite::test::checkChildrenApart (*strips[0]);
    }

    setSong (context, nullptr);
}

TEST_CASE ("A return's send knobs stand in one row across the mixer, whatever the strips hold above them, over where the sound goes")
{
    // They started under each strip's effects, so that a return's knobs stood at as many heights as the strips had effects, and
    // a look along the mixer couldn't compare them (the review of 2026-12-21).
    MixerScreen screen;
    auto& song = *screen.song;
    const auto tracks = phazite::ensureTracks (song, 3);

    for (const auto& type : phazite::getDeviceTypes (screen.context))
        if (type.description.fileOrIdentifier == phazite::devices::Synth::typeID)
            phazite::chooseInstrument (screen.context, tracks[1], type);

    for (int i = 0; i < 2; ++i)
        REQUIRE (phazite::test::addOwnDevice (song, tracks[1], phazite::devices::Reverb::typeID).isValid());

    const auto space = phazite::addReturnTrack (song, "Space", nullptr), echo = phazite::addReturnTrack (song, "Echo", nullptr);
    REQUIRE (space.isValid());
    REQUIRE (echo.isValid());
    REQUIRE (phazite::addSend (song, tracks[2], echo, false).isValid()); // a send made, and only offered on the others
    screen.open();
    screen.window->setSize (1400, 800);
    screen.showAll();

    // Each strip's send knobs, from the top, by where they are in the mixer.
    const auto sendsOf = [&screen] (phazite::TrackID track)
    {
        std::vector<int> places;
        auto& strip = screen.stripOf (track);

        for (auto* send : phazite::test::findAll<phazite::ui::strip::SendControl> (strip))
            places.push_back (screen.mixer->getLocalArea (send, send->getLocalBounds()).getY());

        std::sort (places.begin(), places.end());
        return places;
    };

    const auto first = sendsOf (tracks[0]);
    REQUIRE (first.size() == 2);
    CHECK (first[1] > first[0]);

    for (const auto track : tracks)
    {
        CHECK (sendsOf (track) == first);
        phazite::test::checkChildrenApart (screen.stripOf (track));

        // At the foot of what holds them: "+ Send" ends where that does, over where the sound goes; and under the effects.
        auto& strip = screen.stripOf (track);
        auto* view = phazite::test::findAll<juce::Viewport> (strip).getFirst();
        REQUIRE (view != nullptr);
        auto* effects = phazite::test::findComponentWithTitle (strip, "Effects");
        REQUIRE (effects != nullptr);
        CHECK (screen.mixer->getLocalArea (effects, effects->getLocalBounds()).getBottom() < first[0]);
        CHECK (view->getViewedComponent()->getHeight() == view->getHeight());
    }

    // Too low for the busy strip's effects and its sends both: there its sends follow its effects, none over another, and its
    // slots scroll; the others' stay at the foot.
    screen.window->setSize (1400, 500);
    screen.showAll();
    auto& busy = screen.stripOf (tracks[1]);
    auto* view = phazite::test::findAll<juce::Viewport> (busy).getFirst();
    REQUIRE (view != nullptr);
    CHECK (view->getViewedComponent()->getHeight() > view->getHeight());
    phazite::test::checkChildrenApart (*view->getViewedComponent());
    CHECK (sendsOf (tracks[0]) == sendsOf (tracks[2]));

    // A return's own strip keeps its own row empty, so that its other returns' knobs stand in their rows: the first's strip has
    // the second's knob alone, in the second row, and the other way round.
    screen.window->setSize (1400, 800);
    screen.showAll();
    const auto rows = sendsOf (tracks[0]);
    REQUIRE (rows.size() == 2);
    CHECK (sendsOf (space) == std::vector<int> { rows[1] });
    CHECK (sendsOf (echo) == std::vector<int> { rows[0] });
}

TEST_CASE ("A selected strip's name is washed in its track's colour, as its header in the playlist is, half as much shown below, with "
           "no outline; the words on it read, and the rest of the strip keeps its plate")
{
    // The whole strip was washed in the accent and outlined, where a selected header takes its track's colour and an outline
    // means the keyboard's focus; and the wash took the strip's muted headings under 4.5:1 (the review of 2026-12-21).
    phazite::ui::LookAndFeel lookAndFeel;
    MixerScreen screen;
    const auto tracks = phazite::ensureTracks (*screen.song, 1);
    screen.open();
    screen.window->setLookAndFeel (&lookAndFeel);
    const juce::ScopeGuard noLook { [&screen] { screen.window->setLookAndFeel (nullptr); } };

    for (const auto& colour : phazite::getTrackColours())
    {
        CAPTURE (std::string (colour.word));
        phazite::setTrackColours (screen.context, tracks, colour.key);
        screen.showAll();
        auto& strip = screen.stripOf (tracks[0]);
        juce::Label* name = nullptr;

        for (auto* label : phazite::test::findAll<juce::Label> (strip))
            if (label->getText() == phazite::getTrackRow (screen.context, tracks[0])->name)
                name = label;

        REQUIRE (name != nullptr);

        for (const auto theme : { phazite::ui::ThemeName::dark, phazite::ui::ThemeName::light, phazite::ui::ThemeName::porcelainDark,
                                  phazite::ui::ThemeName::porcelainLight, phazite::ui::ThemeName::slateDark,
                                  phazite::ui::ThemeName::slateLight, phazite::ui::ThemeName::highContrast })
        {
            CAPTURE (static_cast<int> (theme));
            lookAndFeel.setTheme (theme);
            screen.window->sendLookAndFeelChange();
            const auto& p = phazite::ui::getPalette (strip);
            const auto hue = phazite::ui::getTrackHue (colour.key, theme);

            // Left of the name's words, in its row; the plate under the name's rows; and the strip's edge half-way down.
            const auto paintedAt = [&strip] (int x, int y)
            { return strip.createComponentSnapshot (strip.getLocalBounds()).getPixelAt (x, y); };
            const auto nameY = name->getBounds().getCentreY(), belowY = phazite::ui::strip::headerHeight + 2 * phazite::ui::Space::xs - 1;
            const auto edgeX = phazite::ui::strip::plateInset;

            for (const auto& [isSelected, isShownBelow, share] :
                 { std::tuple (false, false, 0.0f), std::tuple (true, false, 1.0f), std::tuple (true, true, 1.0f),
                   std::tuple (false, true, phazite::ui::TrackTint::shownWash) })
            {
                CAPTURE (isSelected);
                CAPTURE (isShownBelow);
                strip.setSelected (isSelected);
                strip.setShownBelow (isShownBelow);
                strip.setRelated (false);
                const auto ground = phazite::ui::getTrackWashOver (p.surfaceRaised, hue, strip, share);
                const auto painted = paintedAt (name->getX() + 1, nameY);
                CHECK (std::abs (painted.getRed() - ground.getRed()) + std::abs (painted.getGreen() - ground.getGreen())
                           + std::abs (painted.getBlue() - ground.getBlue())
                       <= 3);
                CHECK (paintedAt (strip.getWidth() / 2, belowY) == p.surfaceRaised);
                CHECK (paintedAt (edgeX, strip.getHeight() / 2) == p.surfaceRaised); // no outline
                CHECK (phazite::ui::getContrastRatio (name->findColour (juce::Label::textColourId), ground) >= 4.5);
            }

            // The routing's outline stays, faint.
            strip.setSelected (false);
            strip.setShownBelow (false);
            strip.setRelated (true);
            CHECK (paintedAt (edgeX, strip.getHeight() / 2) != p.surfaceRaised);
            strip.setRelated (false);
        }
    }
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

    // The compressor's slot shows how far it turns the sound down: between its name and its switch.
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
    auto* compressorSlot = compressorName->getParentComponent();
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
    CHECK (meter->getParentComponent() == compressorSlot);
    CHECK (meter->isVisible());
    CHECK_FALSE (meter->getBounds().isEmpty());

    setSong (context, nullptr);
}

TEST_CASE ("A return's strip says which tracks send to it, or that none does yet")
{
    MixerScreen screen;
    auto& song = *screen.song;
    const auto track = phazite::ensureTracks (song, 1)[0];
    phazite::setTrackName (song, track, "Lead");
    const auto reverb = phazite::addReturnTrack (song, "Reverb", nullptr);
    REQUIRE (reverb.isValid());
    screen.open();
    auto& returnStrip = screen.stripOf (reverb);
    CHECK (anyLabelContains (returnStrip, "Return: nothing sends to it yet"));

    REQUIRE (phazite::addSend (song, track, reverb, false).isValid());
    screen.showAll();
    CHECK (anyLabelContains (returnStrip, "Return, from Lead"));
    CHECK_FALSE (anyLabelContains (returnStrip, "nothing sends"));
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

TEST_CASE ("The mixer puts the returns next to the master, and outlines what the selected channel sends to")
{
    auto song = phazite::createSong();
    const auto tracks = phazite::ensureTracks (*song, 2);
    const auto reverbReturn = phazite::addReturnTrack (*song, "Reverb", nullptr);
    REQUIRE (reverbReturn.isValid());
    phazite::moveTracksAfter (*song, { reverbReturn }, {}); // first in the playlist

    phazite::ProjectContext context { phazite::test::getEngineContext() }; // the open project, as the app has it
    setSong (context, song.get());
    auto& selection = getSelection (context);
    phazite::CommandRegistry registry;
    phazite::ui::CommandBridge commands { registry };
    phazite::ui::MixerView mixer { commands, context };
    phazite::test::TestWindow window { mixer, 900, 600 };
    phazite::test::dispatchPendingMessages();

    // The return's strip comes last, set apart from the tracks'.
    const auto strips = phazite::test::findAll<phazite::ui::ChannelStrip> (mixer);
    REQUIRE (strips.size() == 3);
    CHECK (strips[0]->getTrack() == tracks[0]);
    CHECK (strips[2]->getTrack() == reverbReturn);
    CHECK (strips[2]->getX() > strips[1]->getRight());

    // Selecting a track that sends to the return outlines the return's strip, and the other way round.
    REQUIRE (phazite::addSend (*song, tracks[0], reverbReturn, false).isValid());
    selection.selectOnly (tracks[0]);
    phazite::test::dispatchPendingMessages();
    CHECK (strips[2]->isRelated());
    CHECK_FALSE (strips[1]->isRelated());

    selection.selectOnly (reverbReturn);
    phazite::test::dispatchPendingMessages();
    CHECK (strips[0]->isRelated());
    CHECK_FALSE (strips[1]->isRelated());

    selection.deselectAll();
    setSong (context, nullptr);
}

TEST_CASE ("The mixer has no row of its own: a slim column after the returns adds one, and a sidechain outlines both its ends")
{
    auto song = phazite::createSong();
    phazite::ensureTracks (*song, 2);
    phazite::ProjectContext context { phazite::test::getEngineContext() }; // the open project, as the app has it
    setSong (context, song.get());
    const auto tracks = phazite::getAllPlaylistTracks (context);
    REQUIRE (tracks.size() == 2);
    phazite::CommandRegistry registry;
    int returnsAdded = 0;
    registry.add ({ .id = "track.addReturn", .name = "Add Return Track", .perform = [&returnsAdded] { ++returnsAdded; } });
    phazite::ui::CommandBridge commands { registry };
    phazite::ui::MixerView mixer { commands, context };
    phazite::test::TestWindow window { mixer, 900, 600 };
    phazite::test::dispatchPendingMessages();

    // The strips start at the mixer's top, and the "+" sits after the last of them, level with their names.
    const auto strips = phazite::test::findAll<phazite::ui::ChannelStrip> (mixer);
    REQUIRE (strips.size() == 2);
    CHECK (strips[0]->getScreenY() == mixer.getScreenY());
    auto* add = phazite::test::findComponentWithTitle (mixer, "Add Return Track");
    REQUIRE (add != nullptr);
    CHECK (add->isShowing());
    CHECK (add->getScreenX() >= strips[1]->getScreenBounds().getRight());
    CHECK (add->getScreenY() < strips[1]->getScreenY() + phazite::ui::strip::headerHeight);
    phazite::test::Mouse mouse (*add);
    mouse.click (add->getLocalBounds().getCentre());
    CHECK (returnsAdded == 1);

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
// A track sending to a return, after its fader, in its strip, as the mixer shows it, its history empty.
struct StripScreen
{
    StripScreen()
    {
        song.addReturn (track, "phaziteReverb", -6.0f);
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

TEST_CASE ("A strip's pan knob dragged is one undo step, Escape in the middle of the drag puts it back, and a double-click centres it")
{
    StripScreen screen;
    auto& history = screen.getSong().getHistory();
    auto* knob = phazite::test::findComponentWithTitle (screen.strip, "Pan");
    REQUIRE (knob != nullptr);
    const auto panOf = [&screen] { return phazite::getPan (screen.song.context, screen.track).getValue(); };
    const auto centred = panOf();
    phazite::test::Mouse mouse (*knob);
    const auto middle = knob->getLocalBounds().getCentre();

    // Dragged up and let go: the pan moves with it, as one step, which Undo puts back.
    mouse.press (middle);
    mouse.dragTo (middle.translated (0, -10));
    mouse.dragTo (middle.translated (0, -40));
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
    mouse.dragTo (middle.translated (0, -10));
    mouse.dragTo (middle.translated (0, -40));
    CHECK (panOf() > centred);
    screen.window.pressKey (juce::KeyPress (juce::KeyPress::escapeKey));
    mouse.dragTo (middle.translated (0, -60));
    mouse.release();
    mouse.pause();
    CHECK (panOf() == doctest::Approx (centred));
    CHECK_FALSE (history.canUndo());
    CHECK_FALSE (history.canRedo());

    // Dragged, then double-clicked: centred again, a step of its own, which Undo takes back to where the drag left it.
    mouse.press (middle);
    mouse.dragTo (middle.translated (0, -10));
    mouse.dragTo (middle.translated (0, -40));
    mouse.release();
    mouse.pause();
    REQUIRE (panOf() > centred);
    const auto left = panOf();
    mouse.doubleClick (middle);
    CHECK (panOf() == doctest::Approx (centred));
    phazite::undo (screen.getSong());
    CHECK (panOf() == doctest::Approx (left));
}

TEST_CASE ("A strip's Pre/Post switch, clicked, moves where the send takes the sound, before the fader or after it, as one undo step")
{
    StripScreen screen;
    const auto sends = [&screen] { return phazite::getSends (screen.song.context, screen.track); };
    REQUIRE (sends().size() == 1);
    REQUIRE_FALSE (sends()[0].preFader);

    // After the fader, as a send starts: a click takes it before the fader, and the switch says so.
    auto* post = screen.findButton ("Post");
    REQUIRE (post != nullptr);
    phazite::test::Mouse (*post).click (post->getLocalBounds().getCentre());
    REQUIRE (sends().size() == 1);
    CHECK (sends()[0].preFader);
    CHECK (screen.getSong().getHistory().canUndo());
    screen.showAll();
    auto* pre = screen.findButton ("Pre");
    REQUIRE (pre != nullptr);

    // One step: Undo takes it back after the fader. And clicked again, after the fader again.
    phazite::undo (screen.getSong());
    CHECK_FALSE (sends()[0].preFader);
    CHECK_FALSE (screen.getSong().getHistory().canUndo());
    screen.showAll();
    post = screen.findButton ("Post");
    REQUIRE (post != nullptr);
    phazite::test::Mouse (*post).click (post->getLocalBounds().getCentre());
    REQUIRE (sends()[0].preFader);
    screen.showAll();
    pre = screen.findButton ("Pre");
    REQUIRE (pre != nullptr);
    phazite::test::Mouse (*pre).click (pre->getLocalBounds().getCentre());
    CHECK_FALSE (sends()[0].preFader);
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
    const auto labels = phazite::test::findAll<juce::Label> (screen.strip);
    CHECK (std::any_of (labels.begin(), labels.end(), [] (const juce::Label* label) { return label->getText() == "Armed: In 1"; }));

    // A click disarms it, and the switch goes: a track with notes records none.
    phazite::test::Mouse (*arm).click (arm->getLocalBounds().getCentre());
    CHECK_FALSE (phazite::isArmed (context, screen.track));
    screen.showAll();
    CHECK_FALSE (arm->isShowing());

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
    const auto lastWhole = view.getRight() / phazite::ui::ChannelStrip::width - 1; // no returns: no gap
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
    // Returns R1, R2 and R3, R1 sending to R3 and R2 to R1: R2's sound reaches R3, so a send from R3 to R2 would bring it back.
    auto song = phazite::createSong();
    const auto r1 = phazite::addReturnTrack (*song, "R1", nullptr);
    const auto r2 = phazite::addReturnTrack (*song, "R2", nullptr);
    const auto r3 = phazite::addReturnTrack (*song, "R3", nullptr);
    REQUIRE (phazite::addSend (*song, r1, r3, false).isValid());
    REQUIRE (phazite::addSend (*song, r2, r1, false).isValid());
    CHECK_FALSE (phazite::addSend (*song, r3, r2, false).isValid());
    CHECK_FALSE (phazite::addSend (*song, r3, r1, false).isValid());
    CHECK (phazite::getSends (*song, r3).empty());

    // Without the loop, it is made.
    const auto track = phazite::ensureTracks (*song, 1)[0];
    CHECK (phazite::addSend (*song, track, r2, false).isValid());
}

TEST_CASE ("When a send makes a loop of another's, the mixer takes that strip's knob away, and a knob left turning makes none")
{
    // Returns R1, R2 and R3, R1 sending to R3: R3's strip has knobs to send to R1 and R2.
    auto song = phazite::createSong();
    const auto r1 = phazite::addReturnTrack (*song, "R1", nullptr);
    const auto r2 = phazite::addReturnTrack (*song, "R2", nullptr);
    const auto r3 = phazite::addReturnTrack (*song, "R3", nullptr);
    REQUIRE (phazite::addSend (*song, r1, r3, false).isValid());
    song->getHistory().clear();
    phazite::ProjectContext context { phazite::test::getEngineContext() };
    setSong (context, song.get());
    phazite::CommandRegistry registry;
    phazite::ui::CommandBridge commands { registry };
    phazite::ui::MixerView mixer { commands, context };
    phazite::test::TestWindow window { mixer, 900, 700 };
    phazite::test::dispatchPendingMessages();

    const auto stripOf = [&mixer] (phazite::TrackID track) -> phazite::ui::ChannelStrip&
    {
        for (auto* strip : phazite::test::findAll<phazite::ui::ChannelStrip> (mixer))
            if (strip->getTrack() == track)
                return *strip;

        FAIL ("no strip shows the track");
        throw std::logic_error ("unreachable");
    };

    const auto hasKnob = [&] (phazite::TrackID on, const juce::String& to)
    { return phazite::test::findComponentWithTitle (stripOf (on), "Send to " + to) != nullptr; };

    REQUIRE (hasKnob (r3, "R2"));
    auto stale = phazite::getSendLevelTo (context, r3, r2); // as R3's knob holds it
    REQUIRE (stale.isValid());

    // R2's knob to R1 turned, which makes the send: R2's sound now reaches R3, so R3's knob to R2 goes.
    auto toR1 = phazite::getSendLevelTo (context, r2, r1);
    toR1.beginGesture();
    toR1.setValue (0.5f);
    toR1.endGesture();
    phazite::test::dispatchPendingMessages();
    REQUIRE (phazite::getSends (*song, r2).size() == 1);
    CHECK (phazite::test::runTimersUntil ([&] { return ! stripOf (r3).isRefreshDue(); }));
    CHECK_FALSE (hasKnob (r3, "R2"));

    // A knob that was still there, turned, makes no send: the send would bring R2's sound back to it.
    stale.beginGesture();
    stale.setValue (0.5f);
    stale.endGesture();
    phazite::test::dispatchPendingMessages();
    CHECK (phazite::getSends (*song, r3).empty());

    setSong (context, nullptr);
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
        if (type.description.fileOrIdentifier == phazite::devices::Synth::typeID)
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

        CHECK (offArms >= 3);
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
        if (type.description.fileOrIdentifier == phazite::devices::Synth::typeID)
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
        CHECK (name->getX() == inset);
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

        // The master's the same: there the mixer's ground, which it fills round its plate, and its plate below the corner.
        auto* master = phazite::test::findAll<phazite::ui::MasterStrip> (*screen.mixer).getFirst();
        REQUIRE (master != nullptr);
        const auto masterImage = master->createComponentSnapshot (master->getLocalBounds(), true, 1.0f);
        const auto masterCorner = masterImage.getPixelAt (phazite::ui::strip::plateInset + 1, 1);
        const auto masterPlate = masterImage.getPixelAt (phazite::ui::strip::plateInset + 1, 20);
        CHECK ((masterCorner != masterPlate) == (look == phazite::ui::Look::porcelain));
    }
}
