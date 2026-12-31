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
using phazite::ListenerReply;
using phazite::test::alwaysListen;
using phazite::test::dispatchMessagesUntil;
using phazite::test::dispatchPendingMessages;
using phazite::test::hangTimeout;
using phazite::test::livePath;
using phazite::test::NotesRun;
using phazite::test::SharedNotes;
using phazite::test::SharingStandIn;

namespace
{
struct Counter final : juce::ChangeListener
{
    void changeListenerCallback (juce::ChangeBroadcaster*) override { ++count; }
    int count = 0;
};

// What Phazite asks the server to tell of by itself, each time it does.
std::vector<juce::StringArray> getListened (const SharedNotes& f)
{
    std::vector<juce::StringArray> asked;

    for (const auto& request : f.server.getRequests ("GET"))
        if (request.path.startsWith (livePath))
            asked.push_back (phazite::test::readLinksListened (request.path));

    return asked;
}

// How often it asked for a link's notes.
size_t countLooks (const SharedNotes& f, const juce::String& link)
{
    return f.server.getRequests ("GET", "/" + link + "/notes").size();
}

// With all of it told of by the server from then on, and looked at once.
NotesRun& startAndListen (SharedNotes& f, ListenerNotes::Options options = alwaysListen)
{
    auto& run = f.start (true, options);
    REQUIRE (dispatchMessagesUntil ([&f] { return f.server.countListeners() == 1; }));
    run.waitUntilLooked();
    return run;
}

// The replies that nobody will read, as a run of Phazite tells of them: the note's ID, the words, and why.
void collectUnread (NotesRun& run, juce::StringArray& unread)
{
    run.notes.onReplyUnread = [&unread] (const ListenerNotes::Name& note, const ListenerReply& reply, const juce::String& why)
    { unread.add (note.note + ": " + reply.name + ": " + reply.text + ": " + why); };
}

// Whether nothing more is asked for while what was asked last is settled.
bool isQuiet (const SharedNotes& f)
{
    const auto before = f.countLooks();
    return ! dispatchMessagesUntil ([&f, before] { return f.countLooks() > before; }, 50);
}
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
        auto& run = f.start (true, { .lookEvery = 1, .lookAgainAfter = 0, .listenAgainAfter = 0 });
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
        auto& run = f.start (false, { .lookEvery = hangTimeout, .lookAgainAfter = 1, .listenAgainAfter = 0 });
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

//==============================================================================
TEST_CASE ("A reply is under its note at once, and its listeners see it")
{
    SharedNotes f;
    auto& run = f.startAndLook();
    const auto note = run.getName ("Note 2");
    CHECK (run.notes.whyNotReply (note).isEmpty());
    const auto id = run.reply ("Note 2", " Which\n drum? ");
    CHECK (id.isNotEmpty());
    CHECK (run.getReplies ("Note 2") == juce::StringArray { "You: Which\ndrum? (waits)" });
    CHECK (run.notes.isLooking());
    run.waitUntilLooked();
    CHECK (run.getReplies ("Note 2") == juce::StringArray { "You: Which\ndrum?" });
    CHECK (run.describe() == juce::StringArray { "Note 1", "Note 2", "Bass?", "Note 3" }); // a reply ticks nothing off
    auto there = f.server.getNotes ("friends")[1].replies;
    REQUIRE (there.size() == 1);
    CHECK (there[0].id == id);
    CHECK (there[0].text == "Which\ndrum?");
    CHECK (there[0].name == "August");

    // Someone else's comes after it, and what the user wrote can say something else, once.
    f.addReply ("friends", 1, "ben", "The snare");
    run.look();
    CHECK (run.reply ("Note 2", "Which drum?", id) == id);
    CHECK (run.getReplies ("Note 2") == juce::StringArray { "You: Which drum? (waits)", "Ben: The snare" });
    run.waitUntilLooked();
    CHECK (run.reply ("Note 2", "Which drum?", id) == id);
    CHECK_FALSE (run.notes.isLooking());
    CHECK (run.getReplies ("Note 2") == juce::StringArray { "You: Which drum?", "Ben: The snare" });
    CHECK (f.server.getRequests ("PUT", "/friends/notes/note-2/replies/" + id).size() == 2);

    // Someone else's can't: that is one more of the user's.
    const auto other = run.reply ("Note 2", "On it", "ben");
    CHECK (other.isNotEmpty());
    CHECK (other != "ben");
    run.waitUntilLooked();
    CHECK (run.getReplies ("Note 2") == juce::StringArray { "You: Which drum?", "Ben: The snare", "You: On it" });

    // Both can be deleted, for everyone.
    run.removeReply (note, "ben");
    CHECK (run.getReplies ("Note 2") == juce::StringArray { "You: Which drum?", "You: On it" });
    run.waitUntilLooked();
    run.removeReply (note, id);
    run.waitUntilLooked();
    there = f.server.getNotes ("friends")[1].replies;
    REQUIRE (there.size() == 1);
    CHECK (there[0].id == other);
    run.look();
    CHECK (run.getReplies ("Note 2") == juce::StringArray { "You: On it" });

    // Nothing comes of one that says nothing, or of a note or a reply that isn't there.
    CHECK (run.reply ("Note 2", " \n").isEmpty());
    CHECK (run.notes.reply ({ "friends", "no such note" }, "Yes", {}).isEmpty());
    CHECK (run.notes.whyNotReply ({ "friends", "no such note" }) == "The note isn't there any more.");
    run.removeReply (note, "no such reply");
    CHECK_FALSE (run.notes.isLooking());
}

TEST_CASE ("A reply is deleted as the user saw it, not what its writer has made of it since")
{
    SharedNotes f;
    f.addReply ("friends", 0, "ben", "Yes");
    auto& run = f.startAndLook();
    const auto note = run.getName ("Note 1");
    const auto seen = run.notes.find (note)->said.replies.at (0);
    f.change ("friends", 0, [] (SharingStandIn::Note& changed) { changed.replies[0].text = "No, the other one"; });

    SUBCASE ("Known by the time they said yes")
    {
        run.look();
        run.notes.removeReply (note, seen);
        CHECK_FALSE (run.notes.isLooking());
    }

    SUBCASE ("Known once the server is told")
    {
        run.notes.removeReply (note, seen);
        CHECK (run.getReplies ("Note 1").isEmpty());
        run.waitUntilLooked();
    }

    SUBCASE ("Known from what was asked just before, and the server isn't reached again since")
    {
        f.server.refusals = { { .method = "GET", .pathEnd = "/friends/notes", .status = 503, .error = "try_again", .after = 1 } };
        run.notes.look();
        run.notes.removeReply (note, seen);
        CHECK (run.getReplies ("Note 1").isEmpty());
        run.waitUntilLooked();
        CHECK (run.notes.getProblem().isNotEmpty());
        CHECK (run.getReplies ("Note 1") == juce::StringArray { "Ben: No, the other one" });
        run.look();
    }

    CHECK (run.getReplies ("Note 1") == juce::StringArray { "Ben: No, the other one" });
    CHECK (f.server.getRequests ("DELETE").empty());

    // One of their own goes, whatever it says by now.
    const auto id = run.reply ("Note 1", "Which one?");
    run.waitUntilLooked();
    const auto own = run.notes.find (note)->said.replies.at (1);
    run.reply ("Note 1", "Which?", id);
    run.waitUntilLooked();
    run.notes.removeReply (note, own);
    run.waitUntilLooked();
    CHECK (run.getReplies ("Note 1") == juce::StringArray { "Ben: No, the other one" });
    CHECK (f.server.getNotes ("friends")[0].replies.size() == 1);
}

TEST_CASE ("Replies reach the server once that can be reached, in the order they were written and each once, in the next run too")
{
    SharedNotes f;
    f.startAndLook();
    f.server.refusals = { { "GET", "/notes", 503, "try_again", 100 } };
    auto* run = &f.start (false);
    const auto first = run->reply ("Note 1", "One");
    run->waitUntilLooked();
    run->reply ("Note 1", "Two");
    run->waitUntilLooked();
    const auto third = run->reply ("Note 1", "Three");
    run->waitUntilLooked();
    CHECK (run->reply ("Note 1", "One, but better", first) == first);
    run->waitUntilLooked();
    run->removeReply (run->getName ("Note 1"), third); // which nobody has heard of
    run->waitUntilLooked();
    run->reply ("Bass?", "No, a synth");
    run->waitUntilLooked();
    const juce::StringArray waiting { "You: One, but better (waits)", "You: Two (waits)" };
    CHECK (run->getReplies ("Note 1") == juce::StringArray { waiting[1], waiting[0] });
    CHECK (f.server.getRequests ("PUT").empty());

    f.server.refusals.clear();
    run = &f.start (false);
    CHECK (run->getReplies ("Note 1") == juce::StringArray { waiting[1], waiting[0] });

    // The answer to one of them gets lost, though the server has it; and the rest wait for a better time.
    f.server.refusals = { { .method = "PUT", .pathEnd = "/replies/" + first, .error = "try_again", .takesItFirst = true } };
    run->look();
    CHECK (run->notes.getProblem().isNotEmpty());
    run->look();
    CHECK (run->notes.getProblem().isEmpty());
    CHECK (run->getReplies ("Note 1") == juce::StringArray { "You: Two", "You: One, but better" });
    CHECK (run->getReplies ("Bass?") == juce::StringArray { "You: No, a synth" });
    CHECK (f.server.getNotes ("friends")[0].replies.size() == 2);
    CHECK (f.server.getRequests ("PUT").size() == 3);
    CHECK (f.server.getRequests ("DELETE").empty());
    run->look();
    CHECK (f.server.getRequests ("PUT").size() == 3);
}

TEST_CASE ("A reply that the server won't have stays here and says so, until the user changes it or deletes it")
{
    SharedNotes f;
    auto* run = &f.startAndLook();
    f.server.refusals = { { "GET", "/notes", 503, "try_again" } };
    const auto id = run->reply ("Note 1", "Which one?");
    run->waitUntilLooked();
    f.server.refusals = { { "PUT", "/replies/" + id, 409, "too_many" } };
    juce::StringArray unread;
    collectUnread (*run, unread);
    const auto thanks = run->reply ("Note 2", "Thanks"); // written after it, and sent all the same
    run->waitUntilLooked();
    CHECK (run->getReplies ("Note 1") == juce::StringArray { "You: Which one? (refused)" });
    CHECK (run->getReplies ("Note 2") == juce::StringArray { "You: Thanks" });
    const juce::String why = "There's no room for more replies on this link.";
    CHECK (run->notes.getProblem() == why);
    CHECK (run->notes.getRefusal (run->getName ("Note 1"), id) == why);
    CHECK (run->notes.getRefusal (run->getName ("Note 2"), thanks).isEmpty());
    CHECK (unread == juce::StringArray { "note-1: August: Which one?: " + why }); // told of once

    // Nobody is asked of it again, in the next run neither, until it says something else, or the same is sent again.
    run->look();
    CHECK (run->notes.getProblem().isEmpty());
    CHECK (unread.size() == 1);
    unread.clear();
    run = &f.start();
    collectUnread (*run, unread);
    run->waitUntilLooked();
    CHECK (run->getReplies ("Note 1") == juce::StringArray { "You: Which one? (refused)" });
    CHECK (run->notes.getRefusal (run->getName ("Note 1"), id) == why);
    CHECK (unread.isEmpty());
    CHECK (f.server.getRequests ("PUT", id).size() == 1);

    SUBCASE ("The same once more")
    {
        CHECK (run->reply ("Note 1", "Which one?", id) == id);
        CHECK (run->getReplies ("Note 1") == juce::StringArray { "You: Which one? (waits)" });
        CHECK (run->notes.getRefusal (run->getName ("Note 1"), id).isEmpty());
        run->waitUntilLooked();
        CHECK (run->getReplies ("Note 1") == juce::StringArray { "You: Which one?" });
    }

    SUBCASE ("Something else")
    {
        run->reply ("Note 1", "Which?", id);
        run->waitUntilLooked();
        CHECK (run->getReplies ("Note 1") == juce::StringArray { "You: Which?" });
    }

    SUBCASE ("Deleted, of which the server need not hear")
    {
        run->removeReply (run->getName ("Note 1"), id);
        CHECK (run->getReplies ("Note 1").isEmpty());
        run->waitUntilLooked();
        run->look();
        CHECK (run->getReplies ("Note 1").isEmpty());
        CHECK (f.server.getRequests ("DELETE").empty());
    }
}

TEST_CASE ("Once a link has ended nobody would read a reply: one that waited says so, and there is no writing more")
{
    SharedNotes f;
    f.startAndLook();
    f.server.refusals = { { "PUT", {}, 503, "try_again", 100 } };
    auto* run = &f.start (false);
    const auto id = run->reply ("Note 1", "Which one?");
    run->waitUntilLooked();
    CHECK (run->getReplies ("Note 1") == juce::StringArray { "You: Which one? (waits)" });
    f.server.refusals = { { "GET", "/friends/notes", 404, "not_found", 100 } };
    juce::StringArray unread;
    collectUnread (*run, unread);
    run->look();
    CHECK (run->getReplies ("Note 1") == juce::StringArray { "You: Which one? (refused)" });
    CHECK (run->notes.getProblem().isEmpty());
    const auto note = run->getName ("Note 1");
    const juce::String why = "The link has ended, so nobody would read a reply.";
    CHECK (run->notes.getRefusal (note, id) == why);
    CHECK (unread == juce::StringArray { "note-1: August: Which one?: " + why });
    CHECK (run->notes.whyNotReply (note) == why);
    CHECK (run->notes.whyNotReply (run->getName ("Bass?")).isEmpty()); // on the band's, which is there
    CHECK (run->reply ("Note 1", "Hello?").isEmpty());
    CHECK (run->reply ("Note 1", "Which one?", id).isEmpty());

    // It stays for the user to copy, in the next run too, and goes when they delete it.
    const auto numAsked = f.server.server.countRequests();
    unread.clear();
    run = &f.start (false);
    collectUnread (*run, unread);
    run->look();
    CHECK (run->getReplies ("Note 1") == juce::StringArray { "You: Which one? (refused)" });
    CHECK (run->notes.getRefusal (note, id) == why);
    CHECK (unread.isEmpty());
    run->removeReply (note, id);
    CHECK (run->getReplies ("Note 1").isEmpty());
    CHECK (f.start (false).getReplies ("Note 1").isEmpty());
    CHECK (f.server.server.countRequests() == numAsked + 2); // for the notes of both links, as the user looked
    CHECK (f.server.getRequests ("DELETE").empty());
}

TEST_CASE ("A reply that waits as its link's end passes is asked about until the server says whether anybody will read it")
{
    SharedNotes f;
    f.startAndLook();
    f.server.refusals = { { "PUT", {}, 503, "try_again", 100 } };
    auto& run = f.start (false, { .lookEvery = hangTimeout, .lookAgainAfter = 1, .listenAgainAfter = 0 });
    juce::StringArray unread;
    collectUnread (run, unread);
    run.reply ("Note 1", "Which one?");
    run.waitUntilLooked();

    // By this computer's clock, which may be wrong.
    auto link = f.makeLink ("friends");
    link.ends = juce::Time::getCurrentTime() - juce::RelativeTime::days (1.0);
    run.links.addMix (link);
    dispatchPendingMessages();
    const auto note = run.getName ("Note 1");
    const juce::String why = "The link has ended, so nobody would read a reply.";
    CHECK (run.getReplies ("Note 1") == juce::StringArray { "You: Which one? (waits)" });
    CHECK (run.notes.whyNotReply (note) == why);
    CHECK (run.notes.canLook());
    f.server.refusals.clear();

    SUBCASE ("Nobody will: it is over")
    {
        f.server.end ("friends");
        run.look();
        CHECK (run.getReplies ("Note 1") == juce::StringArray { "You: Which one? (refused)" });
        CHECK (unread == juce::StringArray { "note-1: August: Which one?: " + why });
    }

    SUBCASE ("Somebody will, as it isn't over")
    {
        run.look();
        CHECK (run.getReplies ("Note 1") == juce::StringArray { "You: Which one?" });
        CHECK (f.server.getNotes ("friends")[0].replies.size() == 1);
        CHECK (unread.isEmpty());
    }

    SUBCASE ("Also by itself, while Phazite is in front")
    {
        run.notes.setInFront (true);
        REQUIRE (dispatchMessagesUntil ([&f] { return f.server.getNotes ("friends")[0].replies.size() == 1; }));
        run.waitUntilLooked();
    }

    // And no more after that.
    const auto numAsked = countLooks (f, "friends");
    run.look();
    CHECK (countLooks (f, "friends") == numAsked);
    CHECK (run.notes.whyNotReply (note) == why);
}

TEST_CASE ("With a note that the user deletes go the replies to it that wait")
{
    SharedNotes f;
    f.startAndLook();
    f.server.refusals = { { "GET", "/notes", 503, "try_again", 2 } };
    auto& run = f.start (false);
    juce::StringArray unread;
    collectUnread (run, unread);
    run.reply ("Note 1", "Which one?");
    run.waitUntilLooked();
    run.remove ("Note 1");
    run.waitUntilLooked();
    CHECK (f.server.getRequests ("DELETE").empty());
    run.look();
    CHECK (run.notes.getProblem().isEmpty());
    CHECK (f.server.getNotes ("friends").size() == 2);
    CHECK (f.server.getRequests ("DELETE").size() == 1);
    CHECK (f.server.getRequests ("PUT").empty());
    CHECK (unread.isEmpty());
}

TEST_CASE ("A reply whose note went before it got there is told of, once")
{
    SharedNotes f;
    f.startAndLook();
    f.server.refusals = { { "GET", "/notes", 503, "try_again" } };
    auto& run = f.start (false);
    juce::StringArray lost;
    collectUnread (run, lost);
    const auto id = run.reply ("Note 1", "Which one?");
    run.waitUntilLooked();
    REQUIRE (f.server.getRequests ("PUT").empty());
    const auto deleteFirst = [&f]
    {
        auto notes = f.server.getNotes ("friends");
        notes.erase (notes.begin());
        f.server.setNotes ("friends", std::move (notes));
    };
    juce::StringArray told { "note-1: August: Which one?: The note isn't there any more." };

    SUBCASE ("It is gone as Phazite looks")
    {
        deleteFirst();
    }

    SUBCASE ("It goes just before the reply comes, which holds up nothing after it")
    {
        f.server.refusals = { { "PUT", "/replies/" + id, 410, "note_gone" } };
        run.reply ("Note 2", "Thanks");
        run.waitUntilLooked();
        CHECK (run.notes.getProblem().isEmpty());
        CHECK (lost.isEmpty());
        CHECK (run.getReplies ("Note 1") == juce::StringArray { "You: Which one? (waits)" });
        CHECK (run.getReplies ("Note 2") == juce::StringArray { "You: Thanks" });
        deleteFirst();
    }

    SUBCASE ("And deleted by the user meanwhile, it is none")
    {
        run.removeReply (run.getName ("Note 1"), id);
        run.waitUntilLooked();
        deleteFirst();
        told.clear();
    }

    SUBCASE ("And changed while the server is asked, it is told of as it then is")
    {
        deleteFirst();
        run.notes.look();
        CHECK (run.reply ("Note 1", "Which?", id) == id);
        run.waitUntilLooked();
        told = { "note-1: August: Which?: The note isn't there any more." };
        CHECK (lost == told);
    }

    run.look();
    CHECK (run.describe() == juce::StringArray { "Note 2", "Bass?", "Note 3" });
    CHECK (lost == told);
    run.look();
    CHECK (lost == told);
    CHECK (f.start (false).describe() == juce::StringArray { "Note 2", "Bass?", "Note 3" });
}

TEST_CASE ("Of a link that leaves the song while the server is asked nothing is told, as the song has nothing of it any more")
{
    SharedNotes f;
    f.startAndLook();
    f.server.refusals = { { "GET", "/notes", 503, "try_again" } };
    auto& run = f.start (false);
    juce::StringArray lost;
    collectUnread (run, lost);
    run.reply ("Bass?", "No, a synth");
    run.waitUntilLooked();
    REQUIRE (f.server.getRequests ("PUT").empty());
    f.server.setNotes ("band", {});
    f.server.refusals = { { .method = "GET", .pathEnd = "/friends/notes", .status = 503, .error = "try_again", .holds = true } };
    const auto before = countLooks (f, "band");
    run.notes.look();

    // A song has ten links at most: with nine more the band's, which was used first, is none of its own any more.
    for (int i = 0; i < 9; ++i)
        run.links.addMix (f.makeLink ("label-" + juce::String (i)));

    phazite::test::dispatchPendingMessages();
    CHECK (run.describe() == juce::StringArray { "Note 1", "Note 2", "Note 3" });
    REQUIRE (run.notes.isLooking());
    f.server.server.release();
    run.waitUntilLooked();
    CHECK (countLooks (f, "band") > before);
    CHECK (run.describe() == juce::StringArray { "Note 1", "Note 2", "Note 3" });
    CHECK (lost.isEmpty());
}

TEST_CASE ("What the user writes while the server is asked is sent next")
{
    SharedNotes f;
    auto& run = f.startAndLook();
    f.server.refusals = { { .method = "GET", .pathEnd = "/friends/notes", .status = 503, .error = "try_again", .holds = true } };
    const auto first = run.reply ("Note 1", "One");
    REQUIRE (dispatchMessagesUntil ([&f] { return countLooks (f, "friends") == 2; }));
    run.reply ("Note 1", "Two");
    CHECK (run.reply ("Note 1", "One!", first) == first);
    f.server.server.release();
    REQUIRE (dispatchMessagesUntil ([&f] { return f.server.getNotes ("friends")[0].replies.size() == 2; }));
    run.waitUntilLooked();
    CHECK (run.getReplies ("Note 1") == juce::StringArray { "You: Two", "You: One!" });
    CHECK (f.server.getRequests ("PUT", "/replies/" + first).size() == 1);
}

//==============================================================================
TEST_CASE ("A note is new until the user has seen it, and is again once someone else has written in it")
{
    SharedNotes f;
    auto* run = &f.startAndLook();
    using News = ListenerNotes::News;
    CHECK (run->getNew() == juce::StringArray { "Note 1", "Note 2", "Bass?", "Note 3" });
    CHECK (run->notes.takeNews().size() == 4);
    CHECK (run->notes.takeNews().empty());
    CHECK (run->notes.getNumNews() == 4); // how much ever came

    // Opened, ticked off or replied to, it has been seen: in the next run too.
    run->notes.choose (run->getName ("Note 1"));
    run->tick ("Bass?");
    run->waitUntilLooked();
    run->reply ("Note 3", "Which?");
    run->waitUntilLooked();
    CHECK (run->getNew() == juce::StringArray { "Note 2" });
    run = &f.startAndLook();
    CHECK (run->getNew() == juce::StringArray { "Note 2" });
    CHECK (run->notes.takeNews().empty()); // which came before
    CHECK (run->notes.getNumNews() == 0);

    // What the user did is no news to them, nor is another name on the same words; but others' words are.
    f.change ("friends", 0, [] (SharingStandIn::Note& note) { note.name = "Mia"; });
    run->look();
    CHECK (run->notes.takeNews().empty());
    f.addReply ("band", 0, "ben", "It's a synth");
    f.change ("friends", 2, [] (SharingStandIn::Note& note) { note.text = "Louder"; });
    run->look();
    CHECK (run->getNew() == juce::StringArray { "Note 2", "Bass?", "Louder" });
    CHECK (run->notes.takeNews() == std::vector<News> { { { "band", "note-1" }, "ben" }, { { "friends", "note-3" }, {} } });
    CHECK (run->notes.getNumNews() == 2);

    // Dealt with before, it is there to look at again, and found as the next one.
    const auto& bass = *run->notes.find ({ "band", "note-1" });
    CHECK (bass.said.isDone);
    CHECK (bass.isOutstanding());
    const auto* next = run->notes.findNext (2.0, true);
    REQUIRE (next != nullptr);
    CHECK (next->said.text == "Bass?");
    CHECK (run->notes.getNumOpen() == 3);
    run->notes.choose ({ "band", "note-1" });
    CHECK (run->getNew() == juce::StringArray { "Note 2", "Louder" });

    // What comes to the one that is open is new until the user goes on from it, or opens it again.
    f.change ("band", 0, [] (SharingStandIn::Note& note) { note.replies[0].text = "It's a guitar"; });
    run->look();
    CHECK (run->getNew() == juce::StringArray { "Note 2", "Bass?", "Louder" });
    run->notes.choose ({});
    CHECK (run->getNew() == juce::StringArray { "Note 2", "Louder" });

    // One that went is no news, nor what came for a project that has closed.
    f.addReply ("band", 0, "ben-2", "Or a harp");
    run->look();
    run->remove ("Bass?");
    run->waitUntilLooked();
    CHECK (run->notes.takeNews().empty());
    run->notes.setAllDone();
    CHECK (run->getNew().isEmpty());
    run->waitUntilLooked();
    CHECK (f.start (false).getNew().isEmpty());
    f.addReply ("friends", 0, "ben", "Yes");
    f.run->look();
    f.run->open (f.makeProject ("Slow Burn"));
    CHECK (f.run->notes.takeNews().empty());
}

TEST_CASE ("What came to a note is told of once: the note itself where that is new, else the reply that came last")
{
    SharedNotes f;
    auto& run = f.startAndLook();
    using News = ListenerNotes::News;
    run.notes.takeNews();
    f.addReply ("friends", 0, "ben-1", "Yes");
    f.addReply ("friends", 0, "ben-2", "No");
    f.addReply ("band", 0, "ben-3", "A harp");
    f.change ("friends", 1, [] (SharingStandIn::Note& note) { note.text = "Quieter"; });
    run.look();
    f.addReply ("friends", 0, "ben-4", "Maybe");
    f.addReply ("friends", 1, "ben-5", "Please");
    run.look();
    const auto numNews = run.notes.getNumNews();
    run.removeReply ({ "band", "note-1" }, "ben-3"); // which is no news any more
    run.waitUntilLooked();
    CHECK (run.notes.takeNews() == std::vector<News> { { { "friends", "note-1" }, "ben-4" }, { { "friends", "note-2" }, {} } });
    CHECK (run.notes.getNumNews() == numNews);
}

//==============================================================================
TEST_CASE ("What is written on a link shows here moments later, and nobody asks in between")
{
    SharedNotes f;
    auto& run = startAndListen (f);
    CHECK (getListened (f).size() == 1);
    CHECK (getListened (f)[0].size() == 2);
    CHECK (isQuiet (f));
    CHECK (f.countLooks() == 2);

    // Only the link that has changed is asked for.
    f.change ("friends", 0, [] (SharingStandIn::Note& note) { note.text = "Louder"; });
    REQUIRE (dispatchMessagesUntil ([&run] { return run.describe().contains ("Louder"); }));
    f.addReply ("friends", 1, "ben", "The snare");
    REQUIRE (dispatchMessagesUntil ([&run] { return run.getReplies ("Note 2") == juce::StringArray { "Ben: The snare" }; }));
    CHECK (isQuiet (f));
    CHECK (countLooks (f, "band") == 1);
    CHECK (countLooks (f, "friends") == 3);

    // What the user does is told of too, and asked for once more: no more than that.
    run.tick ("Bass?");
    run.waitUntilLooked();
    CHECK (f.getDone ("band") == juce::StringArray { "note-1" });
    REQUIRE (dispatchMessagesUntil ([&f] { return countLooks (f, "band") == 3; }));
    run.waitUntilLooked();
    CHECK (isQuiet (f));
    CHECK (countLooks (f, "friends") == 3);
    CHECK (run.getNew() == juce::StringArray { "Louder", "Note 2", "Note 3" });
}

TEST_CASE ("It listens again once the server has ended that, and tells what waits as soon as it is heard of after trouble")
{
    SharedNotes f;
    auto& run = startAndListen (f);

    // The server ends it after a while, whoever listens.
    f.server.endListening();
    REQUIRE (dispatchMessagesUntil ([&f] { return getListened (f).size() == 2; }));
    CHECK (isQuiet (f));
    f.change ("band", 0, [] (SharingStandIn::Note& note) { note.text = "Bass!"; });
    REQUIRE (dispatchMessagesUntil ([&run] { return run.describe().contains ("Bass!"); }));

    // Nothing can be asked for a while: what the user wrote then goes there as soon as something can.
    f.server.refusals = { { "GET", {}, 503, "try_again", 100'000 } };
    f.server.endListening();
    run.reply ("Note 1", "Which one?");
    run.waitUntilLooked();
    CHECK (run.getReplies ("Note 1") == juce::StringArray { "You: Which one? (waits)" });
    const auto numListened = getListened (f).size();
    REQUIRE (dispatchMessagesUntil ([&f, numListened] { return getListened (f).size() > numListened + 1; }));
    f.server.refusals.clear();
    REQUIRE (dispatchMessagesUntil ([&f] { return f.server.getNotes ("friends")[0].replies.size() == 1; }));
    run.waitUntilLooked();
    CHECK (run.getReplies ("Note 1") == juce::StringArray { "You: Which one?" });
}

TEST_CASE ("A link that the server doesn't tell of is looked at by the clock, and the others aren't")
{
    SharedNotes f;
    ListenerNotes::Options often { .lookEvery = 1,
                                   .lookAgainAfter = hangTimeout,
                                   .listenAgainAfter = 1,
                                   .listenAgainAtMost = 1,
                                   .cutOffBefore = 0 };

    SUBCASE ("From the beginning")
    {
        f.server.setTellsOf ("band", false);
        auto& run = startAndListen (f, often);
        run.notes.setInFront (true);
        const auto before = countLooks (f, "band");
        REQUIRE (dispatchMessagesUntil ([&f, before] { return countLooks (f, "band") >= before + 5; }));
        CHECK (countLooks (f, "friends") == 1);

        // It does again.
        f.server.setTellsOf ("band", true);
        REQUIRE (dispatchMessagesUntil ([&f] { return isQuiet (f); }));
        CHECK (countLooks (f, "friends") == 1);
    }

    SUBCASE ("Once it stops, too")
    {
        auto& run = startAndListen (f, often);
        run.notes.setInFront (true);
        CHECK (isQuiet (f));
        f.server.setTellsOf ("band", false);
        REQUIRE (dispatchMessagesUntil ([&f] { return countLooks (f, "band") >= 5; }));
        CHECK (countLooks (f, "friends") == 1);
    }

    SUBCASE ("Not because the server says so once more")
    {
        f.server.setTellsOf ("band", false);
        auto& run = startAndListen (f); // which looks at nothing by the clock
        f.server.tellAgain();
        f.addReply ("friends", 1, "ben", "The snare"); // what it tells next
        REQUIRE (dispatchMessagesUntil ([&run] { return run.getReplies ("Note 2") == juce::StringArray { "Ben: The snare" }; }));
        CHECK (isQuiet (f));
        CHECK (countLooks (f, "band") == 1);
        CHECK (countLooks (f, "friends") == 2);
    }

    SUBCASE ("Nor where something on the way cuts that off, each time it has begun")
    {
        often.cutOffBefore = hangTimeout;
        often.listenAgainAfter = often.listenAgainAtMost = 50; // which leaves the clock time between
        f.server.setCutsOff (true);
        auto& run = f.start (true, often);
        run.notes.setInFront (true);
        REQUIRE (dispatchMessagesUntil ([&f] { return countLooks (f, "band") >= 5 && countLooks (f, "friends") >= 5; }));
    }

    SUBCASE ("And all, by a server that tells of none: it is asked for that once")
    {
        f.server.refusals = { { "GET", "?links=band%2Cfriends", 404, "not_found", 100 },
                              { "GET", "?links=friends%2Cband", 404, "not_found", 100 } };
        auto& run = f.start (true, often);
        run.notes.setInFront (true);
        REQUIRE (dispatchMessagesUntil ([&f] { return countLooks (f, "band") >= 5 && countLooks (f, "friends") >= 5; }));
        CHECK (getListened (f).size() == 1);
        CHECK (f.server.countListeners() == 0);
    }
}

TEST_CASE ("Where it can't listen it tries again after longer and longer, up to a limit")
{
    enum class Way
    {
        neverBegins, // the server has trouble
        isCutOff,    // by something on the way, as soon as it has begun
        ends         // by the server itself, once it was long enough
    };

    // How long it takes to begin so many times, in milliseconds.
    const auto listen = [] (Way way, int after, int atMost, size_t times)
    {
        SharedNotes f;
        f.server.setCutsOff (way != Way::neverBegins);

        if (way == Way::neverBegins)
            f.server.refusals = { { "GET", {}, 503, "try_again", 100'000 } };

        const auto begun = juce::Time::getMillisecondCounterHiRes();
        f.start (true, { .lookEvery = hangTimeout,
                         .lookAgainAfter = hangTimeout,
                         .listenAgainAfter = after,
                         .listenAgainAtMost = atMost,
                         .cutOffBefore = way == Way::ends ? 0 : hangTimeout });
        REQUIRE (dispatchMessagesUntil ([&] { return getListened (f).size() >= times; }));
        return juce::Time::getMillisecondCounterHiRes() - begun;
    };

    for (const auto way : { Way::neverBegins, Way::isCutOff })
    {
        CAPTURE ((int) way);

        // From half of each wait on: of 20 + 40 + 80 + 160 + 320, less what Windows' clock is off.
        const auto took = listen (way, 20, hangTimeout, 6);
        CHECK (took >= 250.0);

        // Without the limit the twentieth would come after more than four minutes.
        listen (way, 1, 2, 20);
    }

    // And as it would here, where each comes as soon as the one before did.
    listen (Way::ends, 1, hangTimeout, 20);
}

TEST_CASE ("It listens to the links of the open project that haven't ended, and only while the user has it look by itself")
{
    SharedNotes f;
    auto& run = startAndListen (f);
    const auto listensTo = [&f] (const juce::StringArray& links)
    {
        return dispatchMessagesUntil (
            [&]
            {
                const auto asked = getListened (f);
                auto last = asked.back();
                last.sort (false);
                return f.server.countListeners() == (links.isEmpty() ? 0 : 1) && (links.isEmpty() || last == links);
            });
    };

    REQUIRE (listensTo ({ "band", "friends" }));
    run.notes.setLooksByItself (false);
    CHECK (listensTo ({}));
    run.notes.setLooksByItself (true);
    CHECK (listensTo ({ "band", "friends" }));

    // One more link, as the song is shared anew; and one that ends.
    f.server.add ("label", "Night Drive", 0.0, 1);
    run.links.addMix (f.makeLink ("label"));
    CHECK (listensTo ({ "band", "friends", "label" }));
    f.server.end ("friends");
    CHECK (listensTo ({ "band", "label" }));

    // Another project: one that was never shared; and as Phazite quits.
    const auto numListened = getListened (f).size();
    run.open (f.makeProject ("Slow Burn"));
    CHECK (listensTo ({}));
    CHECK (getListened (f).size() == numListened);
    run.open (f.project);
    CHECK (listensTo ({ "band", "label" }));
    f.run.reset();
    CHECK (listensTo ({}));
}
