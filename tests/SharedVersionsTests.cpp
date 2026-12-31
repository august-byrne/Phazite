// SPDX-License-Identifier: AGPL-3.0-or-later
// Which version of the song each mix sent to a share link is (src/services/SharedVersions.h): the one the song is as Share is
// clicked, saved for the mix where the song has changes, and known by the mix's number once that has arrived. What this
// computer keeps of it is in SongLinksTests.cpp, the click itself in SharingWindowsTests.cpp and MainWindowTests.cpp, and the
// way from a listener's note back to it in ListenerNotesLaneTests.cpp.
#include "EnginePlayback.h"
#include "TestHelpers.h"
#include "TestSong.h"
#include "UiTestHelpers.h"
#include "devices/synth/Synth.h"
#include "model/arrangement/PlaylistModel.h"
#include "model/arrangement/TimelineModel.h"
#include "model/arrangement/internal/Tracks.h"
#include "model/automation/AutomationModel.h"
#include "model/base/WholeFile.h"
#include "model/commands/internal/Undo.h"
#include "model/mixer/MixerModel.h"
#include "model/project/internal/Project.h"
#include "model/project/internal/ProjectContext.h"
#include "model/transport/TransportModel.h"
#include "model/versions/VersionsModel.h"
#include "model/versions/internal/VersionHistory.h"
#include "player/engine/internal/LiveInput.h"
#include "player/playback/internal/PlaybackSession.h"
#include "player/transport/RecordingModel.h"
#include "services/SharedVersions.h"
#include "services/Sharing.h"
#include "services/SongLinks.h"

#include <atomic>
#include <functional>
#include <optional>
#include <utility>

using phazite::SharedVersions;

namespace
{
using namespace phazite::test;

// What the versions' own thread does, held while this lives: what it writes, or what it reads.
struct Held
{
    explicit Held (std::atomic<bool>& what)
        : flag (what)
    {
        flag = true;
    }

    ~Held() { flag = false; }

    std::atomic<bool>& flag;
};

// What the Versions view's field held whenever the versions told of something, once each: its name and its note.
struct FieldWatcher final : private phazite::ProjectContext::Listener
{
    explicit FieldWatcher (phazite::ProjectContext& c)
        : context (c)
    {
        context.addListener (this);
    }

    ~FieldWatcher() override { context.removeListener (this); }

    void projectChanged() override {}

    void versionsChanged() override
    {
        seen.addIfNotAlreadyThere (phazite::getVersionDraftName (context) + "/" + phazite::getVersionDraftNote (context));
    }

    phazite::ProjectContext& context;
    juce::StringArray seen;
};

// A project open as in the app, whose song is shared: only what is asked of the versions, and what is told of the links.
struct Sharer
{
    Sharer() { links.setProjectFile (song.getProject().getFile()); }

    TemporaryFolder temp;
    TestSong song;
    phazite::ProjectContext& context = song.context;
    phazite::Sharing sharing { { .server = "https://share.example.com",
                                 .keyFile = temp.folder.getChildFile ("Sharing key.txt"),
                                 .soundsFolder = temp.folder.getChildFile ("Shared Songs"),
                                 .waitBetween = 1 } };
    phazite::SongLinks links { sharing };
    std::optional<SharedVersions> versions { std::in_place, context, links };

    // The click on Share, after which the song's sound is made, at once.
    void click (const juce::String& mix)
    {
        auto made = 0;
        versions->take (mix,
                        [this, &made] (bool go)
                        {
                            made += go ? 1 : 100;
                            CHECK (phazite::getOpenVersion (context).isEmpty());
                        });
        REQUIRE (made == 1);
    }

    // The mix is on its link, which the song's links are told of first.
    void arrive (int number = 1, const juce::String& link = "friends")
    {
        const auto now = juce::Time::getCurrentTime();
        const auto ends = now + juce::RelativeTime::days (30.0);
        const phazite::SharedLink sent { .id = link,
                                         .page = "https://share.example.com/s/" + link,
                                         .ends = ends,
                                         .mixes = { { .number = number, .title = "Song", .version = "Mix", .made = now, .ends = ends } } };
        links.addMix (sent);
        versions->sent (sent);
    }

    juce::String find (int number = 1, const juce::String& link = "friends") const { return links.findVersion (link, number); }
    juce::String getBase() const { return phazite::getBaseVersion (context)->id; }
    int countVersions() const { return (int) phazite::getVersions (context).size(); }

    void waitForVersions()
    {
        REQUIRE (waitForVersionHistory (context));
        dispatchPendingMessages();
    }

    juce::StringArray getTracks() const
    {
        juce::StringArray names;

        for (const auto track : phazite::getAllPlaylistTracks (context))
            names.add (phazite::getTrackName (*phazite::findSong (context), track));

        return names;
    }

    // The version the user saves by hand.
    juce::String save (const juce::String& name)
    {
        std::optional<juce::Result> result;
        REQUIRE (phazite::saveVersionWith (context, name, {}, {}, [&result] (juce::Result r) { result = r; }));
        REQUIRE (dispatchMessagesUntil ([&result] { return result.has_value(); }, versionHistoryTimeout));
        REQUIRE (result->wasOk());
        waitForVersions();
        return getBase();
    }
};
} // namespace

TEST_CASE ("A mix of a song that is one of its versions is that one, and none is saved for it")
{
    Sharer s;
    const auto before = s.countVersions();
    s.click ("Mix");
    s.arrive();
    CHECK (s.find() == s.getBase());
    s.waitForVersions();
    CHECK (s.countVersions() == before);
    CHECK_FALSE (s.song.getProject().hasUnsavedChanges());

    // The next mix of it is the same one, wherever it goes.
    s.click ("Mix 2");
    s.arrive (2);
    s.click ("Mix");
    s.arrive (1, "band");
    CHECK (s.find (2) == s.getBase());
    CHECK (s.find (1, "band") == s.getBase());
    s.waitForVersions();
    CHECK (s.countVersions() == before);
}

TEST_CASE ("A mix of a song with changes is a version saved for it, named as the mix is, with the song as it was at the click")
{
    Sharer s;
    const auto before = s.countVersions();
    const auto base = s.getBase();
    s.song.addTrack ("Bass");
    const auto shared = s.getTracks();
    s.click ("Louder drums");
    s.song.addTrack ("Keys"); // while the sound is made and sent
    s.arrive();
    s.waitForVersions();

    const auto saved = phazite::getLastVersion (s.context);
    REQUIRE (saved.has_value());
    CHECK (saved->id != base);
    CHECK (s.countVersions() == before + 1);
    CHECK (s.find() == saved->id);
    CHECK (saved->name == "Louder drums");
    CHECK (saved->hasOwnName);
    CHECK (saved->note == "Saved when Share was clicked.");
    CHECK (saved->madeBy.isEmpty());

    // The song itself stays as it is, with what was changed since.
    CHECK (s.getTracks().contains ("Keys"));
    CHECK (phazite::countChanges (withChangesIn (s.context)) > 0);
    REQUIRE (finished (s.context, [&] { return phazite::openVersion (s.context, saved->id, s.song.save); }));
    CHECK (s.getTracks() == shared);
    CHECK (phazite::backToNow (s.context));
}

TEST_CASE ("The version of a mix is known once both are there, the mix on its link and the version, whichever comes last")
{
    Sharer s;
    s.song.addTrack ("Bass");

    {
        const Held held (phazite::VersionHistory::holdWritesForTests);
        s.click ("Mix");
        s.arrive();
        dispatchPendingMessages();
        CHECK (s.find().isEmpty());
    }

    s.waitForVersions();
    CHECK (s.find() == s.getBase());

    s.song.addTrack ("Keys");
    s.click ("Mix 2");
    s.waitForVersions();
    CHECK (s.find (2).isEmpty());
    s.arrive (2);
    CHECK (s.find (2) == s.getBase());
    CHECK (s.find (1) != s.find (2));
}

TEST_CASE ("A song shared once its change was taken back is the version it was, and what was typed for the next version stays")
{
    for (const auto* typed : { "", "Verse 2" })
    {
        CAPTURE (juce::String (typed));
        Sharer s;
        const auto before = s.countVersions();
        const auto base = s.getBase();
        phazite::setVersionDraft (s.context, typed, {});
        FieldWatcher field { s.context };
        s.song.setVolume (s.song.firstTrack, -6.0f);
        phazite::undo (*phazite::findSong (s.context));
        REQUIRE (phazite::mayHaveChangesSinceLastVersion (s.context)); // as long as nobody has looked
        s.click ("Mix");
        s.arrive();
        s.waitForVersions();
        CHECK (s.find() == base);
        CHECK (s.countVersions() == before);
        CHECK (phazite::getSaveProblem (s.context).isEmpty()); // that nothing changed is no answer to who asked for no version

        // Nor does a version saved for a mix take it.
        s.song.addTrack ("Keys");
        s.click ("Mix 2");
        s.arrive (2);
        s.waitForVersions();
        CHECK (phazite::getLastVersion (s.context)->name == "Mix 2");
        CHECK (s.find (2) == phazite::getLastVersion (s.context)->id);

        // Nor one that can't be written, as on a full disk, which is said.
        s.song.addTrack ("Drums");

        {
            const phazite::WholeFileHook full ([] (const juce::File& file) { return ! file.hasFileExtension ("pack"); });
            s.click ("Mix 3");
            s.arrive (3);
            s.waitForVersions();
        }

        CHECK (s.find (3).isEmpty());
        CHECK (phazite::getLastVersion (s.context)->name == "Mix 2");
        CHECK (phazite::getSaveProblem (s.context).isNotEmpty());
        CHECK (field.seen.joinIntoString (", ") == juce::String (typed) + "/");
    }
}

TEST_CASE ("A song shared while a version of it is being saved waits for that, and is that one unless it changed before or since")
{
    enum class Changes
    {
        never,
        beforeTheClick,
        afterTheClick
    };

    for (const auto changes : { Changes::never, Changes::beforeTheClick, Changes::afterTheClick })
    {
        CAPTURE ((int) changes);
        Sharer s;
        const auto before = s.countVersions();
        s.song.addTrack ("Bass");
        std::optional<Held> held { std::in_place, phazite::VersionHistory::holdWritesForTests };
        REQUIRE (phazite::saveVersionWith (s.context, "Verse 2", {}, {}));
        REQUIRE (phazite::isSavingVersion (s.context));

        if (changes == Changes::beforeTheClick)
            s.song.addTrack ("Keys");

        const auto shared = s.getTracks();
        s.click ("Mix");
        s.arrive();

        if (changes == Changes::afterTheClick)
            s.song.addTrack ("Keys");

        held.reset();
        s.waitForVersions();
        s.waitForVersions(); // the one saved for the mix after it, if any
        const auto versions = phazite::getVersions (s.context);
        CHECK ((int) versions.size() == before + (changes == Changes::beforeTheClick ? 2 : 1));
        CHECK (versions.front().name == (changes == Changes::beforeTheClick ? "Mix" : "Verse 2"));

        if (changes == Changes::afterTheClick)
        {
            CHECK (s.find().isEmpty()); // the song that was shared is in no version
            continue;
        }

        CHECK (s.find() == versions.front().id);
        s.song.addTrack ("Drums");
        REQUIRE (finished (s.context, [&] { return phazite::openVersion (s.context, s.find(), s.song.save); }));
        CHECK (s.getTracks() == shared);
    }
}

TEST_CASE ("A song shared as its project opens is its version, once its versions are read")
{
    Sharer s;
    const auto base = s.getBase();

    {
        const Held held (phazite::VersionHistory::holdReadsForTests);
        s.song.reopen();
        REQUIRE (phazite::isReadingVersions (s.context));
        s.click ("Mix");
        s.arrive();
        CHECK (s.find().isEmpty());
    }

    s.waitForVersions();
    s.waitForVersions();
    CHECK (s.find() == base);
}

TEST_CASE ("A song that plays stops as its mix is taken, whose version has the automation that it was writing")
{
    Sharer s;
    const auto track = s.song.firstTrack;
    s.song.setTempo (120.0);
    s.song.addMidiClip (track, 0.0, 16.0);
    phazite::setAutomationMode (s.context, track, phazite::AutomationMode::latch);
    const auto before = s.save ("Before");
    const auto getPoints = [&s, track] { return phazite::getAutomationPoints (s.context, s.song.getPanParameter (track)); };

    phazite::test::EnginePlayback playback;
    auto pan = phazite::getPan (s.context, track);
    s.song.run ("transport.playStop");
    playback.play (0.5);
    pan.setValue (-0.5f);
    playback.play (1.0);
    CHECK (getPoints().empty());
    s.click ("Mix");
    CHECK_FALSE (phazite::isPlaying (s.context));
    CHECK (phazite::getPlayheadBeat (s.context).inBeats() == doctest::Approx (0.0)); // as Stop puts it back
    const auto written = getPoints().size();
    CHECK (written >= 2);
    s.arrive();
    s.waitForVersions();
    CHECK (s.getBase() != before);
    CHECK (s.find() == s.getBase());

    // Once that is undone, the song is another one, and its mix's version has it still.
    phazite::undo (*phazite::findSong (s.context));
    REQUIRE (getPoints().empty());
    REQUIRE (finished (s.context, [&] { return phazite::openVersion (s.context, s.find(), s.song.save); }));
    CHECK (getPoints().size() == written);
}

TEST_CASE ("A song that records goes on, as it can't be shared, and no version is saved for that")
{
    Sharer s;
    s.song.setInstrument (s.song.firstTrack, phazite::devices::Synth::typeID);
    phazite::test::EnginePlayback playback;
    phazite::routeLiveMidiInput (*phazite::findSong (s.context));
    playback.play (0.01);
    s.song.setSwitch ("transport.countIn", false);
    s.song.run ("transport.record");
    REQUIRE (phazite::isRecording (s.context));
    const auto before = s.countVersions();
    s.click ("Mix");
    s.waitForVersions();
    CHECK (phazite::isRecording (s.context));
    CHECK (s.countVersions() == before);
    s.song.run ("transport.record");
}

TEST_CASE ("A song whose changes were shared and never saved opens as its file has it, and the mix's version is there still")
{
    Sharer s;
    const auto before = s.countVersions();
    s.song.addTrack ("Bass");
    s.click ("Mix");
    s.arrive();
    s.waitForVersions();
    const auto mix = s.find();
    REQUIRE (s.countVersions() == before + 1);
    CHECK (s.song.getProject().hasUnsavedChanges()); // Share saves no project

    REQUIRE (s.song.reopenAs (TestSong::Reopening::withoutSaving));
    s.waitForVersions();
    CHECK_FALSE (s.getTracks().contains ("Bass"));
    CHECK (phazite::countNewerVersions (s.context) == 1); // which the Versions view offers to take
    CHECK (s.find() == mix);
    REQUIRE (finished (s.context, [&] { return phazite::openVersion (s.context, mix, s.song.save); }));
    CHECK (s.getTracks().contains ("Bass"));
    REQUIRE (phazite::backToNow (s.context));

    // Until it has taken them, no version can be saved of it: a mix of it with changes is shared without one.
    withChangesIn (s.context);
    CHECK (s.versions->canTake());
    s.song.addTrack ("Keys");
    CHECK_FALSE (s.versions->canTake());
    s.click ("Mix 2");
    s.arrive (2);
    s.waitForVersions();
    CHECK (s.find (2).isEmpty());
    CHECK (s.countVersions() == before + 1);
}

TEST_CASE ("Whether the project would keep the version of a mix is known before its song is shared")
{
    phazite::ProjectContext context { getEngineContext() };
    const auto song = phazite::createSong();
    phazite::setSong (context, song.get());
    Sharer s;
    CHECK_FALSE ((SharedVersions { context, s.links }.canTake())); // of no project
    phazite::setSong (context, nullptr);

    // As it is a version, and with changes, which are saved as one; also while its versions are still being read, or saved.
    CHECK (s.versions->canTake());
    s.song.addTrack ("Bass");
    CHECK (s.versions->canTake());

    {
        const Held held (phazite::VersionHistory::holdWritesForTests);
        REQUIRE (phazite::saveVersionWith (s.context, "Verse 2", {}, {}));
        s.song.addTrack ("Keys");
        CHECK (s.versions->canTake());
    }

    s.waitForVersions();

    {
        const Held held (phazite::VersionHistory::holdReadsForTests);
        s.song.reopen();
        REQUIRE (phazite::isReadingVersions (s.context));
        CHECK (s.versions->canTake());
    }

    s.waitForVersions();
}

TEST_CASE ("No version is saved for a mix while a merge waits for its own")
{
    Sharer s;
    REQUIRE (phazite::newBranchNamed (s.context, "idea").isNotEmpty());
    s.waitForVersions();
    const auto idea = phazite::getCurrentBranch (s.context)->id;
    s.song.addTrack ("Keys");
    s.save ("Keys");
    const auto branches = phazite::getBranches (s.context);
    REQUIRE (branches.size() == 2);
    REQUIRE (branches[0].id != idea);
    REQUIRE (finished (s.context, [&] { return phazite::switchBranch (s.context, branches[0].id, s.song.save); }));
    s.song.addTrack ("Bass");
    s.save ("Bass");
    REQUIRE (finished (s.context, [&] { return phazite::mergeBranch (s.context, idea); }));
    phazite::finishMerge (s.context);
    REQUIRE (phazite::isMerging (s.context));

    const auto before = s.countVersions();
    CHECK_FALSE (s.versions->canTake());
    s.click ("Mix");
    s.arrive();
    s.waitForVersions();
    CHECK (s.find().isEmpty());
    CHECK (phazite::isMerging (s.context));
    CHECK (s.countVersions() == before);
}

TEST_CASE ("A mix that didn't get to its link leaves its version for the next, and is nothing to the one after")
{
    Sharer s;
    const auto before = s.countVersions();
    s.song.addTrack ("Bass");
    s.click ("Mix"); // and stopped
    s.waitForVersions();
    const auto first = s.getBase();
    s.click ("Mix");
    s.arrive();
    s.waitForVersions();
    CHECK (s.find() == first);
    CHECK (s.countVersions() == before + 1);

    // One stopped whose version comes after the next mix has arrived.
    s.song.addTrack ("Keys");
    std::optional<Held> held { std::in_place, phazite::VersionHistory::holdWritesForTests };
    s.click ("Mix 2"); // and stopped
    s.song.addTrack ("Drums");
    s.click ("Mix 2");
    s.arrive (2);
    held.reset();
    s.waitForVersions();
    s.waitForVersions();
    CHECK (s.find (2) == s.getBase());
    CHECK (s.countVersions() == before + 3);

    // A link told of without a click on Share: nothing is known of it.
    s.arrive (3);
    CHECK (s.find (3).isEmpty());
}

TEST_CASE ("Whoever saves a version as the song is shared hears of that one before the mix's own begins")
{
    Sharer s;
    s.song.setVolume (s.song.firstTrack, -6.0f);
    phazite::undo (*phazite::findSong (s.context));
    std::optional<bool> foundNothing;
    std::optional<Held> held { std::in_place, phazite::VersionHistory::holdWritesForTests };
    REQUIRE (phazite::saveVersionWith (s.context, {}, {}, {},
                                       [&] (const juce::Result&) { foundNothing = phazite::didLastSaveFindNothing (s.context); }));
    s.song.addTrack ("Bass");
    s.click ("Mix");
    s.arrive();
    held.reset();
    s.waitForVersions();
    s.waitForVersions();
    CHECK (foundNothing == true);
    CHECK (phazite::getLastVersion (s.context)->name == "Mix");
    CHECK (s.find() == phazite::getLastVersion (s.context)->id);
}

TEST_CASE ("What was shared of a project that has closed is nothing to the next one")
{
    // The next one, its versions there already.
    TestSong next;
    phazite::setSong (next.context, nullptr);

    for (const auto isSaved : { true, false }) // the mix's version, as its project closes
    {
        CAPTURE (isSaved);
        Sharer s;
        s.song.addTrack ("Bass");
        std::optional<Held> held { std::in_place, phazite::VersionHistory::holdWritesForTests };
        s.click ("Mix");

        if (isSaved)
        {
            held.reset();
            s.waitForVersions();
        }
        else
            s.arrive();

        phazite::setSong (s.context, nullptr);
        phazite::setSong (s.context, &next.getProject().getSong());
        s.waitForVersions();

        if (isSaved)
            s.arrive();

        held.reset();
        auto isOver = false;
        phazite::whenNoVersionsWriteInto (s.song.getProject().getFolder(), [&isOver] { isOver = true; });
        REQUIRE (dispatchMessagesUntil ([&isOver] { return isOver; }, versionHistoryTimeout));
        dispatchPendingMessages();
        CHECK (s.find().isEmpty());
        phazite::setSong (s.context, nullptr);
    }
}

TEST_CASE ("The version of a mix is taken once the plug-ins have given their settings, as the sound is made, or not at all")
{
    Sharer s;
    std::function<void (bool)> answer;
    s.context.setPluginStatesGate ([&answer] (std::function<void (bool)> then) { answer = std::move (then); });
    s.song.addTrack ("Bass");
    const auto before = s.countVersions();
    std::optional<bool> goes;
    const auto take = [&]
    {
        goes.reset();
        s.versions->take ("Mix",
                          [&] (bool go)
                          {
                              goes = go;
                              CHECK (phazite::isSavingVersion (s.context) == go); // it has the song by then
                          });
        CHECK_FALSE (goes.has_value());
        CHECK_FALSE (phazite::isSavingVersion (s.context));
    };

    // The wait's Cancel.
    take();
    answer (false);
    CHECK (goes == false);
    s.waitForVersions();
    CHECK (s.countVersions() == before);

    take();
    answer (true);
    CHECK (goes == true);
    s.arrive();
    s.waitForVersions();
    CHECK (s.countVersions() == before + 1);
    CHECK (s.find() == s.getBase());

    // Phazite closed meanwhile.
    s.song.addTrack ("Keys");
    take();
    s.versions.reset();
    answer (true);
    CHECK_FALSE (goes.has_value());
    CHECK_FALSE (phazite::isSavingVersion (s.context));
}

TEST_CASE ("A mix is of the song as it is now, never of a version open in its place")
{
    Sharer s;
    const auto first = s.getBase();
    s.song.addTrack ("Bass");
    const auto second = s.save ("Bass");
    REQUIRE (finished (s.context, [&] { return phazite::openVersion (s.context, first, s.song.save); }));
    const auto before = s.countVersions();
    s.click ("Mix"); // which checks that none is open as the sound is made
    s.arrive();
    s.waitForVersions();
    CHECK (s.find() == second);
    CHECK (s.countVersions() == before);

    // Where the song can't come back just then, as another render has it, nothing is said of which the mix was.
    REQUIRE (finished (s.context, [&] { return phazite::openVersion (s.context, first, s.song.save); }));
    auto* session = phazite::getSession (s.context);
    REQUIRE (session != nullptr);
    session->lendToRender (true);
    auto goes = false;
    s.versions->take ("Mix 2", [&goes] (bool go) { goes = go; });
    CHECK (goes); // the export says why not
    CHECK (phazite::getOpenVersion (s.context) == first);
    session->lendToRender (false);
    s.arrive (2);
    CHECK (s.find (2).isEmpty());
}

TEST_CASE ("A song without versions is shared as it is, and Phazite may close while one is written")
{
    // Of no project.
    phazite::ProjectContext context { getEngineContext() };
    const auto song = phazite::createSong();
    phazite::setSong (context, song.get());
    REQUIRE_FALSE (phazite::keepsVersions (context));
    Sharer s;

    {
        SharedVersions versions { context, s.links };
        auto goes = false;
        versions.take ("Mix", [&goes] (bool go) { goes = go; });
        CHECK (goes);
        versions.sent ({ .id = "friends", .mixes = { { .number = 1 } } });
        CHECK (s.find().isEmpty());
    }

    phazite::setSong (context, nullptr);

    {
        const Held held (phazite::VersionHistory::holdWritesForTests);
        s.song.addTrack ("Bass");
        s.click ("Mix");
        s.arrive();
        s.versions.reset();
    }

    s.waitForVersions();
    CHECK (s.find().isEmpty());
}
