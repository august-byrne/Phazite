// SPDX-License-Identifier: AGPL-3.0-or-later
// A plug-in's parameters through its updates: the song refers to each by the plug-in's own ID for it (a VST3's number),
// which an update keeps wherever it moves the parameter in the plug-in's list. A project saved with one version of the
// stand-in plug-in, opened with another; and a crashed plug-in reloaded, in the same version or in another one installed
// meanwhile: the values set by hand it keeps, whatever moved them, and what the song set of it while it was gone.
#include "EnginePlayback.h"
#include "SandboxedPlugins.h"
#include "TestDeviceValues.h"
#include "TestHelpers.h"
#include "TestPlugin.h"
#include "TestSong.h"
#include "UiTestHelpers.h"
#include "model/automation/AutomationModel.h"
#include "model/automation/internal/Automation.h"
#include "model/base/internal/AutomationPasses.h"
#include "model/base/internal/Schema.h"
#include "model/commands/CommandRegistry.h"
#include "model/commands/internal/Undo.h"
#include "model/devices/internal/Parameters.h"
#include "model/mixer/internal/Mixer.h"
#include "model/modulation/internal/Modulation.h"
#include "model/plugins/internal/DeviceStore.h"
#include "model/project/internal/ProjectContext.h"
#include "player/playback/internal/PlaybackSession.h"
#include "player/plugins/ReloadedPlugins.h"
#include "player/plugins/internal/PluginInstances.h"
#include "ui/components/Controls.h"
#include "ui/components/DisplayTicker.h"
#include "ui/components/ParameterText.h"
#include "ui/input/CommandBridge.h"
#include "ui/mixer/DevicesView.h"

#include <algorithm>
#include <memory>
#include <optional>
#include <utility>

namespace
{
using phazite::test::EnginePlayback;
using phazite::test::SandboxedPlugins;
using phazite::test::TestPlugin;

// A project with the stand-in on its track, in its first version (Gain, then Tone): Gain set by hand to 0.3, then
// automated from 0.2 to 0.8 and shown in a lane, and Tone moved by an LFO.
struct Saved
{
    Saved()
    {
        auto& song = getSong();
        plugin = TestPlugin::add (song, track);
        REQUIRE (phazite::findPluginInstance (song, plugin) != nullptr);
        gain = { plugin, TestPlugin::gainID };
        tone = { plugin, TestPlugin::toneID };

        phazite::test::setValueAsControl (song, gain, 0.3f);
        phazite::addPoint (song, gain, { phazite::BeatPosition::fromBeats (0.0), 0.2f });
        phazite::addPoint (song, gain, { phazite::BeatPosition::fromBeats (4.0), 0.8f });
        phazite::showLane (song, track, gain);
        const auto lfo = phazite::addModulator (song, track, phazite::ModulatorType::lfo);
        REQUIRE (lfo.isValid());
        phazite::setModulation (song, lfo, tone, 0.5f);
    }

    phazite::Song& getSong() const { return *phazite::findSong (test.context); }

    // What Phazite's engine plays of the song now.
    const phazite::SongPlayer& play() const
    {
        auto* session = phazite::getSession (test.context);
        REQUIRE (session != nullptr);
        session->update();
        return session->getPlayer();
    }

    TestPlugin testPlugin; // known while the song is
    phazite::test::TestSong test;
    const phazite::TrackID track = test.firstTrack;
    phazite::DeviceID plugin;
    phazite::ParameterRef gain, tone;
};

// The stand-in on the song's track with nothing set and nothing that moves it: its Gain at 1 and its Tone at a half.
struct Untouched
{
    phazite::Song& getSong() const { return *phazite::findSong (test.context); }

    TestPlugin testPlugin; // known while the song is
    phazite::test::TestSong test;
    const phazite::DeviceID plugin = TestPlugin::add (getSong(), test.firstTrack);
    const phazite::ParameterRef gain { plugin, TestPlugin::gainID }, tone { plugin, TestPlugin::toneID };
};

// Another version of the stand-in installed while Phazite runs, as an update of a plug-in puts its file there: every helper
// started from then on makes it in that version (host/TestPlugins.h), until this goes.
struct InstalledVersion
{
    explicit InstalledVersion (int version) { install (version); }
    ~InstalledVersion() { phazite::test::TestPlugins::getInstalledVersion().deleteFile(); }

    void install (int version) const
    {
        REQUIRE (phazite::test::TestPlugins::getInstalledVersion().replaceWithText (juce::String (version)));
    }
};

phazite::SandboxedInstance& getInstance (const phazite::Song& song, phazite::DeviceID plugin)
{
    auto* instance = phazite::findPluginInstance (song, plugin);
    REQUIRE (instance != nullptr);
    return *instance;
}

// Its helper gone, as of a plug-in that crashes.
void crash (const phazite::Song& song, phazite::DeviceID plugin)
{
    auto& instance = getInstance (song, plugin);
    instance.getRemote().getHelper().kill();
    REQUIRE (phazite::test::dispatchMessagesUntil ([&instance] { return instance.hasCrashed(); }));
}

// A crashed one's reload begun, as its slot's click begins it: whether it has ended, once it has.
std::shared_ptr<bool> beginReload (phazite::ProjectContext& context, phazite::DeviceID plugin)
{
    auto done = std::make_shared<bool> (false);
    phazite::reloadDevice (context, plugin,
                           [done] (std::optional<juce::String> problem)
                           {
                               CHECK_MESSAGE (! problem.has_value(), problem.value_or (juce::String()));
                               *done = true;
                           });
    return done;
}

void reload (phazite::ProjectContext& context, phazite::DeviceID plugin)
{
    const auto done = beginReload (context, plugin);
    REQUIRE (phazite::test::dispatchMessagesUntil ([done] { return *done; }));
}

// What a state of the stand-in's holds, in every version of it (1 for the Gain of one without it); and what the plug-in has
// now, in its helper.
struct Held
{
    float gain = 0.0f, tone = 0.0f;
};

Held readState (const juce::MemoryBlock& state)
{
    REQUIRE (state.getSize() >= 8);
    juce::MemoryInputStream in (state, false);
    const auto gain = in.readFloat();
    return { gain, in.readFloat() };
}

Held getHeld (const phazite::Song& song, phazite::DeviceID plugin)
{
    const auto state = getInstance (song, plugin).getRemote().getState (phazite::test::hangTimeout);
    REQUIRE (state.has_value());
    return readState (*state);
}

// Once Phazite holds its state as it is now, which it asks for once the plug-in is quiet.
void waitForState (const phazite::Song& song, phazite::DeviceID plugin)
{
    const auto& instance = getInstance (song, plugin);
    REQUIRE (phazite::test::dispatchMessagesUntil ([&instance] { return ! instance.isStateUnasked() && ! instance.isAskingState(); }));
}

void deleteCurve (phazite::Song& song, const phazite::ParameterRef& parameter)
{
    const phazite::UndoStep step (song, "Delete Points");
    phazite::deletePoints (song, parameter, { 0, 1 });
}
} // namespace

TEST_CASE ("A song refers to a plug-in's parameters by the plug-in's own IDs, which its update keeps")
{
    namespace schema = phazite::schema;
    Saved saved;

    // What refers to Gain names it by the plug-in's "1": its value set by hand and its automation.
    const auto element = phazite::test::copyDevice (saved.getSong(), saved.plugin);
    CHECK (element.getChildWithName (schema::VALUE)[schema::valueParameter].toString() == juce::String (TestPlugin::gainID));
    const auto curves = phazite::getCurveKeys (saved.getSong());
    CHECK (std::find (curves.begin(), curves.end(), saved.gain) != curves.end());

    // Version 2 has Tone first, then Gain, then a new Drive: Gain is second in its list now, under the same ID.
    saved.testPlugin.setVersion (2);
    saved.test.reopen();
    auto& song = saved.getSong();
    auto* instance = phazite::findPluginInstance (song, saved.plugin);
    REQUIRE (instance != nullptr);
    REQUIRE (instance->findParameter (TestPlugin::gainID) == 1);
    const phazite::ParameterRef drive { saved.plugin, "2" };
    REQUIRE (phazite::describeParameter (song, saved.gain).has_value());
    REQUIRE (phazite::describeParameter (song, drive).has_value());
    CHECK (phazite::describeParameter (song, saved.gain)->name == juce::String ("Gain"));
    CHECK (phazite::describeParameter (song, saved.tone)->name == juce::String ("Tone"));
    CHECK (phazite::describeParameter (song, drive)->name == juce::String ("Drive"));

    // Gain keeps its automation, its value set by hand and its lane; Tone its LFO; Drive gets nothing.
    CHECK (phazite::getPoints (song, saved.gain).size() == 2);
    CHECK (phazite::getValueSetByHand (song, saved.gain) == doctest::Approx (0.3f));
    CHECK (instance->getParameterValue (1) == doctest::Approx (0.3f));
    CHECK (phazite::getModulations (song, saved.gain).empty());
    CHECK (phazite::getPoints (song, saved.tone).empty());
    CHECK (phazite::getModulations (song, saved.tone).size() == 1);
    CHECK (phazite::getPoints (song, drive).empty());
    CHECK (phazite::getModulations (song, drive).empty());

    const auto lanes = phazite::getLanes (song, saved.track);
    REQUIRE (lanes.size() == 1);
    CHECK (lanes[0].parameter == saved.gain);

    // What Phazite's engine plays moves Gain by its automation and Tone by its LFO, and leaves Drive alone.
    const auto& player = saved.play();
    CHECK (player.getPlayedValue (saved.gain, false).has_value());
    CHECK (player.isMoved (saved.gain));
    CHECK (player.isMoved (saved.tone));
    CHECK_FALSE (player.isMoved (drive));
}

TEST_CASE ("A parameter that a plug-in's update removed plays nothing, and the song keeps what refers to it")
{
    Saved saved;

    // Version 3 has Tone alone, first as before: Gain is gone.
    saved.testPlugin.setVersion (3);
    saved.test.reopen();
    auto& song = saved.getSong();
    auto* instance = phazite::findPluginInstance (song, saved.plugin);
    REQUIRE (instance != nullptr);
    REQUIRE (instance->getParameterInfos().size() == 1);
    CHECK (instance->findParameter (TestPlugin::gainID) < 0);
    CHECK (instance->findParameter (TestPlugin::toneID) == 0);

    // Gain's automation and value set by hand stay the song's, for a version that has it again, but land on nothing:
    // Tone keeps its own value and its LFO, and none of Gain's automation.
    CHECK (phazite::getPoints (song, saved.gain).size() == 2);
    CHECK (phazite::getValueSetByHand (song, saved.gain) == doctest::Approx (0.3f));
    CHECK (phazite::getPoints (song, saved.tone).empty());
    CHECK (instance->getParameterValue (0) == doctest::Approx (0.5f));
    CHECK (phazite::getModulations (song, saved.tone).size() == 1);

    // What Phazite's engine plays has no Gain to move.
    const auto& player = saved.play();
    CHECK_FALSE (player.getPlayedValue (saved.gain, false).has_value());
    CHECK (player.getPlayedValue (saved.tone, false).has_value());
    CHECK (player.isMoved (saved.tone));
}

TEST_CASE ("A crashed plug-in reloaded in another version, installed meanwhile, has its parameters by their own IDs")
{
    // Known bug 293: the parameters of the version that opened were read by the places of the one that crashed, so that
    // what the song set and moved of Gain set and moved Tone.
    Saved saved;
    auto& song = saved.getSong();
    saved.test.setTempo (120.0);
    phazite::CommandRegistry registry;
    phazite::ui::CommandBridge commands { registry };
    phazite::ui::DevicesView view { commands, saved.test.context };
    phazite::test::TestWindow window { view, 1600, 380 };
    view.showDevice (saved.plugin);
    const auto findKnob = [&view] (const char* name) -> phazite::ui::Knob*
    {
        if (view.getShownBody() != nullptr)
            for (auto* knob : phazite::test::findAll<phazite::ui::Knob> (*view.getShownBody()))
                if (knob->getTitle() == juce::String (name))
                    return knob;

        return nullptr;
    };
    REQUIRE (findKnob ("Gain") != nullptr);
    CHECK (findKnob ("Drive") == nullptr);

    // Version 2 has Tone first, then Gain, then a new Drive.
    auto& plugins = phazite::getSession (saved.test.context)->getPlugins();
    const auto generation = plugins.getGeneration (saved.plugin);
    const phazite::ParameterRef drive { saved.plugin, "2" };
    const InstalledVersion installed (2);
    crash (song, saved.plugin);
    reload (saved.test.context, saved.plugin);
    const auto& updated = getInstance (song, saved.plugin);
    CHECK (plugins.getGeneration (saved.plugin) == generation + 1);
    REQUIRE (updated.getParameterInfos().size() == 3);
    REQUIRE (updated.findParameter (TestPlugin::toneID) == 0);
    REQUIRE (updated.findParameter (TestPlugin::gainID) == 1);
    REQUIRE (updated.findParameter (drive.parameter) == 2);

    // Each has the value the song sets by hand, which the song still holds, its automation too; Drive has its own.
    CHECK (updated.getParameterValue (0) == doctest::Approx (0.5f));
    CHECK (updated.getParameterValue (1) == doctest::Approx (0.3f));
    CHECK (updated.getParameterValue (2) == doctest::Approx (0.0f));
    CHECK (phazite::getValueSetByHand (song, saved.gain) == doctest::Approx (0.3f));
    CHECK (phazite::getValueSetByHand (song, saved.tone) == doctest::Approx (0.5f));
    CHECK (phazite::getPoints (song, saved.gain).size() == 2);
    REQUIRE (phazite::describeParameter (song, drive).has_value());
    CHECK (phazite::describeParameter (song, drive)->name == juce::String ("Drive"));

    // The Devices view shows its parameters as they are now.
    CHECK (phazite::test::dispatchMessagesUntil ([&findKnob] { return findKnob ("Drive") != nullptr; }));

    // Played, Gain's curve moves Gain: at the second beat it is half way from 0.2 to 0.8.
    EnginePlayback playback { EnginePlayback::Input::silence, EnginePlayback::Timing::asRender };
    saved.test.run ("transport.playStop");
    playback.play (1.0);
    CHECK (getHeld (song, saved.plugin).gain == doctest::Approx (0.5f).epsilon (0.02));
    const auto& player = saved.play();
    CHECK (player.isMoved (saved.gain));
    CHECK (player.isMoved (saved.tone));
    CHECK_FALSE (player.isMoved (drive));

    // With the curve gone, it is as set by hand again; and its control sets it.
    deleteCurve (song, saved.gain);
    playback.play (0.1);
    CHECK (getHeld (song, saved.plugin).gain == doctest::Approx (0.3f));
    phazite::test::setValueAsControl (song, saved.gain, 0.9f);
    CHECK (getHeld (song, saved.plugin).gain == doctest::Approx (0.9f));

    // And what the plug-in's own window sets of it is its value in the song.
    TestPlugin::setGain (song, saved.plugin, 0.7f);
    CHECK (phazite::getValueSetByHand (song, saved.gain) == doctest::Approx (0.7f));
}

TEST_CASE ("A crashed plug-in reloaded without a parameter it had plays the rest, and has it again as the song sets it once a "
           "version has it")
{
    // Known bug 293: a version with fewer parameters had those it hasn't read past the end of its list.
    Saved saved;
    auto& song = saved.getSong();
    saved.test.setTempo (120.0);
    EnginePlayback playback { EnginePlayback::Input::silence, EnginePlayback::Timing::asRender };
    saved.test.run ("transport.playStop");

    // Version 3 has Tone alone, first where Gain was.
    const InstalledVersion installed (3);
    crash (song, saved.plugin);
    reload (saved.test.context, saved.plugin);

    {
        const auto& shorter = getInstance (song, saved.plugin);
        REQUIRE (shorter.getParameterInfos().size() == 1);
        CHECK (shorter.findParameter (TestPlugin::gainID) < 0);
        REQUIRE (shorter.findParameter (TestPlugin::toneID) == 0);
        CHECK (shorter.getParameterValue (0) == doctest::Approx (0.5f));
    }

    // Played and saved so, the song keeps what it sets of Gain, and moves Tone alone.
    playback.play (0.5);
    CHECK (saved.play().isMoved (saved.tone));
    CHECK_FALSE (saved.play().getPlayedValue (saved.gain, false).has_value());
    saved.test.saveWithPluginStates();
    CHECK (phazite::getPoints (song, saved.gain).size() == 2);
    CHECK (phazite::getValueSetByHand (song, saved.gain) == doctest::Approx (0.3f));
    CHECK (phazite::getValueSetByHand (song, saved.tone) == doctest::Approx (0.5f));

    // The first version again: Gain has the value the song sets by hand, not the one the shorter version's state says.
    installed.install (1);
    crash (song, saved.plugin);
    reload (saved.test.context, saved.plugin);
    const auto& back = getInstance (song, saved.plugin);
    REQUIRE (back.findParameter (TestPlugin::gainID) == 0);
    REQUIRE (back.findParameter (TestPlugin::toneID) == 1);
    CHECK (back.getParameterValue (0) == doctest::Approx (0.3f));
    CHECK (back.getParameterValue (1) == doctest::Approx (0.5f));
    CHECK (phazite::getValueSetByHand (song, saved.gain) == doctest::Approx (0.3f));
    deleteCurve (song, saved.gain);
    playback.play (0.1);
    CHECK (getHeld (song, saved.plugin).gain == doctest::Approx (0.3f));
}

TEST_CASE ("The values set by hand of a plug-in's parameters that automation and modulation move stay as they are through its "
           "crash and its reload")
{
    // Its state holds the values it was moved to, which its reload took for values the plug-in set itself: the song's were
    // overwritten, so that a modulator moved the parameter from another value from then on.
    Saved saved;
    auto& song = saved.getSong();
    saved.test.setTempo (120.0);
    EnginePlayback playback { EnginePlayback::Input::silence, EnginePlayback::Timing::asRender };
    saved.test.run ("transport.playStop");
    playback.play (1.0);
    saved.test.saveWithPluginStates(); // which asks it for its state, as it is moved
    const auto moved = readState (getInstance (song, saved.plugin).getLastState());
    REQUIRE (moved.gain == doctest::Approx (0.5f).epsilon (0.02));

    crash (song, saved.plugin);
    reload (saved.test.context, saved.plugin);
    const auto& instance = getInstance (song, saved.plugin);
    CHECK (instance.getParameterValue (0) == doctest::Approx (0.3f));
    CHECK (instance.getParameterValue (1) == doctest::Approx (0.5f));
    CHECK (phazite::getValueSetByHand (song, saved.gain) == doctest::Approx (0.3f));
    CHECK (phazite::getValueSetByHand (song, saved.tone) == doctest::Approx (0.5f));

    // Moved no more, it plays them.
    deleteCurve (song, saved.gain);
    playback.play (0.1);
    CHECK (getHeld (song, saved.plugin).gain == doctest::Approx (0.3f));
}

TEST_CASE ("A parameter whose automation goes while its plug-in is gone comes back at its value set by hand")
{
    // Nothing moves it any more as the plug-in is reloaded, from a state that holds where it was moved to, which was taken
    // for a value the plug-in set itself.
    Saved saved;
    auto& song = saved.getSong();
    saved.test.setTempo (120.0);
    EnginePlayback playback { EnginePlayback::Input::silence, EnginePlayback::Timing::asRender };
    saved.test.run ("transport.playStop");
    playback.play (1.0);
    saved.test.saveWithPluginStates();
    REQUIRE (readState (getInstance (song, saved.plugin).getLastState()).gain == doctest::Approx (0.5f).epsilon (0.02));

    crash (song, saved.plugin);
    deleteCurve (song, saved.gain);
    saved.play(); // the plan made without it
    reload (saved.test.context, saved.plugin);
    CHECK (phazite::getValueSetByHand (song, saved.gain) == doctest::Approx (0.3f));
    CHECK (getHeld (song, saved.plugin).gain == doctest::Approx (0.3f));
}

TEST_CASE ("A plug-in's state is asked for once nothing moves a parameter of it any more, which it has by hand again")
{
    // The state it gave last held the value its automation had moved it to, which nothing said had changed: a crash, or an
    // Auto Save, went on with that value.
    Untouched plain;
    auto& song = plain.getSong();
    plain.test.setTempo (120.0);
    phazite::addPoint (song, plain.gain, { phazite::BeatPosition::fromBeats (0.0), 0.2f });
    phazite::addPoint (song, plain.gain, { phazite::BeatPosition::fromBeats (4.0), 0.8f });
    EnginePlayback playback { EnginePlayback::Input::silence, EnginePlayback::Timing::asRender };
    plain.test.run ("transport.playStop");
    playback.play (1.0);
    auto& instance = getInstance (song, plain.plugin);
    waitForState (song, plain.plugin);
    instance.askState (phazite::SandboxedInstance::Ask::all); // as a save does, or anything else of it that changes
    REQUIRE (phazite::test::dispatchMessagesUntil ([&instance] { return instance.takeAskedState(); }));
    REQUIRE (readState (instance.getLastState()).gain == doctest::Approx (0.5f).epsilon (0.02));

    deleteCurve (song, plain.gain);
    playback.play (0.1);
    REQUIRE (getHeld (song, plain.plugin).gain == doctest::Approx (1.0f));
    waitForState (song, plain.plugin);
    CHECK (readState (instance.getLastState()).gain == doctest::Approx (1.0f));
}

TEST_CASE ("A plug-in stored in the turn it comes in keeps the values set by hand of its moved parameters")
{
    // A save that waited for other plug-ins' states goes on in the same turn as another plug-in comes in, before the plan is
    // made again with it: the values were read of what played in its place, which has none, and stored as 0.
    Saved saved;
    saved.test.reopen (false);
    auto& song = saved.getSong();
    saved.play();
    auto& plugins = phazite::getSession (saved.test.context)->getPlugins();
    REQUIRE (plugins.isLoading (saved.plugin));
    auto stored = false;
    plugins.whenLoaded (
        [&plugins, &stored]
        {
            plugins.storeAll();
            stored = true;
        });
    REQUIRE (phazite::test::dispatchMessagesUntil ([&stored] { return stored; }));
    CHECK (phazite::getValueSetByHand (song, saved.gain) == doctest::Approx (0.3f));
    CHECK (phazite::getValueSetByHand (song, saved.tone) == doctest::Approx (0.5f));

    // And as it comes back in another version, whose parameters are in other places than those of the one that played.
    const InstalledVersion installed (2);
    crash (song, saved.plugin);
    const auto done = beginReload (saved.test.context, saved.plugin);
    REQUIRE (plugins.isLoading (saved.plugin));
    stored = false;
    plugins.whenLoaded (
        [&plugins, &stored]
        {
            plugins.storeAll();
            stored = true;
        });
    REQUIRE (phazite::test::dispatchMessagesUntil ([&stored, done] { return stored && *done; }));
    CHECK (phazite::getValueSetByHand (song, saved.gain) == doctest::Approx (0.3f));
    CHECK (phazite::getValueSetByHand (song, saved.tone) == doctest::Approx (0.5f));
}

TEST_CASE ("A value set by hand on a plug-in that has crashed is the one it has once it is reloaded, and so is its Undo")
{
    // The value the plug-in's last state holds was taken for one it set itself: the song's, set or undone since, was
    // overwritten, outside the undo history.
    Untouched plain;
    auto& song = plain.getSong();
    phazite::test::setValueAsControl (song, plain.gain, 0.8f);
    waitForState (song, plain.plugin);

    crash (song, plain.plugin);
    phazite::test::setValueAsControl (song, plain.gain, 0.4f);
    reload (plain.test.context, plain.plugin);
    CHECK (phazite::getValueSetByHand (song, plain.gain) == doctest::Approx (0.4f));
    CHECK (getInstance (song, plain.plugin).getParameterValue (0) == doctest::Approx (0.4f));
    CHECK (getHeld (song, plain.plugin).gain == doctest::Approx (0.4f));
    CHECK (getHeld (song, plain.plugin).tone == doctest::Approx (0.5f));

    // Undone while it has crashed again.
    waitForState (song, plain.plugin);
    crash (song, plain.plugin);
    phazite::undo (song);
    REQUIRE (phazite::getValueSetByHand (song, plain.gain) == doctest::Approx (0.8f));
    reload (plain.test.context, plain.plugin);
    CHECK (phazite::getValueSetByHand (song, plain.gain) == doctest::Approx (0.8f));
    CHECK (getHeld (song, plain.plugin).gain == doctest::Approx (0.8f));

    // A preset loaded into it after a value set is what it has, the value in it too.
    waitForState (song, plain.plugin);
    crash (song, plain.plugin);
    phazite::test::setValueAsControl (song, plain.tone, 0.1f);
    juce::MemoryOutputStream preset;
    preset.writeFloat (0.6f);
    preset.writeFloat (0.9f);
    phazite::test::setPluginStateInStep (song, plain.plugin, preset.getMemoryBlock());
    reload (plain.test.context, plain.plugin);
    CHECK (getHeld (song, plain.plugin).gain == doctest::Approx (0.6f));
    CHECK (getHeld (song, plain.plugin).tone == doctest::Approx (0.9f));
}

TEST_CASE ("The values a plug-in comes back with after a crash write no automation, in Latch either")
{
    // The value it reloads with is the one its last state holds, told as a value it set itself, which began a pass for each
    // in Latch and in Write.
    Untouched plain;
    auto& song = plain.getSong();
    plain.test.setTempo (120.0);
    waitForState (song, plain.plugin);
    EnginePlayback playback { EnginePlayback::Input::silence, EnginePlayback::Timing::asRender };
    plain.test.run ("transport.playStop");
    playback.play (0.1);

    {
        // Set by hand as it plays, just before it crashes: its last state doesn't hold it (no time passes, so that it isn't
        // asked for its state meanwhile).
        const phazite::test::HeldClock clock;
        phazite::test::setValueAsControl (song, plain.gain, 0.4f);
        crash (song, plain.plugin);
    }

    REQUIRE (readState (getInstance (song, plain.plugin).getLastState()).gain == doctest::Approx (1.0f));
    phazite::setAutomationMode (song, plain.test.firstTrack, phazite::AutomationMode::latch);
    reload (plain.test.context, plain.plugin);
    CHECK (phazite::getValueSetByHand (song, plain.gain) == doctest::Approx (1.0f)); // as the plug-in has it
    REQUIRE (song.getAutomationPasses() != nullptr);
    CHECK_FALSE (song.getAutomationPasses()->isWriting (plain.gain));
    CHECK_FALSE (song.getAutomationPasses()->isPassUnderWay());
    playback.play (0.1);
    plain.test.run ("transport.playStop");
    phazite::test::dispatchPendingMessages();
    CHECK_FALSE (phazite::hasPoints (song, plain.gain));
}

TEST_CASE ("A program an Undo gives a plug-in that has crashed is the one it is on once it is reloaded")
{
    // It was given to nothing, and the program the plug-in reloaded on was stored over the song's at the next save.
    Untouched plain;
    auto& song = plain.getSong();
    plain.test.saveWithPluginStates(); // on its first program, Full

    {
        const phazite::UndoStep step (song, "Load Preset");
        phazite::setPluginProgramInStep (song, plain.plugin, 1); // Half
    }

    phazite::test::dispatchPendingMessages();
    waitForState (song, plain.plugin);
    REQUIRE (getInstance (song, plain.plugin).getProgram() == 1);
    crash (song, plain.plugin);
    phazite::undo (song);
    REQUIRE (phazite::getPluginProgram (song, plain.plugin) == std::optional (0));
    reload (plain.test.context, plain.plugin);
    CHECK (getInstance (song, plain.plugin).getProgram() == 0);
    plain.test.saveWithPluginStates();
    CHECK (phazite::getPluginProgram (song, plain.plugin) == std::optional (0));
}

TEST_CASE ("A plug-in's switch is a switch: on or off as Phazite's own are, with the plug-in's own texts, a lane that steps, "
           "a switch in the Devices view, and saved as any value")
{
    // The mono stand-in's Polarity: a switch, as its helper tells (host/TestPlugins.h), with texts of its own for its two
    // values. It was described as from 0 to 1 in one step, with nothing that said it is on or off, so the Devices view showed
    // a knob with two places.
    SandboxedPlugins sandboxed;
    phazite::test::TestSong song;
    const auto effect = song.addEffect (song.firstTrack, "PhaziteTestMono");
    const phazite::ParameterRef polarity { effect, "80" };
    auto handle = phazite::getParameter (song.context, polarity);
    REQUIRE (handle.isValid());

    // Through its handle: on or off, as Phazite's own switches say it, from off at first; its steps whole.
    const auto info = handle.getInfo();
    REQUIRE (info.has_value());
    CHECK (info->unit == phazite::devices::Unit::toggle);
    CHECK (juce::exactlyEqual (info->minimum, 0.0f));
    CHECK (juce::exactlyEqual (info->maximum, 1.0f));
    CHECK (juce::exactlyEqual (info->defaultValue, 0.0f));
    CHECK (juce::exactlyEqual (handle.getRange().interval, 1.0f));

    // Its lane steps between the two, as a lane of Phazite's own switch does.
    const auto travel = phazite::getControlTravel (*phazite::findSong (song.context), polarity);
    REQUIRE (travel.has_value());
    CHECK (juce::exactlyEqual (travel->step, 1.0f));

    // Its texts are the plug-in's own, as a lane, the inspector and a value typed show and read them, never Phazite's words.
    CHECK_FALSE (phazite::ui::getInfoForText (handle).has_value());

    for (const auto& [value, text] : { std::pair (0.0f, "Normal"), std::pair (1.0f, "Inverted") })
    {
        phazite::ui::formatParameterText (handle, phazite::ParameterKind::other, value);
        CHECK (phazite::test::dispatchMessagesUntil (
            [&handle, value = value, text = text]
            { return phazite::ui::formatParameterText (handle, phazite::ParameterKind::other, value) == juce::String (text); }));
    }

    // In the Devices view, a switch where its knob was, which says the plug-in's word for its value, and which a click
    // flips as one undo step; its word follows the value as the plug-in changes it itself.
    phazite::CommandRegistry registry;
    phazite::ui::CommandBridge commands { registry };
    phazite::ui::DevicesView view { commands, song.context };
    phazite::test::TestWindow window { view, 1600, 380 };
    view.showDevice (effect);
    REQUIRE (view.getShownBody() != nullptr);

    for (auto* knob : phazite::test::findAll<phazite::ui::Knob> (*view.getShownBody()))
        CHECK (knob->getTitle() != juce::String ("Polarity"));

    juce::Button* button = nullptr;

    for (auto* each : phazite::test::findAll<juce::Button> (*view.getShownBody()))
        if (each->getTitle() == juce::String ("Polarity"))
            button = each;

    REQUIRE (button != nullptr);
    CHECK (button->isShowing());
    CHECK_FALSE (button->getToggleState());

    const auto says = [button] (const char* word)
    {
        return phazite::test::dispatchMessagesUntil (
            [button, word]
            {
                juce::SharedResourcePointer<phazite::ui::DisplayTicker>()->tickNow();
                return button->getButtonText() == juce::String (word);
            });
    };

    CHECK (says ("Normal"));
    auto& s = *phazite::findSong (song.context);
    const auto steps = s.getHistory().getUndoNames().size();
    phazite::test::Mouse mouse (*button);
    mouse.click (button->getLocalBounds().getCentre());
    CHECK (juce::exactlyEqual (handle.getValue(), 1.0f));
    CHECK (button->getToggleState());
    CHECK (s.getHistory().getUndoNames().size() == steps + 1);
    CHECK (says ("Inverted"));

    // Saved as any value of a plug-in's, from 0 to 1, by its own ID.
    const auto element = phazite::test::copyDevice (s, effect);
    const auto value = element.getChildWithName (phazite::schema::VALUE);
    CHECK (value[phazite::schema::valueParameter].toString() == juce::String ("80"));
    CHECK (juce::exactlyEqual ((float) value[phazite::schema::valueSetByHand], 1.0f));

    // The plug-in sets it back itself, as its own window would (given a state that holds it, it tells the host).
    auto* instance = phazite::findPluginInstance (s, effect);
    REQUIRE (instance != nullptr);
    juce::MemoryBlock off;
    juce::MemoryOutputStream (off, false).writeFloat (0.0f);
    const auto given = instance->getRemote().askToSetState (off);
    CHECK (says ("Normal"));
    CHECK_FALSE (button->getToggleState());
}
