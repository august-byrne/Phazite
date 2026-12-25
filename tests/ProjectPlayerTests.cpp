// SPDX-License-Identifier: AGPL-3.0-or-later
// What plays the song open in a project context, as the context holds it (src/model/project/internal/ProjectPlayer.h): when a
// player is given a song and lets go of it, what the context does with what a player tells it, and what the versions have it
// render, with a stand-in for the player; the engine context's own (src/player/project/internal/ContextPlayer.h), whose renders
// VersionsHearingTests.cpp and DawProjectTests.cpp check; and a context that has none.
#include "TestDeviceValues.h"
#include "TestEngine.h"
#include "TestHelpers.h"
#include "TestSong.h"
#include "UiTestHelpers.h"
#include "devices/synth/Synth.h"
#include "model/arrangement/PlaylistModel.h"
#include "model/arrangement/internal/Tracks.h"
#include "model/base/Beats.h"
#include "model/base/ParameterRef.h"
#include "model/base/PluginIdentity.h"
#include "model/base/Progress.h"
#include "model/base/Song.h"
#include "model/devices/internal/Parameters.h"
#include "model/midi/internal/MidiLinks.h"
#include "model/mixer/DeviceType.h"
#include "model/mixer/MixerModel.h"
#include "model/notes/NotesModel.h"
#include "model/plugins/PluginState.h"
#include "model/project/PlayerMaker.h"
#include "model/project/ProjectContents.h"
#include "model/project/ProjectContext.h"
#include "model/project/internal/Project.h"
#include "model/project/internal/ProjectContext.h"
#include "model/project/internal/ProjectPlayer.h"
#include "model/versions/VersionsModel.h"
#include "model/versions/internal/VersionHistory.h"
#include "player/engine/internal/EngineContext.h"
#include "player/playback/internal/PlaybackSession.h"
#include "player/plugins/internal/PluginHost.h"

#include <algorithm>
#include <functional>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

namespace
{
using phazite::ParameterRef;
using phazite::PluginIdentity;
using phazite::ProjectContext;
using phazite::Song;
using phazite::test::dispatchMessagesUntil;
using phazite::test::waitForVersionHistory;

// Makes the player of one context, which plays nothing: it hands the test each song it is given, knows the plug-ins the test
// says, notes the renders it is asked for, which end as the test says, and leaves the context's listener with the test, which
// tells it what a player tells.
class MakerStandIn final : public phazite::PlayerMaker
{
public:
    struct Render
    {
        Song* song = nullptr;
        juce::File file;
        juce::String title, comment;
        std::function<void (const juce::Result&)> onFinished;
    };

    std::unique_ptr<phazite::ProjectPlayer> makePlayer (phazite::PlayerListener& context) override
    {
        listener = &context;
        return std::make_unique<Player> (*this);
    }

    phazite::PlayerListener* listener = nullptr; // none once the player is gone, with its context
    std::function<void (Song*)> onSong;
    std::vector<PluginIdentity> known;
    std::vector<Render> renders;

    // The render asked for last ends; who asked for it may delete it as it hears.
    void endLastRender (const juce::Result& result) const
    {
        const auto onFinished = renders.back().onFinished;
        onFinished (result);
    }

private:
    class Rendering final : public phazite::ProgressItem
    {
    public:
        explicit Rendering (juce::String t)
            : title (std::move (t))
        {
        }

        juce::String getTitle() const override { return title; }
        float getProgress() const override { return 0.5f; }

    private:
        const juce::String title;
    };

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

        std::unique_ptr<phazite::ProgressItem> renderBounce (Song& song, const juce::File& file, const juce::String& title,
                                                             std::function<void (const juce::Result&)> onFinished) override
        {
            maker.renders.push_back ({ &song, file, title, {}, std::move (onFinished) });
            return std::make_unique<Rendering> (title);
        }

        std::unique_ptr<phazite::ProgressItem> exportDawProject (Song& song, const juce::File& file, const juce::String& title,
                                                                 const juce::String& comment,
                                                                 std::function<void (const juce::Result&)> onFinished) override
        {
            maker.renders.push_back ({ &song, file, title, comment, std::move (onFinished) });
            return std::make_unique<Rendering> (title);
        }

    private:
        MakerStandIn& maker;

        JUCE_DECLARE_NON_COPYABLE (Player)
    };
};

// A plug-in no computer has.
PluginIdentity makeIdentity()
{
    PluginIdentity plugin;
    plugin.format = "VST3";
    plugin.name = "Test Plug-in";
    plugin.maker = "Test Maker";
    plugin.identifier = "C:/Test Plug-in.vst3";
    plugin.uid = 7;
    return plugin;
}

// Saves the open song as a version with a name, and returns its ID.
juce::String keepVersion (ProjectContext& context, const juce::String& name)
{
    REQUIRE (waitForVersionHistory (context));
    phazite::setVersionDraft (context, name, {});
    std::optional<juce::Result> result;
    REQUIRE (phazite::saveVersion (context, [&result] (juce::Result r) { result = r; }));
    REQUIRE (dispatchMessagesUntil ([&result] { return result.has_value(); }, phazite::test::versionHistoryTimeout));
    REQUIRE_MESSAGE (result->wasOk(), result->getErrorMessage().toStdString());
    REQUIRE (waitForVersionHistory (context));
    return phazite::getLastVersion (context)->id;
}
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
    const auto plugin = makeIdentity();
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

TEST_CASE ("The versions have the context's player render their bounces and DAWprojects, of the open song and of an old version's own")
{
    const phazite::test::TemporaryFolder temporary;
    juce::String error;
    const auto project = phazite::Project::create (temporary.folder, "Song", error);
    REQUIRE_MESSAGE (project != nullptr, error.toStdString());
    auto& open = project->getSong();
    const auto track = phazite::getTrackIDs (open).front();
    MakerStandIn maker;
    ProjectContext context { maker };
    setSong (context, &open);
    REQUIRE (waitForVersionHistory (context)); // the version a project begins with is kept: what follows is a change since
    REQUIRE (phazite::addMidiClipAt (context, track, phazite::BeatPosition()).isValid()); // something to play

    // The version the song is now: the open song, into the version's file, which it has once the player says so.
    const auto first = keepVersion (context, "First");
    juce::StringArray ended;
    auto bounce = phazite::startBounce (context, first, [&ended] (const juce::Result& result)
                                        { ended.add (result.wasOk() ? juce::String ("ok") : result.getErrorMessage()); });
    REQUIRE (bounce != nullptr);
    CHECK (bounce->getTitle() == "Bouncing \"First\"");
    REQUIRE (maker.renders.size() == 1);
    CHECK (maker.renders.back().song == &open);
    const auto file = getVersionHistory (context)->getBounceFile (first);
    CHECK (maker.renders.back().file == file);
    CHECK (ended.isEmpty());
    REQUIRE (file.replaceWithText ("What a player would write"));
    maker.endLastRender (juce::Result::ok());
    CHECK (ended == juce::StringArray ("ok"));
    CHECK (phazite::getLastVersion (context)->hasBounce);
    bounce = nullptr;

    // One the song has left since: its own song, made for it. The versions say how far it has come, and why it failed.
    phazite::renameTrack (context, track, "Bass");
    const auto second = keepVersion (context, "Second");
    phazite::renameTrack (context, track, "Lead");
    REQUIRE (phazite::startBackgroundBounce (context, second));
    REQUIRE (dispatchMessagesUntil ([&maker] { return maker.renders.size() == 2; }));
    REQUIRE (maker.renders.back().song != &open);
    CHECK (phazite::getTrackName (*maker.renders.back().song, track) == "Bass");
    CHECK (maker.renders.back().file == getVersionHistory (context)->getBounceFile (second));
    CHECK (phazite::getBounceProgress (context, second) == std::optional<float> (0.5f));
    maker.endLastRender (juce::Result::fail ("The drive is full"));
    CHECK_FALSE (phazite::getBounceProgress (context, second).has_value());
    CHECK (phazite::getBounceProblem (context) == "Couldn't bounce \"Second\": The drive is full");

    // A DAWproject, of the song as it is, and of the version selected, its comment naming it.
    phazite::test::TestProgressHost host;
    phazite::selectVersion (context, {});
    phazite::exportDawProject (context, host);
    REQUIRE (maker.renders.size() == 3);
    CHECK (maker.renders.back().song == &open);
    CHECK (maker.renders.back().title == "Song");
    CHECK (host.shown != nullptr);
    maker.endLastRender (juce::Result::ok());
    CHECK (host.shown == nullptr);
    CHECK (host.finished == juce::StringArray ("Exporting Song as DAWproject: ok"));
    REQUIRE (host.wrote.size() == 1);
    CHECK (host.wrote.getFirst() == maker.renders.back().file);
    host.finished.clear();

    phazite::selectVersion (context, second);
    phazite::exportDawProject (context, host);
    REQUIRE (dispatchMessagesUntil ([&maker] { return maker.renders.size() == 4; }));
    REQUIRE (maker.renders.back().song != &open);
    CHECK (phazite::getTrackName (*maker.renders.back().song, track) == "Bass");
    CHECK (maker.renders.back().title == "\"Second\"");
    CHECK (maker.renders.back().comment.contains (second));
    maker.endLastRender (juce::Result::ok());
    CHECK (host.shown == nullptr);
    CHECK (host.finished == juce::StringArray ("Exporting \"Second\" as DAWproject: ok"));
    CHECK (host.wrote.size() == 2);

    setSong (context, nullptr);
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

TEST_CASE ("Without a player a context opens a song and changes it as ever, and says no to what needs one")
{
    const phazite::test::TemporaryFolder temporary;
    juce::String error;
    const auto project = phazite::Project::create (temporary.folder, "Song", error);
    REQUIRE_MESSAGE (project != nullptr, error.toStdString());
    auto& song = project->getSong();
    const auto track = phazite::getTrackIDs (song).front();
    ProjectContext context;
    CHECK (getPlayer (context) == nullptr);
    CHECK (getKnownPlugins (context).empty());
    setSong (context, &song);
    REQUIRE (findSong (context) == &song);
    CHECK (getSession (context) == nullptr);
    CHECK (song.getPlaying() == nullptr);
    REQUIRE (waitForVersionHistory (context)); // the version a project begins with is kept

    // Phazite's own devices alone are offered. A hosted plug-in that a song brings is off: it neither loads nor fails to.
    const auto types = phazite::getDeviceTypes (context);
    CHECK_FALSE (types.empty());
    CHECK (std::all_of (types.begin(), types.end(), [] (const phazite::DeviceType& type) { return type.isBuiltIn; }));
    phazite::addEffect (context, track, phazite::makeDeviceType (makeIdentity()));
    const auto effects = phazite::getEffects (context, track);
    REQUIRE (effects.size() == 1);
    CHECK (effects.front().name == "Test Plug-in");
    CHECK_FALSE (effects.front().loading);
    CHECK_FALSE (effects.front().didntLoad);
    const auto plugins = phazite::getProjectPlugins (context);
    REQUIRE (plugins.size() == 1);
    CHECK (plugins.front().state == phazite::PluginState::off);
    CHECK (phazite::countPluginsLoading (context) == 0);

    // A clip with an instrument to play it, whose notes nobody hears as they are placed.
    phazite::test::setOwnInstrument (song, track, phazite::devices::Synth::typeID);
    const auto clip = phazite::addMidiClipAt (context, track, phazite::BeatPosition());
    REQUIRE (clip.isValid());
    CHECK_FALSE (phazite::auditionNotes (context, clip, { 60 }, 100).isValid());
    phazite::stopAuditioning (context, track);

    // Its versions are kept, but none is bounced, heard or exported: not one whose bounce is there from another computer.
    const auto version = keepVersion (context, "First");
    CHECK_FALSE (phazite::canBounce (context, version));
    CHECK (phazite::startBounce (context, version, {}) == nullptr);
    CHECK_FALSE (phazite::startBackgroundBounce (context, version));
    auto& history = *getVersionHistory (context);
    const auto file = history.getBounceFile (version);
    REQUIRE (file.getParentDirectory().createDirectory());
    REQUIRE (file.replaceWithText ("Another computer's bounce"));
    history.readBounces();
    REQUIRE (history.hasBounce (version));
    phazite::selectVersion (context, version);
    CHECK_FALSE (phazite::canHearSelected (context));
    CHECK_FALSE (phazite::hearVersion (context, version));
    CHECK (phazite::getHeardVersion (context).isEmpty());
    phazite::test::TestProgressHost host;
    CHECK_FALSE (phazite::canExportDawProject (context));
    phazite::exportDawProject (context, host);
    CHECK (host.shown == nullptr);
    CHECK (host.finished.isEmpty());

    setSong (context, nullptr);
    CHECK_FALSE (context.hasProject());
}
