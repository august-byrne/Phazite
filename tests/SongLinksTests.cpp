// SPDX-License-Identifier: AGPL-3.0-or-later
// What this computer knows of the links a project's song was shared on (src/services/SongLinks.h), against a stand-in for the
// sharing server: which there are, what the server says of them, which version and which tracks their mixes were made of,
// wherever the project goes, and that the project itself holds none of it. The Export window that offers them is in
// SharingWindowsTests.cpp, and the whole window in MainWindowTests.cpp.
#include "SharingStandIn.h"
#include "TestHelpers.h"
#include "UiTestHelpers.h"
#include "services/Sharing.h"
#include "services/SongLinks.h"

#if ! JUCE_WINDOWS
    #include <sys/stat.h>
#endif

#include <cstdint>
#include <memory>
#include <tuple>
#include <utility>
#include <vector>

using phazite::SharedLink;
using phazite::SharedSong;
using phazite::SongLinks;
using phazite::TrackID;

namespace
{
// A computer that has shared songs, so that the server is asked for them, and what it keeps.
struct Computer
{
    Computer (const juce::String& server, const juce::File& f)
        : folder (f),
          keyFile (f.getSiblingFile (f.getFileName() + " key.txt"))
    {
        REQUIRE (keyFile.replaceWithText (juce::String::repeatedString ("k", 43)));
        sharing = std::make_unique<phazite::Sharing> (
            phazite::Sharing::Options { .server = server, .keyFile = keyFile, .soundsFolder = folder, .waitBetween = 1 });
        links = std::make_unique<SongLinks> (*sharing);
    }

    juce::StringArray getIDs() const
    {
        juce::StringArray ids;

        for (const auto& link : links->getLinks().links)
            ids.add (link.id);

        return ids;
    }

    juce::StringArray getVersions (int link) const
    {
        juce::StringArray versions;

        for (const auto& mix : links->getLinks().links[(size_t) link].mixes)
            versions.add (mix.version);

        return versions;
    }

    // As the main window tells of a project that opens, after the one before it closed; and of the open one as it was saved.
    juce::StringArray open (const juce::File& project) const
    {
        links->setProjectFile ({});
        links->setProjectFile (project);
        return getIDs();
    }

    juce::StringArray save (const juce::File& project) const
    {
        links->setProjectFile (project);
        return getIDs();
    }

    void askServer() const
    {
        sharing->askForLinks();
        REQUIRE (phazite::test::dispatchMessagesUntil ([this] { return ! sharing->isAsking(); }));
        phazite::test::dispatchPendingMessages();
    }

    const juce::File folder, keyFile;
    std::unique_ptr<phazite::Sharing> sharing;
    std::unique_ptr<SongLinks> links;
};

struct Fixture
{
    const phazite::test::WithWeb web;
    phazite::test::TemporaryFolder temp;
    phazite::test::SharingStandIn server;
    Computer computer { server.getAddress(), temp.folder.getChildFile ("Shared Songs") };
    const juce::File project = makeProject ("Night Drive");

    Fixture()
    {
        server.now = juce::Time::currentTimeMillis();
        computer.open (project);
    }

    juce::File makeProject (const juce::String& name) const
    {
        const auto folder = temp.folder.getChildFile (name);
        REQUIRE (folder.createDirectory().wasOk());
        const auto file = folder.getChildFile (name + ".phazite");
        REQUIRE (file.replaceWithText ("the song"));
        return file;
    }

    // A mix sent, as the sharing tells of it.
    SharedLink makeSent (const juce::String& id, int number, const juce::String& version) const
    {
        const auto now = juce::Time (juce::Time::currentTimeMillis());
        const auto ends = now + juce::RelativeTime::days (30.0);
        return { .id = id,
                 .page = server.getAddress() + "/s/" + id,
                 .ends = ends,
                 .mixes = { { .number = number, .title = "Night Drive", .version = version, .made = now, .ends = ends } } };
    }

    void send (const juce::String& id, int number = 1, const juce::String& version = "Mix")
    {
        computer.links->addMix (makeSent (id, number, version));
    }
};

// The ID of a version of the song: 64 hexadecimal digits.
juce::String makeVersion (char digit)
{
    return juce::String::repeatedString (juce::String::charToString ((juce::juce_wchar) digit), 64);
}

juce::String readID (const juce::File& project)
{
    return SongLinks::getIDFile (project).loadFileAsString();
}

juce::StringArray listFiles (const juce::File& folder)
{
    juce::StringArray names;

    for (const auto& file : folder.findChildFiles (juce::File::findFiles, true))
        names.add (file.getRelativePathFrom (folder).replaceCharacter ('\\', '/'));

    names.sort (false);
    return names;
}

struct Counter final : juce::ChangeListener
{
    void changeListenerCallback (juce::ChangeBroadcaster*) override { ++count; }
    int count = 0;
};
} // namespace

TEST_CASE ("The links a project's song was shared on are known again as it opens, the one its last mix went to first")
{
    Fixture f;
    CHECK (f.computer.getIDs().isEmpty());

    f.send ("friends");
    f.send ("band");
    f.send ("friends", 2, "Louder drums");
    CHECK (f.computer.getIDs() == juce::StringArray { "friends", "band" });
    CHECK (f.computer.getVersions (0) == juce::StringArray { "Louder drums", "Mix" });

    // The same mix told of again is still one.
    f.send ("friends", 2, "Louder drums");
    CHECK (f.computer.getVersions (0) == juce::StringArray { "Louder drums", "Mix" });

    // Of a mix without stems, whose version isn't told, nothing more is kept.
    CHECK (f.computer.sharing->getLinksFolder().getChildFile (readID (f.project) + ".json").loadFileAsString().contains (R"("mixes":[])"));

    // Another project has none of them, nor has none; this one has them again as it opens again, all that they were, also in
    // the next run of Phazite.
    const auto before = f.computer.links->getLinks();
    const auto other = f.makeProject ("Slow Burn");
    CHECK (f.computer.open (other).isEmpty());
    f.computer.open (f.project);
    CHECK (f.computer.links->getLinks() == before);
    CHECK (f.computer.open ({}).isEmpty());
    f.send ("of no project");
    CHECK (f.computer.getIDs().isEmpty());
    f.computer.open (f.project);
    CHECK (f.computer.links->getLinks() == before);
    const Computer again { f.server.getAddress(), f.computer.folder };
    again.open (f.project);
    CHECK (again.links->getLinks() == before);

    // Of many the last ten.
    for (int i = 1; i <= 12; ++i)
        f.send ("link-" + juce::String (i));

    f.computer.open (other);
    CHECK (f.computer.open (f.project).size() == 10);
    CHECK (f.computer.getIDs()[0] == "link-12");
}

TEST_CASE ("The version of the song that a mix was made of is known by the mix's number on its link, for as long as the link is")
{
    Fixture f;
    auto& links = *f.computer.links;
    const auto first = makeVersion ('1'), second = makeVersion ('2'), third = makeVersion ('3');
    f.send ("friends");
    CHECK (links.findVersion ("friends", 1).isEmpty()); // not known
    links.setVersion ("friends", 1, first);
    f.send ("friends", 2, "Louder drums");
    f.send ("band");
    links.setVersion ("band", 1, second);
    CHECK (links.findVersion ("friends", 1) == first);
    CHECK (links.findVersion ("friends", 2).isEmpty()); // not the one of the mix before it
    CHECK (links.findVersion ("band", 1) == second);

    // None of a link that isn't the song's, nor what is no version's ID or no mix's number.
    for (const auto& [link, mix, version] :
         { std::tuple ("family", 1, first), std::tuple ("friends", 2, juce::String ("Louder drums")),
           std::tuple ("friends", 2, first.toUpperCase().replace ("1", "A")), std::tuple ("friends", 0, first) })
    {
        links.setVersion (link, mix, version);
        CHECK (links.findVersion (link, mix).isEmpty());
    }

    CHECK (links.findVersion ("friends", 1) == first);

    // Another project has none of them, even on a link of the same ID; this one has them again as it opens, also in the next
    // run of Phazite, and whatever the server says of its links meanwhile.
    f.server.add ("friends", "Night Drive", 0.0, 0);
    f.computer.askServer();
    f.computer.open (f.makeProject ("Slow Burn"));
    f.send ("friends");
    CHECK (links.findVersion ("friends", 1).isEmpty());
    f.computer.open (f.project);
    CHECK (links.findVersion ("friends", 1) == first);
    const Computer again { f.server.getAddress(), f.computer.folder };
    again.open (f.project);
    CHECK (again.links->findVersion ("friends", 1) == first);
    CHECK (again.links->findVersion ("band", 1) == second);

    // A mix told of anew has its version anew.
    links.setVersion ("friends", 1, third);
    CHECK (links.findVersion ("friends", 1) == third);

    // Those of a link that isn't kept any more go with it.
    for (int i = 1; i <= 10; ++i)
        f.send ("link-" + juce::String (i));

    CHECK (links.findVersion ("friends", 1).isEmpty());
    const auto kept = f.computer.sharing->getLinksFolder().getChildFile (readID (f.project) + ".json").loadFileAsString();
    CHECK_FALSE (kept.contains (third));
    CHECK_FALSE (kept.contains (second));
}

TEST_CASE ("The track that a stem of a mix was is known by the stem's name there, for as long as the link is")
{
    Fixture f;
    auto& links = *f.computer.links;
    const auto drums = TrackID::fromRaw (7), bass = TrackID::fromRaw ((std::uint64_t (1) << 62) - 1), other = TrackID::fromRaw (11);

    // Told before the version, which the mix has then too.
    links.addMix (f.makeSent ("friends", 1, "Mix"), { { .name = "Drums", .track = drums }, { .name = "Bass", .track = bass } });
    links.setVersion ("friends", 1, makeVersion ('1'));
    links.addMix (f.makeSent ("friends", 2, "Louder"), { { .name = "Bass", .track = other } });
    f.send ("friends", 3, "Without stems");
    f.send ("band");
    const auto check = [&] (const SongLinks& known)
    {
        CHECK (known.findTrack ("friends", 1, "Drums") == drums);
        CHECK (known.findTrack ("friends", 1, "Bass") == bass);
        CHECK (known.findTrack ("friends", 2, "Bass") == other); // each mix's own
        CHECK (known.findVersion ("friends", 1) == makeVersion ('1'));

        for (const auto& [link, mix, stem] :
             { std::tuple ("friends", 1, "bass"), std::tuple ("friends", 1, ""), std::tuple ("friends", 2, "Drums"),
               std::tuple ("friends", 3, "Bass"), std::tuple ("band", 1, "Bass"), std::tuple ("family", 1, "Bass") })
        {
            CAPTURE (juce::String (link));
            CAPTURE (mix);
            CHECK_FALSE (known.findTrack (link, mix, stem).isValid());
        }
    };

    check (links);

    // Not in another project; but in this one as it opens again, also in the next run of Phazite.
    f.computer.open (f.makeProject ("Slow Burn"));
    f.send ("friends");
    CHECK_FALSE (links.findTrack ("friends", 1, "Bass").isValid());
    f.computer.open (f.project);
    check (links);
    const Computer again { f.server.getAddress(), f.computer.folder };
    again.open (f.project);
    check (*again.links);

    // A mix told of anew has its stems anew, and keeps its version.
    links.addMix (f.makeSent ("friends", 1, "Mix"), { { .name = "Bass", .track = drums } });
    CHECK (links.findTrack ("friends", 1, "Bass") == drums);
    CHECK_FALSE (links.findTrack ("friends", 1, "Drums").isValid());
    CHECK (links.findVersion ("friends", 1) == makeVersion ('1'));

    // Those of a link that isn't kept any more go with it.
    for (int i = 1; i <= 10; ++i)
        f.send ("link-" + juce::String (i));

    CHECK_FALSE (links.findTrack ("friends", 1, "Bass").isValid());
    CHECK_FALSE (f.computer.sharing->getLinksFolder().getChildFile (readID (f.project) + ".json").loadFileAsString().contains ("Bass"));
}

TEST_CASE ("Of the many mixes that a song's links had over time, the last ones' stems are kept, however many and long their names")
{
    Fixture f;
    auto& links = *f.computer.links;
    f.send ("friends");

    for (int i = 1; i <= 3; ++i)
        links.setVersion ("friends", i, makeVersion ('a'));

    // As many as a link takes, each named with as many letters as it takes, three bytes each.
    std::vector<SharedSong::Stem> stems;
    const auto letters = juce::String::repeatedString (juce::String::fromUTF8 ("\xe3\x81\x82"), phazite::maxSharedName - 3);

    for (int i = 0; i < phazite::maxSharedStems; ++i)
        stems.push_back ({ .name = letters + juce::String (100 + i), .track = TrackID::fromRaw ((std::uint64_t) i + 1) });

    for (int i = 1; i <= 52; ++i)
        links.addMix (f.makeSent ("friends", i, "Mix"), stems);

    f.computer.open ({});
    f.computer.open (f.project);
    const auto& last = stems.back();
    CHECK (links.findTrack ("friends", 52, last.name) == last.track);
    CHECK (links.findTrack ("friends", 3, last.name) == last.track);
    CHECK_FALSE (links.findTrack ("friends", 2, last.name).isValid());
    CHECK (links.findVersion ("friends", 1) == makeVersion ('a')); // which takes less room
}

TEST_CASE ("Of the many mixes that a song's links had over time, the last ones' versions are kept")
{
    Fixture f;
    f.send ("friends");
    const auto version = makeVersion ('a');

    for (int i = 1; i <= 210; ++i)
        f.computer.links->setVersion ("friends", i, version);

    f.computer.open ({});
    f.computer.open (f.project);
    CHECK (f.computer.links->findVersion ("friends", 210) == version);
    CHECK (f.computer.links->findVersion ("friends", 11) == version);
    CHECK (f.computer.links->findVersion ("friends", 10).isEmpty());
}

TEST_CASE ("A project that is passed on holds nothing of its links but an ID made at random")
{
    Fixture f;
    const auto folder = f.project.getParentDirectory();
    CHECK (listFiles (folder) == juce::StringArray { "Night Drive.phazite" }); // nothing for a song that was never shared
    f.send ("friends");
    f.send ("band");
    f.computer.links->setVersion ("band", 1, makeVersion ('1'));
    f.computer.askServer();
    CHECK (listFiles (folder) == juce::StringArray { "Night Drive.phazite", "Renders/Shared song.id" });
    const auto id = readID (f.project);
    CHECK (id.length() == 32);
    CHECK (id.containsOnly ("0123456789abcdef"));

    // Whoever gets it has none of them, and shares it on links of their own.
    const Computer theirs { f.server.getAddress(), f.temp.folder.getChildFile ("Their Shared Songs") };
    CHECK (theirs.open (f.project).isEmpty());
    theirs.links->addMix (f.makeSent ("theirs", 1, "Mix"));
    CHECK (readID (f.project) == id);
    CHECK (f.computer.getIDs() == juce::StringArray { "band", "friends" });
    f.computer.open ({});
    CHECK (f.computer.open (f.project) == juce::StringArray { "band", "friends" });
    CHECK (theirs.getIDs() == juce::StringArray { "theirs" });

#if ! JUCE_WINDOWS
    // Nor does anyone else on this computer read them (on Windows the folder is one of the user's own data).
    struct stat info = {};
    REQUIRE (::stat (f.computer.sharing->getLinksFolder().getFullPathName().toRawUTF8(), &info) == 0);
    CHECK ((info.st_mode & 0777) == 0700);
#endif
}

TEST_CASE ("A project that was moved or renamed keeps its links, and a copy of one has its own from then on")
{
    Fixture f;
    f.send ("friends");
    const auto version = makeVersion ('1'), copysVersion = makeVersion ('2');
    f.computer.links->setVersion ("friends", 1, version);
    const auto id = readID (f.project);

    // Renamed, as in the file explorer.
    const auto moved = f.temp.folder.getChildFile ("Night Ride").getChildFile ("Night Ride.phazite");
    REQUIRE (f.project.getParentDirectory().moveFileTo (moved.getParentDirectory()));
    REQUIRE (moved.getSiblingFile (f.project.getFileName()).moveFileTo (moved));
    CHECK (f.computer.open (moved) == juce::StringArray { "friends" });
    const auto movedsID = readID (moved);
    CHECK (movedsID.length() == 32);
    CHECK (movedsID != id); // which a copy that is still there would have
    CHECK (f.computer.open (moved) == juce::StringArray { "friends" });
    CHECK (readID (moved) == movedsID);
    CHECK (f.computer.links->findVersion ("friends", 1) == version);

    // A copy, as Save As makes one: the same links at first.
    const auto copy = f.temp.folder.getChildFile ("Sad Night").getChildFile ("Sad Night.phazite");
    REQUIRE (moved.getParentDirectory().copyDirectoryTo (copy.getParentDirectory()));
    REQUIRE (copy.getSiblingFile (moved.getFileName()).moveFileTo (copy));
    CHECK (f.computer.open (copy) == juce::StringArray { "friends" });
    const auto copysID = readID (copy);
    CHECK (copysID.length() == 32);
    CHECK (copysID != movedsID);
    CHECK (readID (moved) == movedsID);
    CHECK (f.computer.links->findVersion ("friends", 1) == version);

    // Then what the one is shared on is none of the other's, wherever either goes.
    f.send ("family");
    f.computer.links->setVersion ("friends", 2, copysVersion);
    CHECK (f.computer.open (moved) == juce::StringArray { "friends" });
    CHECK (f.computer.links->findVersion ("friends", 2).isEmpty());
    f.send ("band");
    CHECK (f.computer.open (copy) == juce::StringArray { "family", "friends" });
    const auto movedAgain = f.temp.folder.getChildFile ("Elsewhere").getChildFile (moved.getFileName());
    REQUIRE (moved.getParentDirectory().moveFileTo (movedAgain.getParentDirectory()));
    CHECK (f.computer.open (movedAgain) == juce::StringArray { "band", "friends" });
    CHECK (f.computer.open (copy) == juce::StringArray { "family", "friends" });
    CHECK (readID (copy) == copysID);
    CHECK (f.computer.links->findVersion ("friends", 2) == copysVersion);
}

TEST_CASE ("A new project where a shared one was has none of its links, and a folder that went isn't made again")
{
    Fixture f;
    f.send ("friends");
    REQUIRE (f.project.getParentDirectory().deleteRecursively());
    CHECK (f.makeProject ("Night Drive") == f.project);
    CHECK (f.computer.open (f.project).isEmpty());

    REQUIRE (f.project.getParentDirectory().deleteRecursively());
    f.send ("band");
    CHECK (f.computer.getIDs() == juce::StringArray { "band" });
    CHECK_FALSE (f.project.getParentDirectory().exists());
}

TEST_CASE ("A new project's first save takes its links along, and leaves no ID where it began")
{
    Fixture f;
    f.send ("friends");
    f.computer.links->setVersion ("friends", 1, makeVersion ('1'));
    const auto id = readID (f.project);
    const auto saved = f.temp.folder.getChildFile ("Projects").getChildFile ("Night Ride").getChildFile ("Night Ride.phazite");
    REQUIRE (saved.getParentDirectory().createDirectory().wasOk());

    SUBCASE ("Which took its Renders folder along")
    {
        REQUIRE (f.project.getSiblingFile ("Renders").copyDirectoryTo (saved.getSiblingFile ("Renders")));
        CHECK (f.computer.save (saved) == juce::StringArray { "friends" });
    }

    SUBCASE ("Whose list of what to take along was made before the song was shared")
    {
        CHECK (f.computer.save (saved) == juce::StringArray { "friends" });
    }

    CHECK (readID (saved) == id);
    CHECK_FALSE (SongLinks::getIDFile (f.project).exists()); // or it would seem to have something worth opening again
    f.send ("band");
    CHECK (f.computer.save (saved) == juce::StringArray { "band", "friends" });
    CHECK (f.computer.open (saved) == juce::StringArray { "band", "friends" });
    CHECK (readID (saved) == id); // it is known to be here now
    CHECK (f.computer.links->findVersion ("friends", 1) == makeVersion ('1'));

    // Moved to another name in the same folder it keeps that ID.
    const auto beside = saved.getSiblingFile ("Night Ride 2.phazite");
    CHECK (f.computer.save (beside) == juce::StringArray { "band", "friends" });
    CHECK (readID (beside) == id);

    // One that was never shared is given nothing.
    const auto other = f.makeProject ("Slow Burn");
    CHECK (f.computer.open (other).isEmpty());
    CHECK (f.computer.save (other.getSiblingFile ("Slow Burn 2.phazite")).isEmpty());
    CHECK (listFiles (other.getParentDirectory()) == juce::StringArray { "Slow Burn.phazite" });
}

TEST_CASE ("The links of a project whose folder can't hold an ID are known until it closes, or is saved where one can be")
{
    Fixture f;
    const auto renders = f.project.getSiblingFile ("Renders");
    REQUIRE (renders.replaceWithText ("a file in its place"));
    f.send ("friends");
    CHECK (f.computer.save (f.project) == juce::StringArray { "friends" });
    f.send ("band");
    f.computer.askServer();
    CHECK (f.computer.save (f.project) == juce::StringArray { "band", "friends" });
    CHECK_FALSE (f.computer.sharing->getLinksFolder().exists()); // nothing would find them again

    const auto saved = f.temp.folder.getChildFile ("Night Ride").getChildFile ("Night Ride.phazite");
    REQUIRE (saved.getParentDirectory().createDirectory().wasOk());
    CHECK (f.computer.save (saved) == juce::StringArray { "band", "friends" });
    CHECK (f.computer.open (saved) == juce::StringArray { "band", "friends" });
    CHECK (f.computer.open (f.project).isEmpty());
}

TEST_CASE ("A project that came with the ID of another computer's shares nothing with a copy of it")
{
    // Whoever passed it on had shared it.
    Fixture f;
    const auto id = juce::String::repeatedString ("a", 32);
    REQUIRE (SongLinks::getIDFile (f.project).getParentDirectory().createDirectory().wasOk());
    REQUIRE (SongLinks::getIDFile (f.project).replaceWithText (id));
    CHECK (f.computer.open (f.project).isEmpty());
    CHECK (readID (f.project) == id);

    const auto copy = f.temp.folder.getChildFile ("Slow Burn").getChildFile ("Slow Burn.phazite");
    REQUIRE (f.project.getParentDirectory().copyDirectoryTo (copy.getParentDirectory()));
    REQUIRE (copy.getSiblingFile (f.project.getFileName()).moveFileTo (copy));
    CHECK (f.computer.open (copy).isEmpty());
    f.send ("band");
    CHECK (f.computer.open (f.project).isEmpty());
    f.send ("friends");
    CHECK (f.computer.open (copy) == juce::StringArray { "band" });
    CHECK (f.computer.open (f.project) == juce::StringArray { "friends" });
}

TEST_CASE ("What the server says of a project's links is known from then on, and those that it doesn't have stay as they were")
{
    Fixture f;
    f.server.add ("night", "Night Drive", 0.0, 3);
    f.server.add ("other", "Slow Burn", 0.0, 1);
    f.send ("gone");
    f.send ("night");
    CHECK (f.computer.links->getLinks().mostMixes == 0); // not said yet
    const auto gone = f.computer.links->getLinks().links[1];
    Counter changes;
    phazite::test::dispatchPendingMessages();
    f.computer.links->addChangeListener (&changes);

    f.computer.askServer();
    CHECK (changes.count == 1);
    CHECK (f.computer.getIDs() == juce::StringArray { "night", "gone" }); // none of another song
    CHECK (f.computer.links->getLinks().links[0].notes == 3);
    CHECK (f.computer.links->getLinks().links[1] == gone);
    CHECK (f.computer.links->getLinks().mostMixes == 5);
    const auto now = f.computer.links->getLinks();
    f.computer.open ({});
    f.computer.open (f.project);
    CHECK (f.computer.links->getLinks() == now);

    // Asked again, with nothing new, or the project saved where it is: nothing is told, and nothing written.
    phazite::test::dispatchPendingMessages();
    changes.count = 0;
    const auto kept = f.computer.sharing->getLinksFolder().getChildFile (readID (f.project) + ".json");
    REQUIRE (kept.setLastModificationTime (juce::Time (phazite::test::firstDay)));
    f.computer.askServer();
    f.computer.save (f.project);
    phazite::test::dispatchPendingMessages();
    CHECK (changes.count == 0);
    CHECK (kept.getLastModificationTime() == juce::Time (phazite::test::firstDay));

    // A mix sent anew keeps the notes counted; and a server that can't say changes nothing.
    f.send ("night", 2, "Softer");
    CHECK (f.computer.links->getLinks().links[0].notes == 3);
    CHECK (f.computer.links->getLinks().links[0].openNotes == 3);
    const auto withTwo = f.computer.links->getLinks();
    f.server.refusals = { { "GET", "/links", 503, "try_again", 1 } };
    f.computer.askServer();
    CHECK (f.computer.links->getLinks() == withTwo);
    f.computer.links->removeChangeListener (&changes);

    // How many mixes a link holds is known with another project's first one too, without the server being asked again.
    f.computer.open (f.makeProject ("Slow Burn"));
    f.send ("other", 2, "Softer");
    CHECK (f.computer.links->getLinks().mostMixes == 5);
}

TEST_CASE ("Links that lead elsewhere, a file of them that can't be read and an ID that is none give no links")
{
    Fixture f;
    f.send ("night");
    const auto id = readID (f.project);
    const auto kept = f.computer.sharing->getLinksFolder().getChildFile (id + ".json");
    const auto good = kept.loadFileAsString();
    const auto readAgain = [&] (const juce::String& text)
    {
        f.computer.open ({});
        REQUIRE (kept.replaceWithText (text));
        return f.computer.open (f.project);
    };

    CHECK (readAgain (good) == juce::StringArray { "night" });
    CHECK (readAgain (good.replace (f.server.getAddress(), "https://example.com")).isEmpty());
    CHECK (readAgain (good.dropLastCharacters (1)).isEmpty());
    CHECK (readAgain ({}).isEmpty());
    CHECK (readAgain (good + juce::String::repeatedString (" ", 1024 * 1024)).isEmpty()); // more than any song has
    CHECK (kept.getSize() > 1024 * 1024);                                                 // left as it was

    // Of the mixes' versions, each that reads: a damaged one takes nothing else along.
    f.computer.open ({});
    REQUIRE (kept.replaceWithText (good));
    f.computer.open (f.project);
    f.computer.links->setVersion ("night", 1, makeVersion ('1'));
    f.computer.links->setVersion ("night", 2, makeVersion ('2'));
    const auto withVersions = kept.loadFileAsString();
    REQUIRE (withVersions.contains (makeVersion ('1')));

    for (const auto& [now, then] :
         { std::pair (makeVersion ('1'), juce::String ("Louder drums")), std::pair (makeVersion ('1'), makeVersion ('g')),
           std::pair ('"' + makeVersion ('1') + '"', juce::String ("[1]")),
           std::pair (juce::String ("\"mix\":1"), juce::String ("\"mix\":-1")),
           std::pair (juce::String ("\"mix\":1"), juce::String ("\"mix\":4294967297")),
           std::pair (juce::String ("\"mix\":1"), juce::String ("\"mix\":\"1\"")) })
    {
        CAPTURE (then);
        REQUIRE (withVersions.contains (now));
        CHECK (readAgain (withVersions.replace (now, then)) == juce::StringArray { "night" });
        CHECK (f.computer.links->findVersion ("night", 1).isEmpty());
        CHECK (f.computer.links->findVersion ("night", 2) == makeVersion ('2'));
    }

    // And of a mix's stems, each that reads.
    f.computer.open ({});
    REQUIRE (kept.replaceWithText (good));
    f.computer.open (f.project);
    f.computer.links->addMix (f.makeSent ("night", 2, "Mix 2"),
                              { { .name = "Bass", .track = TrackID::fromRaw (7) }, { .name = "Drums", .track = TrackID::fromRaw (8) } });
    const auto withStems = kept.loadFileAsString();

    for (const auto& [now, then] :
         { std::pair ("\"track\":7", "\"track\":0"), std::pair ("\"track\":7", "\"track\":-7"), std::pair ("\"track\":7", "\"track\":7.5"),
           std::pair ("\"track\":7", "\"track\":\"7\""), std::pair ("\"Bass\"", "[]"), std::pair ("\"Bass\"", "\"\"") })
    {
        CAPTURE (juce::String (then));
        REQUIRE (withStems.contains (now));
        CHECK (readAgain (withStems.replace (now, then)) == juce::StringArray { "night" });
        CHECK_FALSE (f.computer.links->findTrack ("night", 2, "Bass").isValid());
        CHECK_FALSE (f.computer.links->findTrack ("night", 2, {}).isValid());
        CHECK (f.computer.links->findTrack ("night", 2, "Drums") == TrackID::fromRaw (8));
    }

    REQUIRE (withStems.contains ("\"track\":8}]"));
    CHECK (readAgain (withStems.replace ("\"stems\":[{\"", "\"stems\":{\"any\":[{\"").replace ("\"track\":8}]", "\"track\":8}]}"))
           == juce::StringArray { "night" });
    CHECK_FALSE (f.computer.links->findTrack ("night", 2, "Drums").isValid()); // no list of them

    // The next mix takes a file's place.
    CHECK (readAgain ("nothing").isEmpty());
    f.send ("band");
    f.computer.open ({});
    CHECK (f.computer.open (f.project) == juce::StringArray { "band" });
    CHECK (readID (f.project) == id);

    // A place that is none, as a damaged file may name one, is as if the project was moved here.
    CHECK (readAgain (good.replace (f.temp.folder.getFullPathName().replace ("\\", "\\\\"), "nowhere")) == juce::StringArray { "night" });
    CHECK (readID (f.project) != id);

    // A project from someone else can hold anything in its ID's place, which names no file here.
    for (const auto length : { 0, 6, 29 })
    {
        CAPTURE (length);
        const auto name = juce::String::repeatedString ("s", length);
        REQUIRE (f.computer.folder.getChildFile (name + ".json").replaceWithText (good));
        f.computer.open ({});
        REQUIRE (SongLinks::getIDFile (f.project).replaceWithText ("../" + name));
        CHECK (f.computer.open (f.project).isEmpty());
    }

    f.send ("family");
    CHECK (readID (f.project).length() == 32);
    CHECK (readID (f.project) != id);
}
