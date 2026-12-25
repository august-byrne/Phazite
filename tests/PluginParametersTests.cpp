// SPDX-License-Identifier: AGPL-3.0-or-later
// A plug-in's parameters through its updates: the song refers to each by the plug-in's own ID for it (a VST3's number),
// which an update keeps wherever it moves the parameter in the plug-in's list. A project saved with one version of the
// stand-in plug-in, opened with another; and a crashed plug-in reloaded, in the same version or in another one installed
// meanwhile: the values set by hand it keeps, whatever moved them, and what the song set of it while it was gone. And the
// values a state sets by hand (a preset's, its Undo's, a version's), of the parameters that automation and modulation move
// too, whether the plug-in runs, still loads or has crashed.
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
#include "model/base/internal/SongText.h"
#include "model/commands/CommandRegistry.h"
#include "model/commands/internal/Undo.h"
#include "model/devices/internal/Parameters.h"
#include "model/mixer/internal/Mixer.h"
#include "model/modulation/internal/Modulation.h"
#include "model/plugins/internal/DeviceStore.h"
#include "model/plugins/internal/LoadedPlugins.h"
#include "model/presets/PresetModel.h"
#include "model/project/internal/ProjectContext.h"
#include "player/playback/internal/PlaybackSession.h"
#include "player/plugins/ReloadedPlugins.h"
#include "player/plugins/internal/PluginInstances.h"
#include "sandbox/core/Protocol.h"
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

phazite::HostedPlugin& getInstance (const phazite::Song& song, phazite::DeviceID plugin)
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

// A parameter's automation, from 0.2 up to 0.8 over a bar.
void drawCurve (phazite::Song& song, const phazite::ParameterRef& parameter)
{
    const phazite::UndoStep step (song, "Draw Points");
    phazite::addPoint (song, parameter, { phazite::BeatPosition::fromBeats (0.0), 0.2f });
    phazite::addPoint (song, parameter, { phazite::BeatPosition::fromBeats (4.0), 0.8f });
}

// A state of the stand-in's that it takes as a VST3 does through JUCE's host: it tells each value that differs from the one
// it has, which is where automation and modulation moved it to, and does so with the states it gives from then on
// (host/TestPlugins.h). And the plug-in made to, as it is.
juce::MemoryBlock makeState (float gain, float tone)
{
    juce::MemoryOutputStream state;
    state.writeFloat (gain);
    state.writeFloat (tone);
    state.writeFloat (2.0f);
    return state.getMemoryBlock();
}

void tellStatesAsVst3 (const phazite::Song& song, phazite::DeviceID plugin)
{
    waitForState (song, plugin);
    const auto held = getHeld (song, plugin);
    auto& instance = getInstance (song, plugin);
    REQUIRE (instance.getRemote().setState (makeState (held.gain, held.tone), phazite::test::hangTimeout));

    // Phazite's own copy of its state, which a preset's Undo gives back, is from before: asked for again.
    instance.askState (phazite::HostedPlugin::Ask::all);
    REQUIRE (phazite::test::dispatchMessagesUntil ([&instance] { return instance.takeAskedState(); }));
}

// A preset of the plug-in's that sets these, in its file; on the program the plug-in is on, or on another.
juce::File savePreset (const phazite::test::TestSong& test, phazite::DeviceID plugin, float gain, float tone,
                       const juce::String& name = "Preset", std::optional<int> program = std::nullopt)
{
    namespace keys = phazite::schema::preset;
    const auto file = test.getSoundsFolder().getChildFile (name + phazite::presetExtension);
    REQUIRE (phazite::saveDevicePreset (test.context, plugin, file));
    const auto preset = juce::JSON::parse (file);
    auto* device = preset[keys::device].getDynamicObject();
    REQUIRE (device != nullptr);
    device->setProperty (keys::state, phazite::writeBytes (makeState (gain, tone)));

    if (program.has_value())
        device->setProperty (keys::program, *program);

    REQUIRE (file.replaceWithText (juce::JSON::toString (preset)));
    return file;
}

// Its Gain and Tone as set by hand: in the song, and as Phazite has them of the plug-in, the same; and whether they come to
// be these, once the plug-in has told what a state it was given set.
Held getByHand (const phazite::Song& song, phazite::DeviceID plugin)
{
    const auto& instance = getInstance (song, plugin);
    const Held held { phazite::getValueSetByHand (song, { plugin, TestPlugin::gainID }),
                      phazite::getValueSetByHand (song, { plugin, TestPlugin::toneID }) };
    CHECK (instance.getParameterValue (instance.findParameter (TestPlugin::gainID)) == doctest::Approx (held.gain));
    CHECK (instance.getParameterValue (instance.findParameter (TestPlugin::toneID)) == doctest::Approx (held.tone));
    return held;
}

bool comeToBeSetTo (const phazite::Song& song, phazite::DeviceID plugin, float gain, float tone)
{
    return phazite::test::dispatchMessagesUntil (
        [&]
        {
            return juce::approximatelyEqual (phazite::getValueSetByHand (song, { plugin, TestPlugin::gainID }), gain)
                   && juce::approximatelyEqual (phazite::getValueSetByHand (song, { plugin, TestPlugin::toneID }), tone);
        });
}

// Set to these now, and still once the plug-in has told what it has to tell: it is asked for its state once it is quiet.
void checkStaySetTo (const phazite::Song& song, phazite::DeviceID plugin, float gain, float tone)
{
    for (auto i = 0; i < 2; ++i)
    {
        const auto held = getByHand (song, plugin);
        CHECK (held.gain == doctest::Approx (gain));
        CHECK (held.tone == doctest::Approx (tone));
        waitForState (song, plugin);
    }
}

// The song with what moves the plug-in's Gain and Tone, played for a second and saved, as an Auto Save does as it plays: the
// state the plug-in gave has both where they were moved to, and the song holds the values set by hand, 0.3 and 0.5.
struct Played : Saved
{
    Played()
    {
        test.setTempo (120.0);
        tellStatesAsVst3 (getSong(), plugin);
        test.run ("transport.playStop");
        playback.play (1.0);
        test.saveWithPluginStates();
        const auto moved = readState (getInstance (getSong(), plugin).getLastState());
        REQUIRE (moved.gain == doctest::Approx (0.5f).epsilon (0.02));
        checkStaySetTo (getSong(), plugin, 0.3f, 0.5f);
    }

    EnginePlayback playback { EnginePlayback::Input::silence, EnginePlayback::Timing::asRender };
};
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
    instance.askState (phazite::HostedPlugin::Ask::all); // as a save does, or anything else of it that changes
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

TEST_CASE ("A preset sets by hand what automation and modulation move of its plug-in too, its Undo gives back what was set "
           "before, and its Redo the preset's")
{
    // Its Undo gave the plug-in the state before, which has them where they were moved to, and what it told of it was taken for
    // what is set by hand.
    Played played;
    auto& song = played.getSong();
    const auto preset = savePreset (played.test, played.plugin, 0.6f, 0.9f);
    REQUIRE (phazite::loadPresetInto (played.test.context, played.plugin, preset));
    REQUIRE (comeToBeSetTo (song, played.plugin, 0.6f, 0.9f));
    checkStaySetTo (song, played.plugin, 0.6f, 0.9f);

    phazite::undo (song);
    checkStaySetTo (song, played.plugin, 0.3f, 0.5f);

    phazite::redo (song);
    REQUIRE (comeToBeSetTo (song, played.plugin, 0.6f, 0.9f));

    // Moved no more, it plays them.
    deleteCurve (song, played.gain);
    played.playback.play (0.1);
    CHECK (getHeld (song, played.plugin).gain == doctest::Approx (0.6f));
    checkStaySetTo (song, played.plugin, 0.6f, 0.9f);
}

TEST_CASE ("A preset sets by hand a value that automation has its plug-in at already")
{
    // JUCE's VST3 host tells no value of a state that the plug-in has already, as a switch often does that automation turned on.
    Untouched plain;
    auto& song = plain.getSong();
    plain.test.setTempo (120.0);
    tellStatesAsVst3 (song, plain.plugin);
    const auto preset = savePreset (plain.test, plain.plugin, 0.75f, 0.9f);
    phazite::addPoint (song, plain.gain, { phazite::BeatPosition::fromBeats (0.0), 0.75f });
    phazite::addPoint (song, plain.gain, { phazite::BeatPosition::fromBeats (4.0), 0.75f });
    EnginePlayback playback { EnginePlayback::Input::silence, EnginePlayback::Timing::asRender };
    plain.test.run ("transport.playStop");
    playback.play (0.5);
    REQUIRE (juce::exactlyEqual (getHeld (song, plain.plugin).gain, 0.75f));
    REQUIRE (getByHand (song, plain.plugin).gain == doctest::Approx (1.0f));

    REQUIRE (phazite::loadPresetInto (plain.test.context, plain.plugin, preset));
    REQUIRE (comeToBeSetTo (song, plain.plugin, 0.75f, 0.9f));
    deleteCurve (song, plain.gain);
    playback.play (0.1);
    CHECK (getHeld (song, plain.plugin).gain == doctest::Approx (0.75f));
}

TEST_CASE ("A project saved as soon as a preset is loaded into a plug-in opens with the preset's values")
{
    // The save has the plug-in's state, with the preset's, and wrote over it the values set by hand before, as the plug-in
    // hadn't told the preset's yet.
    Played played;
    const auto preset = savePreset (played.test, played.plugin, 0.6f, 0.9f);
    REQUIRE (phazite::loadPresetInto (played.test.context, played.plugin, preset));
    played.test.saveWithPluginStates();
    REQUIRE (played.test.reopenAs (phazite::test::TestSong::Reopening::withoutSaving));
    REQUIRE (phazite::test::dispatchMessagesUntil (
        [&played] { return phazite::getPluginStatus (played.getSong(), played.plugin) == phazite::PluginInstances::Status::playing; }));
    REQUIRE (comeToBeSetTo (played.getSong(), played.plugin, 0.6f, 0.9f));
}

TEST_CASE ("A preset loaded into a plug-in that has crashed sets by hand what automation and modulation move of it too, once it is "
           "reloaded, and its Undo gives back what was set before")
{
    // What was set by hand before stayed over the preset.
    Played played;
    auto& song = played.getSong();
    const auto preset = savePreset (played.test, played.plugin, 0.6f, 0.9f);
    crash (song, played.plugin);
    REQUIRE (phazite::loadPresetInto (played.test.context, played.plugin, preset));
    reload (played.test.context, played.plugin);
    REQUIRE (comeToBeSetTo (song, played.plugin, 0.6f, 0.9f));
    checkStaySetTo (song, played.plugin, 0.6f, 0.9f);

    // Undone while it has crashed again.
    crash (song, played.plugin);
    phazite::undo (song);
    reload (played.test.context, played.plugin);
    checkStaySetTo (song, played.plugin, 0.3f, 0.5f);
    deleteCurve (song, played.gain);
    played.playback.play (0.1);
    CHECK (getHeld (song, played.plugin).gain == doctest::Approx (0.3f));
}

TEST_CASE ("A parameter whose automation goes after a preset is loaded into its crashed plug-in comes back at the preset's value")
{
    Played played;
    auto& song = played.getSong();
    const auto preset = savePreset (played.test, played.plugin, 0.6f, 0.9f);
    crash (song, played.plugin);
    REQUIRE (phazite::loadPresetInto (played.test.context, played.plugin, preset));
    deleteCurve (song, played.gain);
    played.play(); // the plan made without it
    reload (played.test.context, played.plugin);
    REQUIRE (comeToBeSetTo (song, played.plugin, 0.6f, 0.9f));
    CHECK (getHeld (song, played.plugin).gain == doctest::Approx (0.6f));
}

TEST_CASE ("A project saved with a preset loaded into its crashed plug-in opens with the preset's values")
{
    Played played;
    const auto preset = savePreset (played.test, played.plugin, 0.6f, 0.9f);
    crash (played.getSong(), played.plugin);
    REQUIRE (phazite::loadPresetInto (played.test.context, played.plugin, preset));
    played.test.reopen();
    REQUIRE (comeToBeSetTo (played.getSong(), played.plugin, 0.6f, 0.9f));
}

TEST_CASE ("A preset loaded into a plug-in that still loads sets its values by hand over those its project holds")
{
    Played played;
    const auto preset = savePreset (played.test, played.plugin, 0.6f, 0.9f);
    played.test.reopen (false);
    auto& song = played.getSong();
    REQUIRE (phazite::getPluginStatus (song, played.plugin) == phazite::PluginInstances::Status::loading);
    REQUIRE (phazite::loadPresetInto (played.test.context, played.plugin, preset));
    const auto loaded = [&] { return phazite::getPluginStatus (song, played.plugin) == phazite::PluginInstances::Status::playing; };
    REQUIRE (phazite::test::dispatchMessagesUntil (loaded));
    REQUIRE (comeToBeSetTo (song, played.plugin, 0.6f, 0.9f));
    checkStaySetTo (song, played.plugin, 0.6f, 0.9f);

    phazite::undo (song);
    checkStaySetTo (song, played.plugin, 0.3f, 0.5f);
}

TEST_CASE ("A value set by hand right after a preset stays over the preset's, in the song and in the plug-in")
{
    // The plug-in told the preset's after it was given the value, which was taken for a value it set itself.
    Untouched plain;
    auto& song = plain.getSong();
    tellStatesAsVst3 (song, plain.plugin);
    const auto preset = savePreset (plain.test, plain.plugin, 0.6f, 0.9f);
    REQUIRE (phazite::loadPresetInto (plain.test.context, plain.plugin, preset));
    phazite::test::setValueAsControl (song, plain.gain, 0.3f);
    REQUIRE (comeToBeSetTo (song, plain.plugin, 0.3f, 0.9f)); // its Tone, as the plug-in told it
    checkStaySetTo (song, plain.plugin, 0.3f, 0.9f);
    CHECK (getHeld (song, plain.plugin).gain == doctest::Approx (0.3f));
}

TEST_CASE ("A preset loaded again sets its values over those set by hand since, and its Undo gives them back")
{
    Untouched plain;
    auto& song = plain.getSong();
    tellStatesAsVst3 (song, plain.plugin);
    const auto preset = savePreset (plain.test, plain.plugin, 0.6f, 0.9f);
    REQUIRE (phazite::loadPresetInto (plain.test.context, plain.plugin, preset));
    REQUIRE (comeToBeSetTo (song, plain.plugin, 0.6f, 0.9f));
    phazite::test::setValueAsControl (song, plain.gain, 0.2f);

    REQUIRE (phazite::loadPresetInto (plain.test.context, plain.plugin, preset));
    REQUIRE (comeToBeSetTo (song, plain.plugin, 0.6f, 0.9f));
    CHECK (getHeld (song, plain.plugin).gain == doctest::Approx (0.6f));

    phazite::undo (song);
    checkStaySetTo (song, plain.plugin, 0.2f, 0.9f);
    CHECK (getHeld (song, plain.plugin).gain == doctest::Approx (0.2f));

    phazite::redo (song);
    REQUIRE (comeToBeSetTo (song, plain.plugin, 0.6f, 0.9f));
    CHECK (getHeld (song, plain.plugin).gain == doctest::Approx (0.6f));
}

TEST_CASE ("The Undo of a preset gives back the values from before it, whatever a save stored of them since")
{
    // A save stores beside the plug-in's settings, outside the undo history, the value set by hand of a parameter that
    // automation moves: the preset's, which stayed over the settings that its Undo gave back.
    for (const auto hasCrashed : { false, true })
    {
        INFO ("Crashed as it is undone: ", hasCrashed);
        Untouched plain;
        auto& song = plain.getSong();
        plain.test.setTempo (120.0);
        tellStatesAsVst3 (song, plain.plugin);
        REQUIRE (phazite::loadPresetInto (plain.test.context, plain.plugin, savePreset (plain.test, plain.plugin, 0.6f, 0.9f)));
        REQUIRE (comeToBeSetTo (song, plain.plugin, 0.6f, 0.9f));

        drawCurve (song, plain.gain);
        EnginePlayback playback { EnginePlayback::Input::silence, EnginePlayback::Timing::asRender };
        plain.test.run ("transport.playStop");
        playback.play (1.0);
        plain.test.saveWithPluginStates();
        const auto findStored = [&] { return phazite::findPluginValue (song, plain.plugin, TestPlugin::gainID); };
        REQUIRE (findStored().value_or (-1.0f) == doctest::Approx (0.6f));

        if (hasCrashed)
            crash (song, plain.plugin);

        phazite::undo (song); // the curve
        phazite::undo (song); // the preset
        REQUIRE_FALSE (findStored().has_value());

        if (hasCrashed)
            reload (plain.test.context, plain.plugin);

        playback.play (0.1); // the plan made without the curve
        REQUIRE (comeToBeSetTo (song, plain.plugin, 1.0f, 0.5f));
        checkStaySetTo (song, plain.plugin, 1.0f, 0.5f);
        CHECK (getHeld (song, plain.plugin).gain == doctest::Approx (1.0f));

        phazite::redo (song);
        phazite::redo (song);
        playback.play (0.1);
        REQUIRE (comeToBeSetTo (song, plain.plugin, 0.6f, 0.9f));
        checkStaySetTo (song, plain.plugin, 0.6f, 0.9f);
    }
}

TEST_CASE ("The Undo of a preset loaded right after another gives back the other's values, saved meanwhile or not")
{
    // The second was loaded before the plug-in had told what the first set of a parameter that automation moves, so that its
    // step held no value of it: what a save stored of it after the second stayed over the first's settings.
    Untouched plain;
    auto& song = plain.getSong();
    plain.test.setTempo (120.0);
    tellStatesAsVst3 (song, plain.plugin);
    const auto first = savePreset (plain.test, plain.plugin, 0.6f, 0.9f, "First");
    const auto second = savePreset (plain.test, plain.plugin, 0.2f, 0.1f, "Second");
    drawCurve (song, plain.gain);
    EnginePlayback playback { EnginePlayback::Input::silence, EnginePlayback::Timing::asRender };
    plain.test.run ("transport.playStop");
    playback.play (0.5);

    REQUIRE (phazite::loadPresetInto (plain.test.context, plain.plugin, first));
    REQUIRE (phazite::loadPresetInto (plain.test.context, plain.plugin, second));
    REQUIRE (comeToBeSetTo (song, plain.plugin, 0.2f, 0.1f));
    plain.test.saveWithPluginStates();
    const auto findStored = [&] { return phazite::findPluginValue (song, plain.plugin, TestPlugin::gainID); };
    REQUIRE (findStored().value_or (-1.0f) == doctest::Approx (0.2f));

    phazite::undo (song);
    REQUIRE_FALSE (findStored().has_value());
    REQUIRE (comeToBeSetTo (song, plain.plugin, 0.6f, 0.9f));
    checkStaySetTo (song, plain.plugin, 0.6f, 0.9f);

    phazite::undo (song);
    REQUIRE (comeToBeSetTo (song, plain.plugin, 1.0f, 0.5f));
    checkStaySetTo (song, plain.plugin, 1.0f, 0.5f);
}

TEST_CASE ("A preset is given to its plug-in once, its program with its settings, and so are its Undo and its Redo")
{
    // Its program and its settings were two changes of the song's, each of which gave the plug-in both, and it was given them
    // once more after them.
    Untouched plain;
    auto& song = plain.getSong();
    tellStatesAsVst3 (song, plain.plugin);
    const auto preset = savePreset (plain.test, plain.plugin, 0.6f, 0.9f, "Half", 1);
    auto& instance = getInstance (song, plain.plugin);
    auto given = instance.getRemote().countGiven();
    auto isOn = instance.getProgram();
    REQUIRE (isOn == 0);

    // Its settings, and its program before them where it is on another.
    const auto checkGivenOnce = [&] (int program, float gain, float tone)
    {
        phazite::test::dispatchPendingMessages();
        given += std::exchange (isOn, program) != program ? 2 : 1;
        CHECK (instance.getRemote().countGiven() == given);
        REQUIRE (comeToBeSetTo (song, plain.plugin, gain, tone));
        CHECK (instance.getProgram() == program);
        checkStaySetTo (song, plain.plugin, gain, tone);
    };

    REQUIRE (phazite::loadPresetInto (plain.test.context, plain.plugin, preset));
    checkGivenOnce (1, 0.6f, 0.9f);
    phazite::undo (song);
    checkGivenOnce (0, 1.0f, 0.5f);
    phazite::redo (song);
    checkGivenOnce (1, 0.6f, 0.9f);

    // The song holds it already: given all the same.
    REQUIRE (phazite::loadPresetInto (plain.test.context, plain.plugin, preset));
    checkGivenOnce (1, 0.6f, 0.9f);
}

TEST_CASE ("Settings of a plug-in that come in the step that takes a parameter's automation away leave it at the value they set")
{
    // As a version without the automation does, made the song's. The plug-in was given the value set by hand before.
    Played played;
    auto& song = played.getSong();

    {
        const phazite::UndoStep step (song, "Go Back");
        phazite::test::setPluginStateInStep (song, played.plugin, makeState (0.6f, 0.9f));
        phazite::deletePoints (song, played.gain, { 0, 1 });
    }

    played.playback.play (0.1); // the plan made without it
    REQUIRE (comeToBeSetTo (song, played.plugin, 0.6f, 0.9f));
    checkStaySetTo (song, played.plugin, 0.6f, 0.9f);
    CHECK (getHeld (song, played.plugin).gain == doctest::Approx (0.6f));

    phazite::undo (song);
    checkStaySetTo (song, played.plugin, 0.3f, 0.5f);
}

TEST_CASE ("What a version holds of a plug-in, made the song's, gives it the values the version sets by hand")
{
    Played played;
    auto& song = played.getSong();
    const auto version = phazite::getStoreOf (song, played.plugin);
    REQUIRE (phazite::loadPresetInto (played.test.context, played.plugin, savePreset (played.test, played.plugin, 0.6f, 0.9f)));
    REQUIRE (comeToBeSetTo (song, played.plugin, 0.6f, 0.9f));

    {
        const phazite::UndoStep step (song, "Go Back");
        REQUIRE (phazite::setStoreEntries (song, played.plugin, version));
    }

    checkStaySetTo (song, played.plugin, 0.3f, 0.5f);
    phazite::undo (song);
    REQUIRE (comeToBeSetTo (song, played.plugin, 0.6f, 0.9f));
}

TEST_CASE ("The Undo of a preset or a version gives a plug-in its settings from before, not what it held as the song first set a "
           "value")
{
    // What it held then is kept for that value's Undo alone. Its own window had set the parameter since, and the Undo of a
    // later preset or version gave it the old one over its settings.
    Untouched plain;
    auto& song = plain.getSong();
    tellStatesAsVst3 (song, plain.plugin);
    phazite::test::setValueAsControl (song, plain.gain, 0.3f);
    plain.test.saveWithPluginStates();
    const auto version = phazite::getStoreOf (song, plain.plugin);
    phazite::undo (song);
    REQUIRE (comeToBeSetTo (song, plain.plugin, 1.0f, 0.5f)); // as it held it
    TestPlugin::setGain (song, plain.plugin, 0.5f);           // in its own window
    tellStatesAsVst3 (song, plain.plugin);
    plain.test.saveWithPluginStates();
    checkStaySetTo (song, plain.plugin, 0.5f, 0.5f);

    SUBCASE ("A preset, and after it another value set by hand and taken back")
    {
        REQUIRE (phazite::loadPresetInto (plain.test.context, plain.plugin, savePreset (plain.test, plain.plugin, 0.6f, 0.9f)));
        REQUIRE (comeToBeSetTo (song, plain.plugin, 0.6f, 0.9f));
        phazite::test::setValueAsControl (song, plain.gain, 0.2f);
        phazite::undo (song);
        REQUIRE (comeToBeSetTo (song, plain.plugin, 0.6f, 0.9f));
    }

    SUBCASE ("A version")
    {
        const phazite::UndoStep step (song, "Go Back");
        REQUIRE (phazite::setStoreEntries (song, plain.plugin, version));
        REQUIRE (comeToBeSetTo (song, plain.plugin, 0.3f, 0.5f));
    }

    phazite::undo (song);
    REQUIRE (comeToBeSetTo (song, plain.plugin, 0.5f, 0.5f));
    checkStaySetTo (song, plain.plugin, 0.5f, 0.5f);
    CHECK (getHeld (song, plain.plugin).gain == doctest::Approx (0.5f));
}

TEST_CASE ("A preset loaded into a plug-in begins no automation of the values it sets, in Latch either, nor does its Undo")
{
    // The plug-in tells them a moment later, each as if it had set it itself, which began a pass for each in Latch and in
    // Write.
    Untouched plain;
    auto& song = plain.getSong();
    plain.test.setTempo (120.0);
    tellStatesAsVst3 (song, plain.plugin);
    const auto preset = savePreset (plain.test, plain.plugin, 0.6f, 0.9f);
    EnginePlayback playback { EnginePlayback::Input::silence, EnginePlayback::Timing::asRender };
    plain.test.run ("transport.playStop");
    playback.play (0.1);
    phazite::setAutomationMode (song, plain.test.firstTrack, phazite::AutomationMode::latch);
    REQUIRE (song.getAutomationPasses() != nullptr);

    REQUIRE (phazite::loadPresetInto (plain.test.context, plain.plugin, preset));
    REQUIRE (comeToBeSetTo (song, plain.plugin, 0.6f, 0.9f));
    CHECK_FALSE (song.getAutomationPasses()->isPassUnderWay());
    playback.play (0.1);

    phazite::undo (song);
    REQUIRE (comeToBeSetTo (song, plain.plugin, 1.0f, 0.5f));
    CHECK_FALSE (song.getAutomationPasses()->isPassUnderWay());
    playback.play (0.1);
    plain.test.run ("transport.playStop");
    phazite::test::dispatchPendingMessages();
    CHECK_FALSE (phazite::hasPoints (song, plain.gain));
    CHECK_FALSE (phazite::hasPoints (song, plain.tone));
}

TEST_CASE ("What a plug-in told of a parameter before its helper had the value set by hand isn't taken for a value it set since")
{
    Untouched plain;
    auto& song = plain.getSong();
    auto& instance = getInstance (song, plain.plugin);
    auto& remote = instance.getRemote();
    const auto tell = [&] (double value, std::int64_t after)
    {
        namespace sandbox = phazite::sandbox;
        const auto gain = (std::int32_t) instance.findParameter (TestPlugin::gainID);
        const auto notice =
            sandbox::readHelperNotice (sandbox::encode (sandbox::messages::ParameterChanged { remote.getID(), gain, value, after, false }));
        REQUIRE (notice.has_value());
        remote.handleNotice (*notice);
        phazite::test::dispatchPendingMessages();
    };

    const auto before = remote.countGiven();
    phazite::test::setValueAsControl (song, plain.gain, 0.3f);
    tell (0.8, before);
    CHECK (getByHand (song, plain.plugin).gain == doctest::Approx (0.3f));
    tell (0.8, remote.countGiven());
    CHECK (getByHand (song, plain.plugin).gain == doctest::Approx (0.8f));
}

TEST_CASE ("What a plug-in told of a parameter just before the song's program set it isn't taken for a value it set since")
{
    // Where both waited for one turn of the message loop, the program's value was taken in first and the plug-in's own over it.
    namespace messages = phazite::sandbox::messages;
    Untouched plain;
    auto& song = plain.getSong();
    auto& instance = getInstance (song, plain.plugin);
    auto& remote = instance.getRemote();
    const auto gain = (std::int32_t) instance.findParameter (TestPlugin::gainID);

    const auto tell = [&remote] (const auto& message)
    {
        const auto notice = phazite::sandbox::readHelperNotice (phazite::sandbox::encode (message));
        REQUIRE (notice.has_value());
        remote.handleNotice (*notice);
    };

    const auto tellOwn = [&] (double value)
    { tell (messages::ParameterChanged { remote.getID(), gain, value, remote.countGiven(), false }); };
    const auto tellProgram = [&] (double value)
    { tell (messages::ProgramPlayed { remote.getID(), 1, { { gain, value } }, remote.countGiven() }); };

    tellOwn (0.8);
    tellProgram (0.5);
    phazite::test::dispatchPendingMessages();
    CHECK (getByHand (song, plain.plugin).gain == doctest::Approx (0.5f));

    // One it told after the program is its own; and of two programs with one between them, the last program's.
    tellOwn (0.7);
    tellProgram (0.4);
    tellOwn (0.8);
    phazite::test::dispatchPendingMessages();
    CHECK (getByHand (song, plain.plugin).gain == doctest::Approx (0.8f));

    tellProgram (0.3);
    tellOwn (0.7);
    tellProgram (0.6);
    phazite::test::dispatchPendingMessages();
    CHECK (getByHand (song, plain.plugin).gain == doctest::Approx (0.6f));
}

TEST_CASE ("A value set by hand stays over what a program of the song's set before the plug-in's helper had it")
{
    // The helper sets the program, and tells of it, up to a thirtieth of a second after the song has played it: Phazite's copy
    // took the program's value over one set meanwhile, which the plug-in kept, and the next save stored it.
    namespace messages = phazite::sandbox::messages;
    Untouched plain;
    auto& song = plain.getSong();
    auto& instance = getInstance (song, plain.plugin);
    auto& remote = instance.getRemote();
    const auto gain = (std::int32_t) instance.findParameter (TestPlugin::gainID);

    const auto tellProgram = [&] (double value, std::int64_t after)
    {
        const auto notice = phazite::sandbox::readHelperNotice (
            phazite::sandbox::encode (messages::ProgramPlayed { remote.getID(), 1, { { gain, value } }, after }));
        REQUIRE (notice.has_value());
        remote.handleNotice (*notice);
        phazite::test::dispatchPendingMessages();
    };

    const auto before = remote.countGiven();
    phazite::test::setValueAsControl (song, plain.gain, 0.3f);
    tellProgram (0.8, before);
    CHECK (getByHand (song, plain.plugin).gain == doctest::Approx (0.3f));
    CHECK (instance.getProgram() == 1);
    plain.test.saveWithPluginStates();
    CHECK (phazite::findPluginValue (song, plain.plugin, TestPlugin::gainID).value_or (-1.0f) == doctest::Approx (0.3f));

    // One told since is taken; the song has it from its next save (known bug 301).
    tellProgram (0.8, remote.countGiven());
    CHECK (instance.getParameterValue (gain) == doctest::Approx (0.8f));
    plain.test.saveWithPluginStates();
    CHECK (phazite::findPluginValue (song, plain.plugin, TestPlugin::gainID).value_or (-1.0f) == doctest::Approx (0.8f));
}

TEST_CASE ("A program given to a plug-in stays its program over one its helper told before it had it")
{
    // The helper tells no more of a program that Phazite chose, so that Phazite's copy stayed on the older one, and the next
    // save stored it.
    namespace messages = phazite::sandbox::messages;
    Untouched plain;
    auto& song = plain.getSong();
    auto& instance = getInstance (song, plain.plugin);
    auto& remote = instance.getRemote();
    const auto gain = (std::int32_t) instance.findParameter (TestPlugin::gainID);

    const auto tell = [&remote] (const auto& message)
    {
        const auto notice = phazite::sandbox::readHelperNotice (phazite::sandbox::encode (message));
        REQUIRE (notice.has_value());
        remote.handleNotice (*notice);
        phazite::test::dispatchPendingMessages();
    };

    const auto before = remote.countGiven();
    REQUIRE (instance.getProgram() == 0);
    instance.setProgram (1);
    REQUIRE (comeToBeSetTo (song, plain.plugin, 0.5f, 0.5f)); // all it tells of it told
    waitForState (song, plain.plugin);

    SUBCASE ("One of its own window's")
    {
        const auto changes = instance.countStateChanges();
        tell (messages::StateChanged { remote.getID(), 0, before, false });
        CHECK (instance.getProgram() == 1);
        CHECK (instance.countStateChanges() == changes + 1); // what else changed of it did
        tell (messages::StateChanged { remote.getID(), 0, remote.countGiven(), false });
        CHECK (instance.getProgram() == 0);
    }

    SUBCASE ("One the song's MIDI set, whose values are taken all the same: the plug-in tells only those the later one changed")
    {
        tell (messages::ProgramPlayed { remote.getID(), 0, { { gain, 0.7 } }, before });
        CHECK (instance.getProgram() == 1);
        CHECK (getByHand (song, plain.plugin).gain == doctest::Approx (0.7f));
        tell (messages::ProgramPlayed { remote.getID(), 0, {}, remote.countGiven() });
        CHECK (instance.getProgram() == 0);
    }
}

TEST_CASE ("A plug-in strays from the song by what it changes itself, not by what it tells of a state, a program or a value given to it")
{
    // Back to Now, and a version opened from another, give it its settings again where it has (PluginInstances::endGivingOnce()).
    namespace messages = phazite::sandbox::messages;
    Untouched plain;
    auto& song = plain.getSong();
    auto& instance = getInstance (song, plain.plugin);
    const auto hasStrayed = [&] { return getInstance (song, plain.plugin).getStrayed().byItself; };
    waitForState (song, plain.plugin);
    REQUIRE_FALSE (hasStrayed());

    SUBCASE ("In its helper")
    {
        // A state whose values it tells, and that its settings changed; a program that sets its Gain; and a value set by hand.
        auto state = makeState (0.6f, 0.9f);
        juce::MemoryOutputStream (state, true).writeFloat (2.0f);
        instance.setState (state);
        REQUIRE (comeToBeSetTo (song, plain.plugin, 0.6f, 0.9f));
        instance.setProgram (1);
        REQUIRE (comeToBeSetTo (song, plain.plugin, 0.5f, 0.9f));
        phazite::test::setValueAsControl (song, plain.gain, 0.3f);
        waitForState (song, plain.plugin);
        CHECK_FALSE (hasStrayed());

        TestPlugin::setGain (song, plain.plugin, 0.8f); // in its own window
        CHECK (hasStrayed());
        instance.keepAsSong();
        CHECK_FALSE (hasStrayed());
    }

    SUBCASE ("By what its helper tells")
    {
        auto& remote = instance.getRemote();
        const auto gain = (std::int32_t) instance.findParameter (TestPlugin::gainID);
        const auto tell = [&remote] (const auto& message)
        {
            const auto notice = phazite::sandbox::readHelperNotice (phazite::sandbox::encode (message));
            REQUIRE (notice.has_value());
            remote.handleNotice (*notice);
            phazite::test::dispatchPendingMessages();
        };
        const auto tellValue = [&] (double value, std::int64_t after, bool isGiven)
        { tell (messages::ParameterChanged { remote.getID(), gain, value, after, isGiven }); };
        const auto tellSettings = [&] (std::int64_t after, bool isGiven)
        { tell (messages::StateChanged { remote.getID(), 0, after, isGiven }); };

        tellValue (0.8, remote.countGiven(), true);
        tellSettings (remote.countGiven(), true);
        CHECK_FALSE (hasStrayed());
        tellValue (0.7, remote.countGiven(), false);
        CHECK (hasStrayed());
        instance.keepAsSong();
        tellSettings (remote.countGiven(), false);
        CHECK (hasStrayed());
        instance.keepAsSong();

        // What it told before it had the state given to it last went with that.
        const auto before = remote.countGiven();
        instance.setState (makeState (0.6f, 0.9f));
        tellValue (0.2, before, false);
        tellSettings (before, false);
        CHECK_FALSE (hasStrayed());
    }

    SUBCASE ("Through a crash and its reload, in the same version of it and in another")
    {
        const auto comeBack = [&]
        {
            crash (song, plain.plugin);
            reload (plain.test.context, plain.plugin);
        };

        comeBack();
        CHECK_FALSE (hasStrayed());
        TestPlugin::setGain (song, plain.plugin, 0.8f);
        comeBack();
        CHECK (hasStrayed());
        const InstalledVersion installed (2);
        comeBack();
        CHECK (hasStrayed());
    }

    SUBCASE ("And by the program changes it was sent, counted apart")
    {
        instance.noteProgramsSent (1);
        CHECK_FALSE (hasStrayed());
        CHECK (instance.getStrayed().byPrograms);
        instance.keepAsSong (false);
        CHECK (instance.getStrayed().byPrograms);
        instance.keepAsSong();
        CHECK_FALSE (instance.getStrayed().byPrograms);
    }
}

TEST_CASE (
    "A save names a plug-in whose settings it has older where it gave none in time, or crashed first, not one turned since it gave them")
{
    // Turned between its answer and the look at it, it was said not to have given its settings, or to have crashed.
    Untouched plain;
    auto& song = plain.getSong();
    auto& instance = getInstance (song, plain.plugin);
    waitForState (song, plain.plugin);

    instance.askState (phazite::HostedPlugin::Ask::all);
    phazite::test::setValueAsControl (song, plain.gain, 0.3f);
    REQUIRE (instance.takeAskedState (juce::Time::getMillisecondCounterHiRes() + phazite::test::hangTimeout));
    REQUIRE (instance.isStateOlder());
    CHECK (phazite::getPluginsWithOlderStates (song).isEmpty());

    crash (song, plain.plugin);
    CHECK (phazite::getPluginsWithOlderStates (song) == juce::StringArray ("Test Effect"));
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
        phazite::test::setPluginProgramInStep (song, plain.plugin, 1); // Half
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
