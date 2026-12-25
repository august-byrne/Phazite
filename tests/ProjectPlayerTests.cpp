// SPDX-License-Identifier: AGPL-3.0-or-later
// What plays the song open in a project context, as the context holds it (src/model/project/internal/ProjectPlayer.h): when a
// player is given a song and lets go of it, and what the context does with what a player tells it, with a stand-in for the
// player; and the engine context's own (src/model/project/internal/ContextPlayer.h).
#include "TestDeviceValues.h"
#include "TestEngine.h"
#include "TestHelpers.h"
#include "devices/synth/Synth.h"
#include "model/arrangement/internal/Tracks.h"
#include "model/base/ParameterRef.h"
#include "model/base/PluginIdentity.h"
#include "model/base/Song.h"
#include "model/devices/internal/Parameters.h"
#include "model/engine/internal/EngineContext.h"
#include "model/midi/internal/MidiLinks.h"
#include "model/mixer/DeviceType.h"
#include "model/mixer/MixerModel.h"
#include "model/playback/internal/PlaybackSession.h"
#include "model/plugins/internal/PluginHost.h"
#include "model/project/PlayerMaker.h"
#include "model/project/ProjectContext.h"
#include "model/project/internal/Project.h"
#include "model/project/internal/ProjectContext.h"
#include "model/project/internal/ProjectPlayer.h"

#include <algorithm>
#include <functional>
#include <memory>
#include <vector>

namespace
{
using phazite::ParameterRef;
using phazite::PluginIdentity;
using phazite::ProjectContext;
using phazite::Song;

// Makes the player of one context, which plays nothing: it hands the test each song it is given, knows the plug-ins the test
// says, and leaves the context's listener with the test, which tells it what a player tells.
class MakerStandIn final : public phazite::PlayerMaker
{
public:
    std::unique_ptr<phazite::ProjectPlayer> makePlayer (phazite::PlayerListener& context) override
    {
        listener = &context;
        return std::make_unique<Player> (*this);
    }

    phazite::PlayerListener* listener = nullptr; // none once the player is gone, with its context
    std::function<void (Song*)> onSong;
    std::vector<PluginIdentity> known;

private:
    class Player final : public phazite::ProjectPlayer
    {
    public:
        explicit Player (MakerStandIn& m)
            : maker (m)
        {
        }

        ~Player() override { maker.listener = nullptr; }

        void setSong (Song* song) override
        {
            if (maker.onSong != nullptr)
                maker.onSong (song);
        }

        std::vector<PluginIdentity> getKnownPlugins() const override { return maker.known; }

    private:
        MakerStandIn& maker;

        JUCE_DECLARE_NON_COPYABLE (Player)
    };
};
} // namespace

TEST_CASE ("A context's player is given each song as it opens, and lets go of it before another opens or as the context goes")
{
    const auto first = phazite::createSong(), second = phazite::createSong();
    MakerStandIn maker;
    juce::StringArray heard;

    {
        ProjectContext context { maker };
        REQUIRE (maker.listener != nullptr);

        // Each song given, with the one the context holds then and what else it holds for it: what learns the song's MIDI links
        // and keeps its versions comes after its player and goes before.
        maker.onSong = [&] (Song* given)
        {
            const auto name = [&] (const Song* song)
            {
                return juce::String (song == nullptr ? "none" : song == first.get() ? "the first" : "the second");
            };

            const auto* open = findSong (context);
            const auto links = open != nullptr && phazite::findMidiLinker (*open) != nullptr;
            heard.add (name (given) + ", open: " + name (open) + (getAutomationWatcher (context) != nullptr ? ", automation" : "")
                       + (links ? ", links" : "") + (getVersionHistory (context) != nullptr ? ", versions" : ""));
        };

        setSong (context, first.get());
        CHECK (heard == juce::StringArray ("none, open: none", "the first, open: the first, automation"));
        heard.clear();
        setSong (context, second.get());
        CHECK (heard == juce::StringArray ("none, open: the first, automation", "the second, open: the second, automation"));
        heard.clear();
        setSong (context, nullptr);
        CHECK (heard == juce::StringArray ("none, open: the second, automation"));
        setSong (context, first.get());
        heard.clear();
    }

    // The context gone lets go of its song first, and its player goes with it.
    CHECK (heard == juce::StringArray ("none, open: the first, automation"));
    CHECK (maker.listener == nullptr);
}

TEST_CASE ("A context passes on what its player tells: a problem to the user, a controller to the song's links, plug-ins to the views")
{
    struct View : ProjectContext::Listener
    {
        void projectChanged() override {}
        void songChanged (const phazite::SongChanges& changes) override { told.push_back (changes); }
        std::vector<phazite::SongChanges> told;
    };

    const auto song = phazite::createSong();
    const auto synth = phazite::test::setOwnInstrument (*song, phazite::getTrackIDs (*song).front(), phazite::devices::Synth::typeID);
    const ParameterRef cutoff { synth, "cutoff" };
    MakerStandIn maker;
    ProjectContext context { maker };
    REQUIRE (maker.listener != nullptr);
    auto& listener = *maker.listener;
    View view;
    context.addListener (&view);

    // With no song open, and nobody who tells the user.
    listener.playerHasProblem ("Recording", "Nobody says so");
    listener.controllerMoved (2, 74, 64);
    listener.pluginsChanged();
    context.tellChangesNow();
    CHECK (view.told.empty());

    juce::StringArray problems;
    setProblemReporter (context,
                        [&problems] (const juce::String& title, const juce::String& message) { problems.add (title + ": " + message); });
    listener.playerHasProblem ("Recording", "The drive is full");
    CHECK (problems == juce::StringArray ("Recording: The drive is full"));

    // A controller is learned, and then turns what it is linked to; but not while the window is held for work, when learning
    // waits for the next one.
    setSong (context, song.get());
    auto* linker = phazite::findMidiLinker (*song);
    REQUIRE (linker != nullptr);
    linker->startLearning (cutoff);

    {
        const auto hold = context.holdForWork ("Reading", nullptr);
        listener.controllerMoved (2, 74, 64);
        CHECK (linker->getLearning().has_value());
    }

    listener.controllerMoved (2, 74, 64);
    CHECK_FALSE (linker->getLearning().has_value());
    CHECK (phazite::findLinkedParameter (*song, { 2, 74 }) == cutoff);

    const auto top = phazite::getValueAtControllerPosition (*song, cutoff, 127);
    REQUIRE (top.has_value());
    CHECK (phazite::getValueSetByHand (*song, cutoff) != doctest::Approx (*top));
    listener.controllerMoved (2, 74, 127);
    CHECK (phazite::getValueSetByHand (*song, cutoff) == doctest::Approx (*top));

    // A plug-in stopped or loaded again: the player doesn't say whose, so any channel.
    context.tellChangesNow();
    view.told.clear();
    listener.pluginsChanged();
    context.tellChangesNow();
    REQUIRE (view.told.size() == 1);
    CHECK (view.told.front().devices);
    CHECK (view.told.front().deviceChannels.any);

    setSong (context, nullptr);
    context.removeListener (&view);
}

TEST_CASE ("The plug-ins a project offers are those its player knows, beside Phazite's own devices")
{
    PluginIdentity plugin;
    plugin.format = "VST3";
    plugin.name = "Test Plug-in";
    plugin.maker = "Test Maker";
    plugin.identifier = "C:/Test Plug-in.vst3";
    plugin.uid = 7;

    MakerStandIn maker;
    ProjectContext context { maker };
    CHECK (getKnownPlugins (context).empty());
    const auto own = phazite::getDeviceTypes (context);
    CHECK_FALSE (own.empty());

    maker.known = { plugin };
    CHECK (getKnownPlugins (context) == maker.known);
    const auto types = phazite::getDeviceTypes (context);
    CHECK (types.size() == own.size() + 1);
    CHECK (std::count_if (types.begin(), types.end(), [&plugin] (const phazite::DeviceType& type) { return type.identity == plugin; })
           == 1);
}

TEST_CASE ("The engine context's player plays the open song by a session of its own, and knows the plug-ins scanning found")
{
    const auto song = phazite::createSong();
    ProjectContext context { phazite::test::getEngineContext() };
    REQUIRE (getPlayer (context) != nullptr);
    CHECK (getSession (context) == nullptr);
    CHECK (getKnownPlugins (context) == phazite::getPluginHost (phazite::test::getEngineContext()).getIdentities());

    setSong (context, song.get());
    REQUIRE (getSession (context) != nullptr);
    CHECK (&getSession (context)->getSong() == song.get());
    CHECK (getSession (context) == phazite::findSession (*song));

    setSong (context, nullptr);
    CHECK (getSession (context) == nullptr);
    CHECK (phazite::findSession (*song) == nullptr);
}
