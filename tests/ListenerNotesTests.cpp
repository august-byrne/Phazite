// SPDX-License-Identifier: AGPL-3.0-or-later
// What listeners wrote about the open project's song (src/services/ListenerNotes.h), against a stand-in for the sharing
// server: when that is asked, what is known without it, and what the user does with a note, which it hears as soon as it can.
// What it is asked, and how its answers are read, is in SharingTests.cpp; the lane and the list that show the notes are in
// ListenerNotesLaneTests.cpp, and the whole window in MainWindowTests.cpp.
#include "SharedNotes.h"
#include "TestHelpers.h"

#if ! JUCE_WINDOWS
    #include <sys/stat.h>
#endif

using phazite::ListenerNotes;
using phazite::test::dispatchMessagesUntil;
using phazite::test::dispatchPendingMessages;
using phazite::test::hangTimeout;
using phazite::test::SharedNotes;
using phazite::test::SharingStandIn;

namespace
{
struct Counter final : juce::ChangeListener
{
    void changeListenerCallback (juce::ChangeBroadcaster*) override { ++count; }
    int count = 0;
};
} // namespace

TEST_CASE ("What listeners wrote about a song is asked for as its project opens, from all its links, in the song's order")
{
    SharedNotes f;
    auto& run = f.start();
    CHECK (run.notes.hasLinks());
    CHECK (run.notes.canLook());
    run.waitUntilLooked();
    CHECK (run.describe() == juce::StringArray { "Note 1", "Note 2", "Bass?", "Note 3" });
    CHECK (run.notes.getNumOpen() == 4);
    CHECK (run.notes.getProblem().isEmpty());

    // Whoever has the link can read them: the key, which says whose the song is, doesn't go along.
    const auto asked = f.server.getRequests ("GET");
    REQUIRE (asked.size() == 2);

    for (const auto& request : asked)
    {
        CHECK (request.path.endsWith ("/notes"));
        CHECK (request.getHeader ("Authorization").isEmpty());
    }

    // A note that came just after another at the same bar follows it.
    f.change ("friends", 0,
              [] (SharingStandIn::Note& note)
              {
                  note.bar = 2.5;
                  ++note.made;
              });
    run.look();
    CHECK (run.describe() == juce::StringArray { "Note 2", "Bass?", "Note 1", "Note 3" });
}

TEST_CASE ("For a project whose song was never shared nobody is asked anything")
{
    SharedNotes f;
    auto& run = f.start (false);
    run.open (f.makeProject ("Slow Burn"));
    CHECK_FALSE (run.notes.hasLinks());
    CHECK_FALSE (run.notes.canLook());
    run.notes.setLooksByItself (true);
    run.notes.setInFront (true);
    run.notes.look();
    CHECK_FALSE (run.notes.isLooking());
    CHECK (run.notes.getProblem().isEmpty());
    run.open ({});
    CHECK_FALSE (run.notes.hasLinks());
    CHECK (f.server.server.countRequests() == 0);
}

TEST_CASE ("What was asked before shows at once, and stays where the server can't be reached")
{
    SharedNotes f;
    f.startAndLook();
    f.server.refusals = { { "GET", "/notes", 503, "try_again", 2 } };
    auto& run = f.start();
    CHECK (run.describe() == juce::StringArray { "Note 1", "Note 2", "Bass?", "Note 3" });
    run.waitUntilLooked();
    CHECK (run.describe() == juce::StringArray { "Note 1", "Note 2", "Bass?", "Note 3" });
    CHECK (run.notes.getProblem().isNotEmpty());

    // It works again: nothing is told twice, and there is no more to say of the trouble.
    run.look();
    CHECK (run.notes.getProblem().isEmpty());
    CHECK (run.describe() == juce::StringArray { "Note 1", "Note 2", "Bass?", "Note 3" });

    // Each time but the first with what the server called its notes, so that it sends them only if they are others.
    juce::StringArray tags;

    for (const auto& request : f.server.getRequests ("GET", "/friends/notes"))
        tags.add (request.getHeader ("If-None-Match"));

    REQUIRE (tags.size() == 3);
    CHECK (tags[0].isEmpty());
    CHECK (tags[1].isNotEmpty());
    CHECK (tags[2] == tags[1]);

    // Other people's words are kept where only the user's account can read them, and not in the project.
    const auto kept = run.sharing.getLinksFolder().getChildFile ("Notes friends.json");
    CHECK (kept.loadFileAsString().contains ("Note 2"));
#if ! JUCE_WINDOWS
    struct stat about {};
    REQUIRE (::stat (kept.getParentDirectory().getFullPathName().toRawUTF8(), &about) == 0);
    CHECK ((about.st_mode & 0777) == 0700);
#endif

    for (const auto& file : f.project.getParentDirectory().findChildFiles (juce::File::findFiles, true))
        CHECK_FALSE (file.loadFileAsString().contains ("Note 2"));
}

TEST_CASE ("A note that is ticked off is so at once, and its listeners see it")
{
    SharedNotes f;
    auto& run = f.startAndLook();
    Counter told;
    run.notes.addChangeListener (&told);
    run.tick ("Note 2");
    CHECK (run.describe() == juce::StringArray { "Note 1", "(Note 2)", "Bass?", "Note 3" });
    CHECK (run.notes.getNumOpen() == 3);
    CHECK (run.notes.isLooking());
    run.waitUntilLooked();
    CHECK (told.count > 0);
    CHECK (f.getDone ("friends") == juce::StringArray { "note-2" });
    CHECK (f.getDone ("band").isEmpty());
    const auto ticks = f.server.getRequests ("PUT", "/done");
    REQUIRE (ticks.size() == 1);
    CHECK (ticks[0].getHeader ("Authorization") == "Bearer " + juce::String::repeatedString ("k", 43));
    CHECK (f.server.getRequests ("GET", "/band/notes").size() == 1); // the other link is none of this

    // The tick taken away; and the same again is nothing new.
    run.tick ("Note 2", false);
    run.waitUntilLooked();
    CHECK (f.getDone ("friends").isEmpty());
    run.tick ("Note 2", false);
    CHECK_FALSE (run.notes.isLooking());
    run.notes.setDone ({ "friends", "no such note" }, true);
    CHECK_FALSE (run.notes.isLooking());

    // All of them.
    run.tick ("Note 1");
    run.waitUntilLooked();
    const auto before = f.countTicks();
    run.notes.setAllDone();
    CHECK (run.notes.getNumOpen() == 0);
    run.waitUntilLooked();
    CHECK (f.countTicks() == before + 3); // the one that was done already is told of no more
    CHECK (f.getDone ("friends") == juce::StringArray { "note-1", "note-2", "note-3" });
    CHECK (f.getDone ("band") == juce::StringArray { "note-1" });
    run.notes.removeChangeListener (&told);
}

TEST_CASE ("What the user did with a note reaches the server once that can be reached, in the next run of Phazite too")
{
    SharedNotes f;
    f.startAndLook();
    f.server.refusals = { { "GET", "/notes", 503, "try_again", 100 } };
    auto* run = &f.start (false);
    run->tick ("Note 1");
    run->waitUntilLooked();
    run->tick ("Note 3");
    run->waitUntilLooked();
    run->tick ("Bass?");
    run->waitUntilLooked();
    run->tick ("Note 1", false);
    run->waitUntilLooked();
    run->remove ("Note 2");
    run->waitUntilLooked();
    CHECK (run->describe() == juce::StringArray { "Note 1", "(Bass?)", "(Note 3)" });
    CHECK (run->notes.getProblem().isNotEmpty());
    CHECK (f.countTicks() == 0);
    CHECK (f.server.getNotes ("friends").size() == 3);

    // Nothing asks by itself here, but for what the user changed.
    f.server.refusals.clear();
    run = &f.start (false);
    CHECK (run->describe() == juce::StringArray { "Note 1", "(Bass?)", "(Note 3)" });
    CHECK_FALSE (run->notes.isLooking());
    run->notes.setInFront (true);
    CHECK_FALSE (run->notes.isLooking());
    run->look();
    CHECK (run->describe() == juce::StringArray { "Note 1", "(Bass?)", "(Note 3)" });
    CHECK (f.getDone ("friends") == juce::StringArray { "note-3" });
    CHECK (f.getDone ("band") == juce::StringArray { "note-1" });
    CHECK (f.server.getNotes ("friends").size() == 2);
    CHECK (f.countTicks() == 2); // the first one's came to nothing

    // It hears of each once.
    const auto ticks = f.countTicks(), removals = f.server.getRequests ("DELETE", "/notes/note-2").size();
    CHECK (removals == 1);
    run->look();
    CHECK (f.countTicks() == ticks);
    CHECK (f.server.getRequests ("DELETE", "/notes/note-2").size() == removals);
}

TEST_CASE ("Where the server takes one change and then has trouble, the rest wait for it")
{
    SharedNotes f;
    auto& run = f.startAndLook();
    f.server.refusals = { { "PUT", "/note-2/done", 503, "try_again" } };
    run.notes.setAllDone();
    run.waitUntilLooked();
    CHECK (run.notes.getNumOpen() == 0);
    CHECK (run.notes.getProblem().isNotEmpty());
    CHECK (f.getDone ("friends") == juce::StringArray { "note-1" });
    CHECK (f.server.getRequests ("PUT", "/note-3/done").empty());
    CHECK (f.getDone ("band") == juce::StringArray { "note-1" }); // the other link's went through
    run.look();
    CHECK (f.getDone ("friends") == juce::StringArray { "note-1", "note-2", "note-3" });
    CHECK (f.server.getRequests ("PUT", "/note-1/done").size() == 2); // one on each link, once
    CHECK (run.notes.getProblem().isEmpty());
}

TEST_CASE ("A note that is deleted goes for everyone, or from this computer alone where the server won't have that")
{
    SharedNotes f;
    auto& run = f.startAndLook();
    run.notes.choose (run.getName ("Note 2"));
    run.remove ("Note 2");
    CHECK (run.describe() == juce::StringArray { "Note 1", "Bass?", "Note 3" });
    CHECK (run.notes.getChosen() == nullptr);
    run.waitUntilLooked();
    CHECK (f.server.getNotes ("friends").size() == 2);

    f.server.refusals = { { "DELETE", "/note-3", 403, "not_yours" }, { "PUT", "/note-1/done", 403, "not_yours" } };
    run.remove ("Note 3");
    run.waitUntilLooked();
    CHECK (run.notes.getProblem().isNotEmpty());
    run.tick ("Note 1");
    run.waitUntilLooked();
    CHECK (f.server.getNotes ("friends").size() == 2);
    CHECK (f.getDone ("friends").isEmpty());
    CHECK (run.describe() == juce::StringArray { "(Note 1)", "Bass?" });

    // Nor is it asked for that again, in the next run neither.
    run.look();
    CHECK (run.notes.getProblem().isEmpty());
    auto& next = f.startAndLook();
    CHECK (next.describe() == juce::StringArray { "(Note 1)", "Bass?" });
    CHECK (f.server.getRequests ("DELETE", "/note-3").size() == 1);
    CHECK (f.server.getRequests ("PUT", "/friends/notes/note-1/done").size() == 1);

    // But for something else that the user does with it.
    next.tick ("Note 1", false);
    next.waitUntilLooked();
    next.tick ("Note 1");
    next.waitUntilLooked();
    CHECK (f.getDone ("friends") == juce::StringArray { "note-1" });
}

TEST_CASE ("What was done with a note counts for the note as the user saw it, not for what its writer made of it since")
{
    SharedNotes f;
    f.startAndLook();
    f.server.refusals = { { "GET", "/notes", 503, "try_again", 100 } };
    auto& run = f.start (false);
    run.notes.setAllDone();
    run.waitUntilLooked();
    run.remove ("Note 3");
    run.waitUntilLooked();
    CHECK (run.describe() == juce::StringArray { "(Note 1)", "(Note 2)", "(Bass?)" });

    f.change ("friends", 0, [] (SharingStandIn::Note& note) { note.text = "The snare is still too loud"; });
    f.change ("friends", 1, [] (SharingStandIn::Note& note) { note.name = "Dana"; });
    f.change ("friends", 2, [] (SharingStandIn::Note& note) { note.at = 3.25; });
    f.change ("band", 0, [] (SharingStandIn::Note& note) { note.mix = 2; });
    f.server.refusals.clear();
    run.look();
    CHECK (run.describe() == juce::StringArray { "The snare is still too loud", "(Note 2)", "Bass?", "Note 3" });
    CHECK (f.getDone ("friends") == juce::StringArray { "note-2" });
    CHECK (f.getDone ("band").isEmpty());
    CHECK (f.server.getNotes ("friends").size() == 3);

    // Its writer took one back, which a tick doesn't bring back.
    run.tick ("The snare is still too loud");
    auto notes = f.server.getNotes ("friends");
    notes.erase (notes.begin());
    f.server.setNotes ("friends", notes);
    run.waitUntilLooked();
    run.look();
    CHECK (run.describe() == juce::StringArray { "(Note 2)", "Bass?", "Note 3" });
}

TEST_CASE ("The notes stay once their link has ended or was taken down, and nobody is asked of them any more")
{
    SharedNotes f;
    f.startAndLook();
    const auto end = [&f] (const juce::String& id) { f.server.refusals.push_back ({ "GET", "/" + id + "/notes", 404, "not_found", 1 }); };

    end ("friends");
    auto& run = f.startAndLook();
    CHECK (run.describe() == juce::StringArray { "Note 1", "Note 2", "Bass?", "Note 3" });
    CHECK (run.notes.getProblem().isEmpty());
    CHECK (run.notes.canLook()); // the band's is there

    // What the user does with them is so on this computer, in the next run too.
    const auto numAsked = f.server.server.countRequests();
    run.tick ("Note 1");
    CHECK_FALSE (run.notes.isLooking());
    run.remove ("Note 2");
    CHECK_FALSE (run.notes.isLooking());
    CHECK (f.server.server.countRequests() == numAsked);
    CHECK (run.describe() == juce::StringArray { "(Note 1)", "Bass?", "Note 3" });
    run.look();
    CHECK (f.server.server.countRequests() == numAsked + 1);

    end ("friends");
    end ("band");
    auto& next = f.startAndLook();
    CHECK (next.describe() == juce::StringArray { "(Note 1)", "Bass?", "Note 3" });
    CHECK (next.notes.hasLinks());
    CHECK_FALSE (next.notes.canLook());
    next.notes.look();
    CHECK_FALSE (next.notes.isLooking());
}

TEST_CASE ("A change that waits as its link ends is so on this computer")
{
    SharedNotes f;
    f.startAndLook();
    f.server.refusals = { { "PUT", "/done", 503, "try_again", 100 }, { "DELETE", "/note-2", 503, "try_again", 100 } };
    auto& run = f.start (false);
    run.tick ("Note 1");
    run.waitUntilLooked();
    run.remove ("Note 2");
    run.waitUntilLooked();
    f.server.refusals = { { "GET", "/friends/notes", 404, "not_found", 100 } };
    run.look();
    CHECK (run.describe() == juce::StringArray { "(Note 1)", "Bass?", "Note 3" });
    CHECK (run.notes.getProblem().isEmpty());
    CHECK (f.start (false).describe() == juce::StringArray { "(Note 1)", "Bass?", "Note 3" });
}

TEST_CASE ("What the user did with a note while the computer's clock was past its link's end reaches the server once that is right")
{
    SharedNotes f;
    auto* run = &f.startAndLook();

    // The link's end is moved, not the clock: it is over by this computer alone, as the server knows better.
    const auto endLink = [&] (double daysFromNow)
    {
        auto link = f.makeLink ("friends");
        link.ends = juce::Time::getCurrentTime() + juce::RelativeTime::days (daysFromNow);
        run->links.addMix (link);
        dispatchPendingMessages();
    };

    const auto numAsked = f.server.server.countRequests();
    endLink (-1.0);
    run->tick ("Note 1");
    run->remove ("Note 2");
    CHECK_FALSE (run->notes.isLooking());
    CHECK (run->describe() == juce::StringArray { "(Note 1)", "Bass?", "Note 3" });

    SUBCASE ("In this run")
    {
    }

    SUBCASE ("In the next")
    {
        run = &f.start (false);
        CHECK (run->describe() == juce::StringArray { "(Note 1)", "Bass?", "Note 3" });
    }

    CHECK (f.server.server.countRequests() == numAsked);
    endLink (28.0);
    run->look();
    CHECK (run->describe() == juce::StringArray { "(Note 1)", "Bass?", "Note 3" });
    CHECK (f.getDone ("friends") == juce::StringArray { "note-1" });
    CHECK (f.server.getNotes ("friends").size() == 2);
}

TEST_CASE ("The next note that isn't dealt with is found from a bar, either way, and round from the song's other end")
{
    SharedNotes f;
    f.change ("friends", 1, [] (SharingStandIn::Note& note) { note.bar = 2.5; }); // with the band's: "Bass?" and "Note 2"
    f.change ("friends", 1, [] (SharingStandIn::Note& note) { ++note.made; });
    auto& run = f.startAndLook();
    REQUIRE (run.describe() == juce::StringArray { "Note 1", "Bass?", "Note 2", "Note 3" });
    const auto find = [&run] (double bar, bool forward)
    {
        const auto* note = run.notes.findNext (bar, forward);
        return note != nullptr ? note->said.text : juce::String ("none");
    };

    CHECK (find (0.5, true) == "Note 1");
    CHECK (find (1.0, true) == "Bass?");
    CHECK (find (2.5, true) == "Note 3");
    CHECK (find (3.0, true) == "Note 1");
    CHECK (find (3.0, false) == "Note 2");
    CHECK (find (2.5, false) == "Note 1");
    CHECK (find (1.0, false) == "Note 3");

    // From the one that is chosen, where the bar is its own: the next at the same place too.
    run.notes.choose (run.getName ("Bass?"));
    CHECK (find (2.5, true) == "Note 2");
    CHECK (find (2.5, false) == "Note 1");
    run.notes.choose (run.getName ("Note 2"));
    CHECK (find (2.5, true) == "Note 3");
    CHECK (find (2.5, false) == "Bass?");
    CHECK (find (1.0, true) == "Bass?"); // the user went elsewhere since

    // Not one that was dealt with; and alone, a note is its own next only from elsewhere.
    run.tick ("Note 3");
    run.waitUntilLooked();
    CHECK (find (2.5, true) == "Note 1");
    run.tick ("Note 1");
    run.waitUntilLooked();
    run.tick ("Bass?");
    run.waitUntilLooked();
    CHECK (find (2.5, true) == "none");
    CHECK (find (9.0, true) == "Note 2");
    run.tick ("Note 2");
    run.waitUntilLooked();
    CHECK (find (9.0, true) == "none");
    CHECK (find (9.0, false) == "none");
}

TEST_CASE ("A note leads to the version of the song that its mix is, where this computer knows that one")
{
    SharedNotes f;
    f.change ("friends", 1, [] (SharingStandIn::Note& note) { note.mix = 2; });
    auto& run = f.startAndLook();
    const auto first = juce::String::repeatedString ("a", 64), second = juce::String::repeatedString ("b", 64);
    const auto find = [&run] (const juce::String& text) { return run.notes.findVersion (*run.notes.find (run.getName (text))); };
    CHECK (find ("Note 1").isEmpty());
    run.links.setVersion ("friends", 1, first);
    CHECK (find ("Note 1") == first);
    CHECK (find ("Note 3") == first);
    CHECK (find ("Note 2").isEmpty()); // about the mix after it
    CHECK (find ("Bass?").isEmpty());  // about one on the other link
    run.links.setVersion ("friends", 2, second);
    CHECK (find ("Note 2") == second);
    CHECK (find ("Note 1") == first);
}

TEST_CASE ("The note that is chosen stays so while it is there")
{
    SharedNotes f;
    auto& run = f.startAndLook();
    Counter told;
    run.notes.addChangeListener (&told);
    const auto name = run.getName ("Note 2");
    run.notes.choose (name);
    dispatchPendingMessages();
    CHECK (told.count == 1);
    run.notes.choose (name);
    dispatchPendingMessages();
    CHECK (told.count == 1);
    REQUIRE (run.notes.getChosen() != nullptr);
    CHECK (run.notes.getChosen()->said.text == "Note 2");
    run.tick ("Note 2");
    run.waitUntilLooked();
    REQUIRE (run.notes.getChosen() != nullptr);
    CHECK (run.notes.getChosen()->said.isDone);
    run.notes.choose ({ "friends", "no such note" });
    CHECK (run.notes.getChosen() == nullptr);
    run.notes.choose (name);
    f.server.setNotes ("friends", {});
    run.look();
    CHECK (run.notes.getChosen() == nullptr);
    run.notes.choose (run.getName ("Bass?"));
    run.open (f.makeProject ("Slow Burn"));
    CHECK (run.notes.getChosen() == nullptr);
    CHECK (run.notes.getAll().empty());
    run.notes.removeChangeListener (&told);
}

TEST_CASE ("While Phazite is in front it looks for new notes now and then, unless the user turned that off")
{
    SharedNotes f;

    SUBCASE ("As it comes to the front, and then every so often")
    {
        auto& run = f.start (true, { .lookEvery = 1, .lookAgainAfter = 0 });
        run.waitUntilLooked();
        CHECK (f.countLooks() == 2);
        CHECK_FALSE (phazite::test::dispatchMessagesUntil ([&f] { return f.countLooks() > 2; }, 50)); // not from behind
        f.change ("friends", 0, [] (SharingStandIn::Note& note) { note.text = "Louder"; });
        run.notes.setInFront (true);
        REQUIRE (dispatchMessagesUntil ([&run] { return run.describe().contains ("Louder"); }));
        f.change ("friends", 0, [] (SharingStandIn::Note& note) { note.text = "Softer"; });
        REQUIRE (dispatchMessagesUntil ([&run] { return run.describe().contains ("Softer"); }));
        run.notes.setInFront (false);
        run.waitUntilLooked();
        const auto numLooks = f.countLooks();
        CHECK_FALSE (phazite::test::dispatchMessagesUntil ([&f, numLooks] { return f.countLooks() > numLooks; }, 50));

        // Turned off, nothing looks by itself; turned on, it does at once.
        run.notes.setLooksByItself (false);
        run.notes.setInFront (true);
        CHECK_FALSE (phazite::test::dispatchMessagesUntil ([&f, numLooks] { return f.countLooks() > numLooks; }, 50));
        run.notes.setLooksByItself (true);
        CHECK (run.notes.isLooking());
        run.waitUntilLooked();
    }

    SUBCASE ("Not as it comes back at once")
    {
        auto& run = f.startAndLook();
        run.notes.setInFront (true);
        CHECK_FALSE (run.notes.isLooking());
        run.notes.setInFront (false);
        run.notes.setInFront (true);
        CHECK_FALSE (run.notes.isLooking());
        CHECK (f.countLooks() == 2);
    }

    SUBCASE ("What the user changed is told soon, whatever it does by itself")
    {
        f.startAndLook();
        f.server.refusals = { { "PUT", "/done", 503, "try_again" } };
        auto& run = f.start (false, { .lookEvery = hangTimeout, .lookAgainAfter = 1 });
        run.notes.setInFront (true);
        CHECK_FALSE (run.notes.isLooking());
        run.tick ("Note 1");
        REQUIRE (dispatchMessagesUntil ([&f] { return f.getDone ("friends") == juce::StringArray { "note-1" }; }));
        run.waitUntilLooked();
        CHECK (f.server.getRequests ("GET", "/band/notes").size() == 1); // the run before asked for the band's
        const auto numLooks = f.countLooks();
        CHECK_FALSE (phazite::test::dispatchMessagesUntil ([&f, numLooks] { return f.countLooks() > numLooks; }, 50));
    }
}

TEST_CASE ("What the user does while the server is asked isn't lost, and is told next")
{
    SharedNotes f;
    auto& run = f.startAndLook();
    f.server.refusals = { { .method = "GET", .pathEnd = "/friends/notes", .status = 503, .error = "try_again", .holds = true } };
    run.notes.look();
    REQUIRE (dispatchMessagesUntil ([&f] { return f.server.getRequests ("GET", "/friends/notes").size() == 2; }));
    run.tick ("Note 1");
    run.tick ("Note 2");
    run.tick ("Note 2", false);
    CHECK (run.describe() == juce::StringArray { "(Note 1)", "Note 2", "Bass?", "Note 3" });
    f.server.server.release();
    REQUIRE (dispatchMessagesUntil ([&f] { return f.getDone ("friends") == juce::StringArray { "note-1" }; }));
    run.waitUntilLooked();
    CHECK (run.describe() == juce::StringArray { "(Note 1)", "Note 2", "Bass?", "Note 3" });
    CHECK (f.getDone ("friends") == juce::StringArray { "note-1" });
}

TEST_CASE ("What comes for a project that has closed isn't taken for another's")
{
    SharedNotes f;
    auto& run = f.start (false);
    f.server.refusals = { { .method = "GET", .pathEnd = "/notes", .status = 503, .error = "try_again", .holds = true } };
    run.notes.look();
    REQUIRE (dispatchMessagesUntil ([&f] { return f.countLooks() == 1; }));
    run.open (f.makeProject ("Slow Burn"));
    CHECK_FALSE (run.notes.isLooking());
    CHECK (run.notes.getAll().empty());
    f.server.server.release();
    run.open (f.project);
    run.look();
    CHECK (run.describe() == juce::StringArray { "Note 1", "Note 2", "Bass?", "Note 3" });
}

TEST_CASE ("A song shared on a new link while its project is open has that one's notes too")
{
    SharedNotes f;
    auto& run = f.startAndLook();
    f.server.add ("label", "Night Drive", 0.0, 1);
    f.change ("label", 0, [] (SharingStandIn::Note& note) { note.text = "Can we talk?"; });
    run.links.addMix (f.makeLink ("label"));
    dispatchPendingMessages();
    run.waitUntilLooked();
    CHECK (run.describe().contains ("Can we talk?"));

    // The next mix on it is nothing to ask for.
    const auto numLooks = f.countLooks();
    run.links.addMix (f.makeLink ("label"));
    dispatchPendingMessages();
    CHECK_FALSE (run.notes.isLooking());
    CHECK (f.countLooks() == numLooks);
}

TEST_CASE ("A file of notes that can't be read is as none, and is written anew")
{
    SharedNotes f;
    f.startAndLook();
    const auto file = f.run->sharing.getLinksFolder().getChildFile ("Notes friends.json");
    REQUIRE (file.existsAsFile());

    for (const juce::String text : { "", "{", "[]", R"({"notes":[{"id":7}]})", R"({"notes":3})" })
    {
        CAPTURE (text);
        f.run.reset();
        REQUIRE (file.replaceWithText (text));
        auto& run = f.start (false);
        CHECK (run.describe() == juce::StringArray { "Bass?" });
        run.look();
        CHECK (run.describe() == juce::StringArray { "Note 1", "Note 2", "Bass?", "Note 3" });
    }
}
