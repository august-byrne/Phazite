// SPDX-License-Identifier: AGPL-3.0-or-later
// The versions' differences of two songs' states (model/versions/internal/SongDiff.h: findChanges() of two SongStates) say what
// those of the two songs' trees say (ChangesAlike.h): on the representative song (every kind of track and every piece of
// Phazite's data a project keeps) against random edits of it, each way, step by step and from the start; against an empty
// song; a song's state against its own text read back (numbers that differ past the digits written), on that song and on
// every example song; and with a plug-in's knobs and its state, said to have changed or not, on its track and in a
// container's chain, with its update, its program, its format ID, its values set by hand and a chain's switches. And of two
// curves alike but for their first point, one made by edits and one read from a file.
#include "ChangesAlike.h"
#include "RandomEdits.h"
#include "ReferenceDiff.h"
#include "RepresentativeSong.h"
#include "SandboxedPlugins.h"
#include "TestEngine.h"
#include "TestHelpers.h"
#include "TestPlugin.h"
#include "TestSong.h"
#include "UiTestHelpers.h"
#include "model/arrangement/internal/Tracks.h"
#include "model/automation/internal/Automation.h"
#include "model/base/internal/DeviceStoreValue.h"
#include "model/base/internal/DevicesValue.h"
#include "model/base/internal/Schema.h"
#include "model/base/internal/SongState.h"
#include "model/commands/internal/Undo.h"
#include "model/mixer/internal/Containers.h"
#include "model/project/ExampleSongs.h"
#include "model/project/ProjectContext.h"
#include "model/project/internal/ExampleSongs.h"
#include "model/project/internal/Project.h"
#include "model/project/internal/ProjectContext.h"
#include "model/project/internal/SongLoader.h"
#include "model/versions/internal/ApplySong.h"
#include "model/versions/internal/SongDiff.h"

#include <functional>
#include <memory>
#include <set>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

namespace
{
// The representative song, open in a project of its own, its plug-ins the tests' stand-ins.
struct RepresentativeProject
{
    RepresentativeProject()
    {
        juce::String error;
        project = phazite::Project::create (temp.folder, "Representative", error);
        INFO (error.toStdString());
        REQUIRE (project != nullptr);
        setSong (context, &project->getSong());
        phazite::test::addRepresentativeSong (*project, context, getSounds());
        phazite::test::dispatchPendingMessages();
    }

    ~RepresentativeProject() { setSong (context, nullptr); }

    phazite::Song& getSong() const { return project->getSong(); }
    juce::File getSounds() const { return temp.folder.getChildFile ("Sounds"); }

    const phazite::test::TestPlugin testPlugin;
    const phazite::test::SandboxedPlugins sandboxedPlugins;
    phazite::test::TemporaryFolder temp;
    std::unique_ptr<phazite::Project> project;
    phazite::ProjectContext context { phazite::test::getEngineContext() };
};

// A plug-in's device in a state, by its form: the first, none for none.
std::uint64_t findPluginDevice (const phazite::SongState& state)
{
    for (const auto& entry : state.devices.devices)
        if (entry.second.form == phazite::DeviceValue::Form::plugin)
            return entry.first;

    return 0;
}
} // namespace

TEST_CASE ("The versions' differences of two states are those of their trees: the representative song and random edits of it")
{
    RepresentativeProject r;
    auto& song = r.getSong();
    const auto start = phazite::getSongState (song);
    REQUIRE (start.tracks.tracks.size() > 3);

    // Against nothing (a first version's changes), each way: an empty state, and the empty song's tree.
    phazite::test::checkChangesAlike (phazite::SongState {}, start);
    phazite::test::checkChangesAlike (start, phazite::SongState {});
    CHECK (phazite::test::describeChanges (phazite::findChanges (phazite::SongState {}, start))
           == phazite::test::describeChanges (
               phazite::findChanges (juce::ValueTree (phazite::schema::PHAZITE), phazite::writeSongTree (start))));

    // The song against itself: nothing, read or not.
    CHECK (phazite::findChanges (start, start).empty());
    CHECK (phazite::findChanges (start, phazite::readSongTree (phazite::writeSongTree (start))).empty());

    // Random edits, each its own undo step: each step's changes, and all of them since the start, each way.
    for (const auto seed : { 20261207, 20261208, 20261209 })
    {
        CAPTURE (seed);
        phazite::test::RandomEdits edits (song, seed, r.getSounds());
        auto previous = phazite::getSongState (song);

        for (int i = 0; i < 40; ++i)
        {
            CAPTURE (i);

            {
                const phazite::UndoStep step (song, "Random Edit");
                edits.edit();
            }

            CAPTURE (edits.lastKind);
            phazite::test::dispatchPendingMessages();
            const auto now = phazite::getSongState (song);
            phazite::test::checkChangesAlike (previous, now);
            phazite::test::checkChangesAlike (now, previous);
            phazite::test::checkChangesAlike (start, now);
            phazite::test::checkChangesAlike (now, start);
            previous = now;
        }
    }
}

TEST_CASE ("The versions' differences of a song's state and its text read back are those of their trees: the representative song "
           "and every example song")
{
    // A song's numbers as it holds them against those its text holds (a double in 15 digits): alike where they write the
    // same text, as a version read from its pieces is to the song it was saved from.
    const auto checkAgainstItsText = [] (const phazite::SongState& state, const juce::File& folder)
    {
        juce::MemoryOutputStream text;
        phazite::writeProjectText (text, state);
        juce::String whyNot;
        const auto read = phazite::readSongText (std::make_shared<const juce::MemoryBlock> (text.getMemoryBlock()), folder, whyNot);
        INFO (whyNot.toStdString());
        REQUIRE (read.has_value());
        phazite::test::checkChangesAlike (state, *read);
        phazite::test::checkChangesAlike (*read, state);
        phazite::test::checkChangesAlike (phazite::writeSongTree (state), phazite::writeSongTree (*read));
    };

    {
        RepresentativeProject r;
        checkAgainstItsText (phazite::getSongState (r.getSong()), r.temp.folder);
    }

    for (const auto& example : phazite::getExampleSongs())
    {
        INFO (juce::String (example.id).toStdString());
        phazite::test::TemporaryFolder temp;
        juce::String error;
        const auto project = phazite::Project::create (
            temp.folder, example.id, error, phazite::getExampleSongContent (example.id, phazite::test::getFactoryPresetsFolder()));
        REQUIRE_MESSAGE (project != nullptr, error.toStdString());
        checkAgainstItsText (phazite::getSongState (project->getSong()), temp.folder);
    }
}

TEST_CASE ("The versions' differences name a curve whose first point alone moved, whatever edits made it, and a song made like the "
           "other takes that point")
{
    // Ten points drawn and the first three deleted: a list with its first items in a tree, where a file's seven are in one leaf.
    // immer's own comparison of the two looks past what is in the tree (ValueList.h).
    phazite::test::TestSong s;
    auto& song = *phazite::findSong (s.context);
    const auto volume = s.getVolumeParameter (s.firstTrack);

    {
        const phazite::UndoStep step (song, "Points");

        for (int i = 0; i < 10; ++i)
            phazite::addPoint (song, volume, { phazite::BeatPosition::fromBeats (i * 4.0), 0.5f });

        phazite::deletePoints (song, volume, { 0, 1, 2 });
    }

    const auto edited = phazite::getSongState (song);

    {
        const phazite::UndoStep step (song, "Point");
        phazite::setPointPositions (song, volume, { 0 }, 0.75f);
    }

    const auto moved = phazite::readSongTree (phazite::writeSongTree (phazite::getSongState (song)));
    phazite::test::checkChangesAlike (edited, moved);
    phazite::test::checkChangesAlike (moved, edited);
    CHECK (phazite::findChanges (edited, moved).size() == 1);
    CHECK (phazite::findChanges (moved, edited).size() == 1);

    for (const auto& [from, to, position] : { std::tuple (&edited, &moved, 0.75f), std::tuple (&moved, &edited, 0.5f) })
    {
        const phazite::UndoStep step (song, "Like");
        phazite::makeSongLike (song, *from);
        phazite::makeSongLike (song, *to);
        const auto points = phazite::getPoints (song, volume);
        REQUIRE (points.size() == 7);
        CHECK (points.front().position == doctest::Approx (position));
    }
}

TEST_CASE ("The versions' differences of two states name a plug-in's knobs and leave out a state it didn't say it changed, as "
           "those of their trees do")
{
    RepresentativeProject r;
    const auto before = phazite::getSongState (r.getSong());
    const auto device = findPluginDevice (before);
    REQUIRE (device != 0);

    // Its state written anew with nothing said, as some plug-ins do; its knobs.
    auto after = before;
    juce::MemoryBlock bytes ("other bytes", 11);
    after.deviceStore.states =
        after.deviceStore.states.set (device, phazite::PluginBytes { .bytes = std::make_shared<const juce::MemoryBlock> (bytes) });
    const phazite::PluginParameterValues knobsThen { { device, { { "1", "Cutoff", 0.4f } } } };
    const phazite::PluginParameterValues knobsMoved { { device, { { "1", "Cutoff", 0.55f } } } };
    const std::set<std::uint64_t> noneSaid, itSaid { device };

    for (const auto* knobsNow : { &knobsThen, &knobsMoved })
    {
        for (const auto* reported : { &noneSaid, &itSaid, static_cast<const std::set<std::uint64_t>*> (nullptr) })
        {
            CAPTURE (knobsNow == &knobsMoved);
            CAPTURE (reported == nullptr ? std::string ("every state counts") : std::to_string (reported->size()));
            const phazite::PluginValues values { &knobsThen, knobsNow, reported };
            phazite::test::checkChangesAlike (before, after, values);
            phazite::test::checkChangesAlike (after, before, values);
        }
    }

    // Said nothing and moved no knob: no change; said it changed: a change.
    CHECK (phazite::findChanges (before, after, { &knobsThen, &knobsThen, &noneSaid }).empty());
    CHECK_FALSE (phazite::findChanges (before, after, { &knobsThen, &knobsThen, &itSaid }).empty());
}

TEST_CASE ("The versions' differences of two states name a plug-in's update, program, format, values set by hand and one in a "
           "container's chain, as those of their trees do")
{
    RepresentativeProject r;
    auto& song = r.getSong();
    phazite::DeviceID onTrack, inChain;

    {
        // Two stand-ins on tracks of their own: one on its track, one grouped into a container, in the container's chain.
        const phazite::UndoStep step (song, "Add the stand-ins");
        const auto first = phazite::addTrackAtEnd (song, false, nullptr);
        const auto second = phazite::addTrackAtEnd (song, false, nullptr);
        onTrack = phazite::test::TestPlugin::add (song, first);
        inChain = phazite::test::TestPlugin::add (song, second);
        REQUIRE (phazite::groupIntoContainer (song, { inChain }).isValid());
    }

    phazite::test::dispatchPendingMessages();

    // Both with a version, a format ID and a program to change from, as a plug-in that gave them has.
    auto then = phazite::getSongState (song);
    const auto* chained = then.devices.find (inChain);
    REQUIRE (chained != nullptr);
    REQUIRE (chained->place.chain.isValid());
    const auto chain = chained->place.chain.getRaw();

    for (const auto device : { onTrack.getRaw(), inChain.getRaw() })
    {
        auto& store = then.deviceStore;
        store.versions = store.versions.set (device, juce::String ("1.0.0"));
        store.formatIDs = store.formatIDs.set (device, juce::String ("Test:1"));
        store.programs = store.programs.set (device, 0);
    }

    // The store changed one way for a device, each a pair of states.
    using Change = std::function<void (phazite::DeviceStore&, std::uint64_t)>;
    const std::vector<std::pair<std::string, Change>> changes {
        { "its update", [] (phazite::DeviceStore& store, std::uint64_t device)
          { store.versions = store.versions.set (device, juce::String ("1.1.0")); } },
        { "its program", [] (phazite::DeviceStore& store, std::uint64_t device) { store.programs = store.programs.set (device, 3); } },
        { "its format ID", [] (phazite::DeviceStore& store, std::uint64_t device)
          { store.formatIDs = store.formatIDs.set (device, juce::String ("Test:2")); } },
        { "a value set by hand",
          [] (phazite::DeviceStore& store, std::uint64_t device)
          {
              store.pluginValues =
                  store.pluginValues.set ({ phazite::DeviceID::fromRaw (device), "1" }, phazite::makeSongsPluginValue (0.25f));
          } },
        { "a value held, not the song's",
          [] (phazite::DeviceStore& store, std::uint64_t device)
          {
              store.pluginValues =
                  store.pluginValues.set ({ phazite::DeviceID::fromRaw (device), "2" }, phazite::makeHeldPluginValue (0.75f));
          } },
        { "its state",
          [] (phazite::DeviceStore& store, std::uint64_t device)
          {
              juce::MemoryBlock bytes ("other bytes", 11);
              store.states = store.states.set (device, phazite::PluginBytes { .bytes = std::make_shared<const juce::MemoryBlock> (bytes) });
          } },
    };

    for (const auto device : { onTrack.getRaw(), inChain.getRaw() })
    {
        CAPTURE (device == inChain.getRaw() ? "in a container's chain" : "on its track");
        const phazite::PluginParameterValues knobsThen { { device, { { "1", "Cutoff", 0.4f } } } };
        const phazite::PluginParameterValues knobsMoved { { device, { { "1", "Cutoff", 0.55f } } } };
        const std::set<std::uint64_t> noneSaid, itSaid { device };

        for (const auto& [what, change] : changes)
        {
            CAPTURE (what);
            auto now = then;
            change (now.deviceStore, device);

            for (const auto* knobsNow : { &knobsThen, &knobsMoved })
            {
                for (const auto* reported : { &noneSaid, &itSaid, static_cast<const std::set<std::uint64_t>*> (nullptr) })
                {
                    const phazite::PluginValues values { &knobsThen, knobsNow, reported };
                    phazite::test::checkChangesAlike (then, now, values);
                    phazite::test::checkChangesAlike (now, then, values);
                }
            }
        }

        // The knobs that moved named, in its container's line too; an update of one on its track named by its versions (a
        // container's line names its plug-ins' knobs alone).
        auto updated = then;
        changes.front().second (updated.deviceStore, device);
        const auto lines = phazite::test::describeChanges (phazite::findChanges (then, updated, { &knobsThen, &knobsMoved, &itSaid }))
                               .joinIntoString ("\n");
        CHECK (lines.contains ("Cutoff 40%"));
        CHECK (lines.contains (juce::String::fromUTF8 ("updated 1.0.0 \xe2\x86\x92 1.1.0")) == (device == onTrack.getRaw()));
    }

    // A chain's switches, which the store holds of the chain.
    auto muted = then;
    muted.deviceStore.chainMutes = muted.deviceStore.chainMutes.set (chain, true);
    auto soloed = then;
    soloed.deviceStore.chainSolos = soloed.deviceStore.chainSolos.set (chain, true);

    for (const auto* now : { &muted, &soloed })
    {
        phazite::test::checkChangesAlike (then, *now);
        phazite::test::checkChangesAlike (*now, then);
    }
}
