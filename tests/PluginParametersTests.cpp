// SPDX-License-Identifier: AGPL-3.0-or-later
// A plug-in's parameters through its updates: the song refers to each by the plug-in's own ID for it (a VST3's number),
// which an update keeps wherever it moves the parameter in the plug-in's list. A project saved with one version of the
// stand-in plug-in, opened with another.
#include "SandboxedPlugins.h"
#include "TestDeviceValues.h"
#include "TestHelpers.h"
#include "TestPlugin.h"
#include "TestSong.h"
#include "UiTestHelpers.h"
#include "model/automation/AutomationModel.h"
#include "model/automation/internal/Automation.h"
#include "model/base/internal/Schema.h"
#include "model/commands/CommandRegistry.h"
#include "model/devices/internal/Parameters.h"
#include "model/mixer/internal/Mixer.h"
#include "model/modulation/internal/Modulation.h"
#include "model/project/internal/ProjectContext.h"
#include "player/playback/internal/PlaybackSession.h"
#include "player/plugins/internal/PluginInstances.h"
#include "ui/components/Controls.h"
#include "ui/components/DisplayTicker.h"
#include "ui/components/ParameterText.h"
#include "ui/input/CommandBridge.h"
#include "ui/mixer/DevicesView.h"

#include <algorithm>
#include <utility>

namespace
{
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
