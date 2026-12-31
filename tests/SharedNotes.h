// SPDX-License-Identifier: AGPL-3.0-or-later
// A project whose song was shared, and what listeners wrote about it on a stand-in for the sharing server (SharingStandIn.h):
// for the tests of what Phazite knows of those notes (ListenerNotesTests.cpp) and of what shows them
// (ListenerNotesLaneTests.cpp).
#pragma once

#include "SharingStandIn.h"
#include "TestHelpers.h"
#include "UiTestHelpers.h"
#include "services/ListenerNotes.h"
#include "services/Sharing.h"
#include "services/SongLinks.h"

#include <algorithm>
#include <memory>
#include <vector>

namespace phazite::test
{
// Nothing is looked for by the clock, nor listened to; or all is heard as it changes, however soon the server ends that.
constexpr ListenerNotes::Options neverLook { .lookEvery = hangTimeout, .lookAgainAfter = hangTimeout, .listenAgainAfter = 0 };
constexpr ListenerNotes::Options alwaysListen { .lookEvery = hangTimeout,
                                                .lookAgainAfter = hangTimeout,
                                                .listenAgainAfter = 1,
                                                .listenAgainAtMost = 1,
                                                .cutOffBefore = 0 };

// One run of Phazite on a computer that has shared songs.
struct NotesRun
{
    NotesRun (const SharingStandIn& server, const juce::File& folder, ListenerNotes::Options options)
        : sharing ({ .server = server.getAddress(),
                     .keyFile = folder.getSiblingFile ("Sharing key.txt"),
                     .soundsFolder = folder,
                     .waitBetween = 1,
                     .tryAgainEvery = hangTimeout }),
          links (sharing),
          notes (sharing, links, options)
    {
    }

    // As the main window tells of a project that opens, after the one before it closed.
    void open (const juce::File& project)
    {
        links.setProjectFile ({});
        links.setProjectFile (project);
        dispatchPendingMessages();
    }

    void waitUntilLooked()
    {
        REQUIRE (dispatchMessagesUntil ([this] { return ! notes.isLooking(); }));
        dispatchPendingMessages();
    }

    void look()
    {
        notes.look();
        REQUIRE (notes.isLooking());
        waitUntilLooked();
    }

    // What the notes say, in their order, those dealt with in brackets.
    juce::StringArray describe() const
    {
        juce::StringArray said;

        for (const auto& note : notes.getAll())
            said.add (note.said.isDone ? "(" + note.said.text + ")" : note.said.text);

        return said;
    }

    // Those of them that are new, by what they say.
    juce::StringArray getNew() const
    {
        juce::StringArray said;

        for (const auto& note : notes.getAll())
            if (note.isNew)
                said.add (note.said.text);

        return said;
    }

    // What is written under one, with who wrote it, and how far one of the user's own has got: "You: Which drum? (waits)".
    juce::StringArray getReplies (const juce::String& text) const
    {
        using Sent = ListenerNotes::Sent;
        const auto name = getName (text);
        juce::StringArray said;

        for (const auto& reply : notes.find (name)->said.replies)
        {
            const auto sent = notes.getSent (name, reply.id);
            said.add ((reply.isFromOwner ? "You" : reply.name) + ": " + reply.text
                      + (sent == Sent::yes      ? ""
                         : sent == Sent::notYet ? " (waits)"
                                                : " (refused)"));
        }

        return said;
    }

    ListenerNotes::Name getName (const juce::String& text) const
    {
        const auto& all = notes.getAll();
        const auto found = std::ranges::find_if (all, [&text] (const ListenerNotes::Note& note) { return note.said.text == text; });
        REQUIRE (found != all.end());
        return found->name;
    }

    void tick (const juce::String& text, bool isDone = true) { notes.setDone (getName (text), isDone); }
    void remove (const juce::String& text) { notes.remove (ListenerNotes::Note (*notes.find (getName (text)))); }

    // Writes under one as the user, whose name is August, or changes what they wrote there; its ID.
    juce::String reply (const juce::String& text, const juce::String& words, const juce::String& change = {})
    {
        return notes.reply (getName (text), words, "August", change);
    }

    // Deletes one as it is now, by its ID.
    void removeReply (const ListenerNotes::Name& note, const juce::String& reply)
    {
        const auto replies = notes.find (note)->said.replies;
        const auto known = std::ranges::find (replies, reply, &ListenerReply::id);
        notes.removeReply (note, known != replies.end() ? *known : ListenerReply { .id = reply });
    }

    Sharing sharing;
    SongLinks links;
    ListenerNotes notes;
};

// A project whose song is shared on two links: friends, who left three notes, and the band, who left one between those.
struct SharedNotes
{
    const WithWeb web;
    TemporaryFolder temp;
    SharingStandIn server;
    const juce::File folder = temp.folder.getChildFile ("Shared Songs");
    const juce::File project = makeProject ("Night Drive");
    std::unique_ptr<NotesRun> run;

    SharedNotes()
    {
        server.now = juce::Time::currentTimeMillis();
        REQUIRE (folder.getSiblingFile ("Sharing key.txt").replaceWithText (juce::String::repeatedString ("k", 43)));
        server.add ("friends", "Night Drive", -2.0, 3);
        server.add ("band", "Night Drive", -1.0, 1);
        change ("band", 0,
                [] (SharingStandIn::Note& note)
                {
                    note.bar = 2.5;
                    note.text = "Bass?";
                });

        // The run that shared them.
        NotesRun before { server, folder, neverLook };
        before.notes.setLooksByItself (false);
        before.open (project);

        for (const juce::String id : { "band", "friends" })
            before.links.addMix (makeLink (id));

        dispatchPendingMessages();
        REQUIRE (server.server.countRequests() == 0);
    }

    // The next run of Phazite, with the project open.
    NotesRun& start (bool looksByItself = true, ListenerNotes::Options options = neverLook)
    {
        run.reset();
        run = std::make_unique<NotesRun> (server, folder, options);
        run->notes.setLooksByItself (looksByItself);
        run->open (project);
        return *run;
    }

    NotesRun& startAndLook()
    {
        auto& started = start();
        started.waitUntilLooked();
        return started;
    }

    juce::File makeProject (const juce::String& name) const
    {
        const auto place = temp.folder.getChildFile (name);
        REQUIRE (place.createDirectory().wasOk());
        const auto file = place.getChildFile (name + ".phazite");
        REQUIRE (file.replaceWithText ("the song"));
        return file;
    }

    SharedLink makeLink (const juce::String& id) const
    {
        const juce::Time now (server.now);
        const auto ends = now + juce::RelativeTime::days (28.0);
        return { .id = id,
                 .page = server.getAddress() + "/s/" + id,
                 .ends = ends,
                 .mixes = { { .number = 1, .title = "Night Drive", .version = "Mix", .made = now, .ends = ends } } };
    }

    // A note of a link as its writer changes it.
    template <typename Edit>
    void change (const juce::String& link, size_t index, Edit&& edit)
    {
        auto notes = server.getNotes (link);
        REQUIRE (index < notes.size());
        edit (notes[index]);
        server.setNotes (link, std::move (notes));
    }

    // What someone else writes under a note of a link.
    void addReply (const juce::String& link, size_t index, const juce::String& id, const juce::String& text)
    {
        change (link, index,
                [&] (SharingStandIn::Note& note)
                {
                    note.replies.push_back ({ .id = id, .text = text, .name = "Ben" });
                    note.replies.back().made = server.now;
                });
    }

    // Which notes the server has as done.
    juce::StringArray getDone (const juce::String& link) const
    {
        juce::StringArray done;

        for (const auto& note : server.getNotes (link))
            if (note.isDone)
                done.add (note.id);

        return done;
    }

    size_t countLooks() const { return server.getRequests ("GET", "/notes").size(); }
    size_t countTicks() const { return server.getRequests ("PUT", "/done").size() + server.getRequests ("DELETE", "/done").size(); }
};
} // namespace phazite::test
