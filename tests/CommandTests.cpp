// SPDX-License-Identifier: AGPL-3.0-or-later
#include "TestHelpers.h"
#include "TestSongOwn.h"
#include "model/base/internal/Selection.h"
#include "model/commands/CommandRegistry.h"
#include "model/commands/internal/Undo.h"
#include "model/commands/internal/UndoCommands.h"
#include "model/project/internal/Project.h"

#include <functional>
#include <utility>

namespace
{
phazite::Command makeCommand (const juce::String& id, const juce::String& name, std::function<void()> perform = [] {})
{
    phazite::Command command;
    command.id = id;
    command.name = name;
    command.category = "Test";
    command.perform = std::move (perform);
    return command;
}

// A change to the song that goes through its undo history, as the model's are (TestSongOwn.h: the step probe).
phazite::Command makeSongChange (const juce::String& id, const juce::String& name, phazite::Song& song, int value)
{
    auto command = makeCommand (id, name, [&song, value] { phazite::test::setStepProbe (song, juce::String (value)); });
    command.undoTarget = [&song] { return &song.getHistory(); };
    return command;
}

// A model function that is a change of its own, so it begins its own undo step.
void setValueInOwnStep (phazite::Song& song, int value)
{
    const phazite::UndoStep step (song, "Set Value");
    phazite::test::setStepProbe (song, juce::String (value));
}
} // namespace

TEST_CASE ("Commands are found, run, and greyed out when disabled")
{
    phazite::CommandRegistry registry;
    int runs = 0;
    bool enabled = false;

    auto command = makeCommand ("test.count", "Count", [&runs] { ++runs; });
    command.isEnabled = [&enabled] { return enabled; };
    CHECK (registry.add (std::move (command)));
    CHECK (registry.indexOf ("test.count") == 0);
    REQUIRE (registry.find ("test.count") != nullptr);

    CHECK_FALSE (registry.invoke ("test.count"));
    CHECK (runs == 0);

    enabled = true;
    CHECK (registry.invoke ("test.count"));
    CHECK (runs == 1);

    CHECK_FALSE (registry.invoke ("test.unknown"));
}

TEST_CASE ("Who runs a command that waits for the plug-ins' states hears where it doesn't run after all, and only then")
{
    phazite::CommandRegistry registry;
    int runs = 0, told = 0;
    bool enabled = true;
    auto command = makeCommand ("test.open", "Open", [&runs] { ++runs; });
    command.isEnabled = [&enabled] { return enabled; };
    command.needsPluginStates = true;
    REQUIRE (registry.add (std::move (command)));
    const auto invoke = [&registry, &told] { return registry.invoke ("test.open", [&told] { ++told; }); };

    // Nothing to wait for: at once.
    CHECK (invoke());
    CHECK (runs == 1);

    // Waited for, and refused meanwhile, which the caller hears as ever.
    std::function<void (bool)> answer;
    registry.setPluginStatesGate ([&answer] (std::function<void (bool)> run) { answer = std::move (run); });
    CHECK (invoke());
    CHECK_FALSE (invoke());
    CHECK (runs == 1);
    std::exchange (answer, {}) (true);
    CHECK (runs == 2);
    CHECK (told == 0);

    // The wait cancelled, or over once it can't run any more.
    CHECK (invoke());
    std::exchange (answer, {}) (false);
    CHECK (told == 1);
    CHECK (invoke());
    enabled = false;
    std::exchange (answer, {}) (true);
    CHECK (told == 2);
    CHECK (runs == 2);
    CHECK_FALSE (invoke());
    CHECK (told == 2);
}

TEST_CASE ("The command palette's search ranks names, synonyms and categories")
{
    phazite::CommandRegistry registry;
    registry.add (makeCommand ("transport.playStop", "Play / Stop"));
    registry.add (makeCommand ("edit.undo", "Undo"));
    registry.add (makeCommand ("edit.redo", "Redo"));

    auto split = makeCommand ("clip.split", "Split Clip");
    split.synonyms = { "cut", "slice" };
    registry.add (std::move (split));

    const auto firstID = [&registry] (const char* query)
    {
        const auto results = registry.search (query);
        return results.isEmpty() ? juce::String() : results.getFirst()->id;
    };

    CHECK (firstID ("pl") == juce::String ("transport.playStop"));
    CHECK (firstID ("undo") == juce::String ("edit.undo"));
    CHECK (firstID ("redo") == juce::String ("edit.redo"));
    CHECK (firstID ("slice") == juce::String ("clip.split")); // a synonym
    CHECK (firstID ("sc") == juce::String ("clip.split"));    // the starts of two words
    CHECK (registry.search ("xyz").isEmpty());
    CHECK (registry.search ("").size() == 4); // an empty search lists everything

    CHECK (phazite::getMatchScore ("pla", "Play / Stop") > phazite::getMatchScore ("pla", "Display All"));
    CHECK (phazite::getMatchScore ("abc", "cab") == 0); // the characters must come in order
}

TEST_CASE ("A command's synonyms come from one text of the strings table, a comma after each")
{
    CHECK (phazite::splitSynonyms ("click, click track, beat") == juce::StringArray { "click", "click track", "beat" });
    CHECK (phazite::splitSynonyms (" pre-roll ,lead-in ") == juce::StringArray { "pre-roll", "lead-in" }); // spaces go
    CHECK (phazite::splitSynonyms ("a/b, 100%, git merge --abort") == juce::StringArray { "a/b", "100%", "git merge --abort" });
    CHECK (phazite::splitSynonyms ("caf\xc3\xa9") == juce::StringArray { juce::String::fromUTF8 ("caf\xc3\xa9") }); // UTF-8
    CHECK (phazite::splitSynonyms ("one, , two,") == juce::StringArray { "one", "two" });                           // no empty synonym
    CHECK (phazite::splitSynonyms ("").isEmpty());
}

TEST_CASE ("A command that changes a song is one named undo step")
{
    auto song = phazite::createSong();
    auto& undo = song->getHistory();

    // Before the registry, whose undo commands keep a reference to it.
    phazite::Selection selection;
    phazite::CommandRegistry registry;
    registry.add (makeSongChange ("test.one", "Set to One", *song, 1));
    registry.add (makeSongChange ("test.two", "Set to Two", *song, 2));

    REQUIRE (registry.invoke ("test.one"));
    CHECK (undo.getUndoName() == juce::String ("Set to One"));

    SUBCASE ("A macro runs its commands in order, as one undo step")
    {
        REQUIRE (registry.addMacro ("test.both", "Set Twice", { "test.two", "test.one" }));
        REQUIRE (registry.invoke ("test.both"));
        CHECK (phazite::test::getStepProbe (*song) == "1");
        CHECK (undo.getUndoName() == juce::String ("Set Twice"));

        REQUIRE (undo.undoStep());
        CHECK (phazite::test::getStepProbe (*song) == "1"); // back to before the macro: "Set to One"
        CHECK (undo.getUndoName() == juce::String ("Set to One"));
    }

    SUBCASE ("FL Studio's undo-or-redo toggles the last change")
    {
        selection.setSong (song.get());
        phazite::addUndoCommands (registry, selection);

        REQUIRE (registry.invoke ("test.two"));
        REQUIRE (registry.invoke ("edit.undoOrRedo"));
        CHECK (phazite::test::getStepProbe (*song) == "1"); // undone
        REQUIRE (registry.invoke ("edit.undoOrRedo"));
        CHECK (phazite::test::getStepProbe (*song) == "2"); // redone
        REQUIRE (registry.invoke ("edit.undo"));
        CHECK (phazite::test::getStepProbe (*song) == "1");

        selection.setSong (nullptr);
        CHECK_FALSE (registry.invoke ("edit.undo")); // nothing to undo without a song
    }

    SUBCASE ("Undo and redo show the name of the step")
    {
        selection.setSong (song.get());
        phazite::addUndoCommands (registry, selection);

        const auto nameOf = [&registry] (const char* id) { return phazite::getCurrentName (*registry.find (id)); };
        CHECK (nameOf ("edit.undo") == juce::String ("Undo Set to One"));

        REQUIRE (registry.invoke ("edit.undo"));
        CHECK (nameOf ("edit.redo") == juce::String ("Redo Set to One"));
        CHECK (nameOf ("edit.undoOrRedo") == juce::String ("Redo Set to One"));

        selection.setSong (nullptr);
        CHECK (nameOf ("edit.undo") == juce::String ("Undo"));
    }
}

TEST_CASE ("A model function that begins its own undo step is part of the step of the command that runs it")
{
    auto song = phazite::createSong();
    auto& undo = song->getHistory();
    undo.clear();

    phazite::CommandRegistry registry;
    auto command = makeCommand ("test.setTwice", "Set Twice",
                                [&song]
                                {
                                    setValueInOwnStep (*song, 1);
                                    setValueInOwnStep (*song, 2);
                                });
    command.undoTarget = [&song] { return &song->getHistory(); };
    registry.add (std::move (command));

    // Run by the command, both changes are the command's one step.
    REQUIRE (registry.invoke ("test.setTwice"));
    CHECK (phazite::test::getStepProbe (*song) == "2");
    CHECK (undo.getUndoName() == juce::String ("Set Twice"));

    phazite::undo (*song);
    CHECK (phazite::test::getStepProbe (*song).isEmpty());
    CHECK_FALSE (undo.canUndo());

    // Called on its own, the function is a step of its own.
    setValueInOwnStep (*song, 3);
    CHECK (undo.getUndoName() == juce::String ("Set Value"));
    phazite::undo (*song);
    CHECK (phazite::test::getStepProbe (*song).isEmpty());
}

TEST_CASE ("withSong and ifSong act only with a song")
{
    auto song = phazite::createSong();
    phazite::Selection selection;

    int runs = 0;
    phazite::Song* actedOn = nullptr;
    const auto action = phazite::withSong (selection,
                                           [&runs, &actedOn] (phazite::Song& s)
                                           {
                                               ++runs;
                                               actedOn = &s;
                                           });
    const auto isTrue = phazite::ifSong (selection, [] (const phazite::Song&) { return true; });
    const auto isFalse = phazite::ifSong (selection, [] (const phazite::Song&) { return false; });

    // Without a song, the action does nothing and every test is false.
    action();
    CHECK (runs == 0);
    CHECK_FALSE (isTrue());
    CHECK_FALSE (isFalse());

    // With one, the action runs with it and the tests answer for it.
    selection.setSong (song.get());
    action();
    CHECK (runs == 1);
    CHECK (actedOn == song.get());
    CHECK (isTrue());
    CHECK_FALSE (isFalse());

    selection.setSong (nullptr);
    action();
    CHECK (runs == 1);
    CHECK_FALSE (isTrue());
}

TEST_CASE ("The registry tells its listeners about each command it adds, in order")
{
    struct Recorder final : phazite::CommandRegistry::Listener
    {
        juce::StringArray ids;
        void commandAdded (const phazite::Command& command) override { ids.add (command.id); }
    };

    phazite::CommandRegistry registry;
    REQUIRE (registry.add (makeCommand ("test.before", "Added before the listener")));

    Recorder recorder;
    registry.addListener (&recorder);
    REQUIRE (registry.add (makeCommand ("test.first", "First")));
    REQUIRE (registry.addMacro ("test.both", "Both", { "test.before", "test.first" }));
    CHECK (recorder.ids == juce::StringArray { "test.first", "test.both" });

    // In the order they were added.
    CHECK (registry.getNumCommands() == 3);
    REQUIRE (registry.getCommand (1) != nullptr);
    CHECK (registry.getCommand (1)->id == juce::String ("test.first"));
    CHECK (registry.indexOf ("test.both") == 2);
    CHECK (registry.indexOf ("test.unknown") == -1);
    CHECK (registry.getCommand (3) == nullptr);
    CHECK (registry.getCommand (-1) == nullptr);

    registry.removeListener (&recorder);
    REQUIRE (registry.add (makeCommand ("test.after", "Added after the listener left")));
    CHECK (recorder.ids.size() == 2);
}

TEST_CASE ("A macro, one undo step for all it runs, refuses a command whose change comes later, as a step of its own")
{
    phazite::CommandRegistry registry;
    auto ran = 0;
    REQUIRE (registry.add ({ .id = "test.now", .name = "Now", .perform = [&ran] { ++ran; } }));
    REQUIRE (registry.add ({ .id = "test.later", .name = "Normalize", .perform = [&ran] { ++ran; }, .changesLater = true }));

    juce::String whyNot;
    CHECK_FALSE (registry.addMacro ("macro.both", "Both", { "test.now", "test.later" }, &whyNot));
    CHECK (whyNot.startsWith ("Normalize changes the song once its work in the background is done"));
    CHECK (registry.find ("macro.both") == nullptr);

    CHECK (registry.addMacro ("macro.now", "Now Twice", { "test.now", "test.now" }));
    CHECK (registry.invoke ("macro.now"));
    CHECK (ran == 2);
}
