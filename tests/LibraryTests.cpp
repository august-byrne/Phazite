// SPDX-License-Identifier: AGPL-3.0-or-later
// The browser's model: sounds by folder and by search, tags from names, favorites and recent items, and previews.
#include "HeldFile.h"
#include "SoundPackTestHelpers.h"
#include "TestEngine.h"
#include "TestHelpers.h"
#include "UiTestHelpers.h"
#include "player/engine/EngineContext.h"
#include "player/engine/Preview.h"
#include "player/engine/internal/Preview.h"
#include "services/Library.h"
#include "song/base/WholeFile.h"
#include "song/engine/AudioFiles.h"
#include "song/project/ProjectContext.h"
#include "song/project/internal/Project.h"
#include "song/project/internal/ProjectContext.h"
#include "song/transport/internal/Tempo.h"

#include <algorithm>
#include <atomic>
#include <functional>
#include <memory>
#include <optional>
#include <vector>

using phazite::test::TemporaryFolder;
using phazite::test::writeSound;

TEST_CASE ("A sound's tags come from the words in its name and its folders")
{
    const auto root = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("PhaziteTags");
    const auto tagsOf = [&root] (const char* path) { return phazite::getSoundTags (root.getChildFile (path), root); };

    CHECK (tagsOf ("Drums/Kicks/Deep 01.wav") == juce::StringArray { "Kick", "One-shot" });
    CHECK (tagsOf ("OpenHat.wav") == juce::StringArray { "Hat", "One-shot" });
    CHECK (tagsOf ("808Bass_C.wav") == juce::StringArray { "Bass", "One-shot", "C" }); // and the note it is tuned to
    CHECK (tagsOf ("FX/Riser 8 bars.flac") == juce::StringArray { "FX", "One-shot" });
    CHECK (tagsOf ("Loops/Break 120 BPM.wav") == juce::StringArray { "Loop", "120 BPM" });
    CHECK (tagsOf ("kick_loop_128bpm.wav") == juce::StringArray { "Kick", "Loop", "128 BPM" });

    // "808" alone is a bass, "808 Clap" a clap; two words that make a tag word count as one; an effect with a tempo is
    // still a one-shot.
    CHECK (tagsOf ("808 Clap.wav") == juce::StringArray { "Clap", "One-shot" });
    CHECK (tagsOf ("808 C.wav") == juce::StringArray { "Bass", "One-shot", "C" });
    CHECK (tagsOf ("Bass Drum 01.wav") == juce::StringArray { "Kick", "One-shot" });
    CHECK (tagsOf ("bassdrum.wav") == juce::StringArray { "Kick", "One-shot" });
    CHECK (tagsOf ("Hi Hat Open.wav") == juce::StringArray { "Hat", "One-shot" });
    CHECK (tagsOf ("Riser 4 Bars 128 BPM.wav") == juce::StringArray { "FX", "One-shot", "128 BPM" });

    // Drum and bass is a style, not a bass, however it is written; a bass in its folder is one.
    CHECK (tagsOf ("Kick Drum and Bass.wav") == juce::StringArray { "Kick", "One-shot" });
    CHECK (tagsOf ("DrumAndBass 174 BPM.wav") == juce::StringArray { "Loop", "174 BPM" });
    CHECK (tagsOf ("Drum & Bass/Snare 01.wav") == juce::StringArray { "Snare", "One-shot" });
    CHECK (tagsOf ("Drum n Bass/Reese 01.wav") == juce::StringArray { "Bass", "One-shot" });
    CHECK (tagsOf ("Bass Drum and Bass.wav") == juce::StringArray { "Kick", "Bass", "One-shot" });

    // A cymbal's bell and bells that are shaken aren't a synth's, nor the low hit of a cajon a bass.
    CHECK (tagsOf ("Ride Bell.wav") == juce::StringArray { "Cymbal", "One-shot" });
    CHECK (tagsOf ("Sleigh Bells.wav") == juce::StringArray { "Percussion", "One-shot" });
    CHECK (tagsOf ("Cajon Bass.wav") == juce::StringArray { "Percussion", "One-shot" });
    CHECK (tagsOf ("Bells 01.wav") == juce::StringArray { "Synth", "One-shot" });

    CHECK (phazite::getTempoFromName ("BPM 95 groove") == std::optional<double> (95.0));
    CHECK_FALSE (phazite::getTempoFromName ("Kick 808").has_value());
    CHECK_FALSE (phazite::getTempoFromName ("Loop 400 BPM").has_value());
}

TEST_CASE ("The library lists folders, finds sounds and devices, and keeps favorites and recent items")
{
    TemporaryFolder temp;
    writeSound (temp.folder.getChildFile ("Drums/Kicks/Deep Kick.wav"), 0.5);
    writeSound (temp.folder.getChildFile ("Drums/Snare Tight.wav"), 0.3);
    writeSound (temp.folder.getChildFile ("Loops/Break 120 BPM.wav"), 4.0);
    temp.folder.getChildFile ("Drums/notes.txt").replaceWithText ("not a sound");

    phazite::Settings settings;
    phazite::Library library (phazite::test::getEngineContext(), settings, {});
    library.addUserFolder (temp.folder);
    CHECK (library.getUserFolders() == juce::Array<juce::File> { temp.folder });

    // A folder shows its folders first, then its sounds, each by name; other files don't show.
    const auto drums = library.listFolder (temp.folder.getChildFile ("Drums"));
    REQUIRE (drums.size() == 2);
    CHECK (drums[0].name == juce::String ("Kicks"));
    CHECK (drums[0].kind == phazite::LibraryItem::Kind::folder);
    CHECK (drums[1].name == juce::String ("Snare Tight"));
    CHECK (drums[1].kind == phazite::LibraryItem::Kind::sound);
    CHECK (drums[1].tags.contains ("Snare"));

    // Search finds what the background index has found, and devices.
    REQUIRE (phazite::test::runTimersUntil ([&library] { return ! library.isIndexing(); }));
    const auto kicks = library.search ("kick");
    REQUIRE (! kicks.empty());
    CHECK (kicks[0].name == juce::String ("Deep Kick"));
    CHECK (library.search ("loop 120").size() == 1);
    CHECK (library.search ("reverb").at (0).kind == phazite::LibraryItem::Kind::effect);
    CHECK (library.search ("nothing is called this").empty());

    // Favorites and recent items stay in the settings, as long as their files are there.
    library.setFavorite (kicks[0], true);
    CHECK (library.isFavorite (kicks[0]));
    library.noteUsed (drums[1]);
    library.noteUsed (kicks[0]);

    phazite::Library again (phazite::test::getEngineContext(), settings, {});
    REQUIRE (again.getFavorites().size() == 1);
    CHECK (again.getFavorites()[0].name == juce::String ("Deep Kick"));
    REQUIRE (again.getRecent().size() == 2);
    CHECK (again.getRecent()[0].name == juce::String ("Deep Kick"));

    temp.folder.getChildFile ("Drums/Snare Tight.wav").deleteFile();
    CHECK (again.getRecent().size() == 1);

    library.removeUserFolder (temp.folder);
    CHECK (library.getUserFolders().isEmpty());
}

namespace
{
using phazite::test::linkFolder;
} // namespace

TEST_CASE ("The library's index doesn't follow a folder that links back to where it is")
{
    // Known bug 114: a link that loops in a sound folder was followed to the path's limit, every sound found again at each
    // turn.
    TemporaryFolder temp;
    const auto sounds = temp.folder.getChildFile ("Sounds");
    writeSound (sounds.getChildFile ("Drums/Kick.wav"), 0.2);
    REQUIRE (linkFolder (sounds.getChildFile ("Drums/Back to Sounds"), sounds));

    // A link that doesn't loop is followed, as a folder of samples on another drive linked in is.
    const auto elsewhere = temp.folder.getChildFile ("Elsewhere");
    writeSound (elsewhere.getChildFile ("Snare.wav"), 0.2);
    REQUIRE (linkFolder (sounds.getChildFile ("Linked"), elsewhere));

    phazite::Settings settings;
    phazite::Library library (phazite::test::getEngineContext(), settings, {});
    library.addUserFolder (sounds);
    REQUIRE (phazite::test::runTimersUntil ([&library] { return ! library.isIndexing(); }));

    juce::StringArray found;

    for (const auto& item : *library.getIndex())
        found.add (item.name);

    found.sort (true);
    CHECK (found == juce::StringArray ("Kick", "Snare"));
}

TEST_CASE ("A link leads back into a folder the walk is in by the same path, or by the same identifier on the same volume")
{
    // No disk: the folders as the walk would have met them.
    const auto base = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("PhaziteLoops");
    const auto samples = base.getChildFile ("Samples"), drums = samples.getChildFile ("Drums");
    const std::vector<phazite::WalkedFolder> inside { { 1, 1000, samples }, { 1, 1001, drums } };

    // A folder on another volume whose identifier is one of theirs (every NTFS volume's root has the same): followed.
    CHECK_FALSE (phazite::leadsBackInside ({ 2, 1000, base.getChildFile ("Other Drive/Library") }, inside));

    // The same identifier on the same volume, whatever path the link gives: the folder it is in.
    CHECK (phazite::leadsBackInside ({ 1, 1000, base.getChildFile ("Written Another Way") }, inside));

    // Where a volume can't be told, the same identifier counts all the same; and the same path always does.
    CHECK (phazite::leadsBackInside ({ std::nullopt, 1000, base.getChildFile ("Mounted/Library") }, inside));
    CHECK (phazite::leadsBackInside ({ 1, 1000, base.getChildFile ("Share") }, { { std::nullopt, 1000, samples } }));
    CHECK (phazite::leadsBackInside ({ std::nullopt, 0, drums }, inside));
    CHECK (phazite::leadsBackInside ({ 2, 7, drums }, inside));

    // No identifier: none matches by it.
    CHECK_FALSE (phazite::leadsBackInside ({ 1, 0, base.getChildFile ("Elsewhere") }, { { 1, 0, samples } }));
    CHECK_FALSE (phazite::leadsBackInside ({ 1, 1000, samples }, {}));
}

namespace
{
// A link at link to a folder: on Windows a junction to the folder, as Explorer's users make them; elsewhere a symbolic link
// written as given (relative, or "."), as a user's shell makes them. False where the system won't make one.
bool linkFolderAs (const juce::File& link, const juce::File& folder, const juce::String& written)
{
#if JUCE_WINDOWS
    juce::ignoreUnused (written);
    return phazite::test::linkFolder (link, folder);
#else
    juce::ignoreUnused (folder);
    return juce::File::createSymbolicLink (link, written, false) && link.isDirectory();
#endif
}
} // namespace

TEST_CASE ("The library's index stops at a link back into a linked folder, written relative or as the folder itself")
{
    // A folder of samples elsewhere linked into the user's folder, and in it two links back to itself: one relative
    // ("../Drums"), one to "." (on Windows, junctions to it). Without them stopped, the walk filled the index with copies of
    // Drums and left the folders after it out. Another of the user's folders after it, which the walk must reach.
    TemporaryFolder temp;
    const auto samples = temp.folder.getChildFile ("Samples"), more = temp.folder.getChildFile ("More");
    const auto drums = temp.folder.getChildFile ("Elsewhere/Drums");
    writeSound (drums.getChildFile ("Kick.wav"), 0.1);
    writeSound (more.getChildFile ("Snare.wav"), 0.1);
    REQUIRE (samples.createDirectory());

    if (! linkFolder (samples.getChildFile ("Drums"), drums) || ! linkFolderAs (drums.getChildFile ("loop"), drums, "../Drums")
        || ! linkFolderAs (drums.getChildFile ("self"), drums, "."))
    {
        MESSAGE ("This system makes no links here: skipped");
        return;
    }

    phazite::Settings settings;
    settings.set (phazite::Settings::browserFolders, juce::StringArray { samples.getFullPathName(), more.getFullPathName() });
    phazite::Library library (phazite::test::getEngineContext(), settings, {});
    REQUIRE (phazite::test::runTimersUntil ([&library] { return ! library.isIndexing(); }));
    juce::StringArray found;

    for (const auto& item : *library.getIndex())
        found.add (item.name);

    found.sort (true);
    CHECK (found == juce::StringArray ("Kick", "Snare"));
    CHECK_FALSE (library.isIndexFull());
}

TEST_CASE ("A root the walk can't open just then, or one that isn't there, is walked past without an assertion")
{
    // Known bug 279: where Windows wouldn't open a root folder (a pack's folder as its install or its Remove moved it), JUCE
    // read it as a shortcut file through COM, which the walk's thread hadn't started, and asserted. Here a root held open by
    // another, as Windows lets one hold it, and a root that isn't there; and another root after them, which the walk reaches.
    TemporaryFolder temp;
    const auto held = temp.folder.getChildFile ("Held"), gone = temp.folder.getChildFile ("Gone"), more = temp.folder.getChildFile ("More");
    writeSound (held.getChildFile ("Kick.wav"), 0.1);
    writeSound (more.getChildFile ("Snare.wav"), 0.1);
    const phazite::test::HeldFile holding (held);

    if (! holding.works())
        MESSAGE ("A folder can't be held here (a user above permissions): only the root that isn't there is walked");

    phazite::Settings settings;
    settings.set (phazite::Settings::browserFolders,
                  juce::StringArray { held.getFullPathName(), gone.getFullPathName(), more.getFullPathName() });
    phazite::Library library (phazite::test::getEngineContext(), settings, {});
    REQUIRE (phazite::test::runTimersUntil ([&library] { return ! library.isIndexing(); }));
    juce::StringArray found;

    for (const auto& item : *library.getIndex())
        found.add (item.name);

    CHECK (found.contains ("Snare"));
    CHECK (found.contains ("Kick") == ! holding.works());
}

namespace
{
// A walk of the library held in a folder's read until let go, as a folder on a network drive that went, or a disk spinning
// up: the walk inside the system's call for tens of seconds. One that something waits for is let go at the tests' limit,
// which fails the test. The library's going waits for a walk until it is stuck (devices::Clock), so with a HeldClock that
// never moves it waits until the walk held is let go: a test lets go of it, or moves the clock past stuckMilliseconds,
// before the library goes.
struct HeldWalks
{
    explicit HeldWalks (juce::File folderToHoldIn)
        : folder (std::move (folderToHoldIn))
    {
    }

    ~HeldWalks() { state->going = true; }

    std::function<void (const juce::File&)> makeHook() const
    {
        return [s = state, held = folder] (const juce::File& listed)
        {
            if (listed != held || s->going.load())
                return;

            ++s->holding;
            const auto since = juce::Time::getMillisecondCounterHiRes();

            while (! s->going.load() && juce::Time::getMillisecondCounterHiRes() - since < phazite::test::hangTimeout)
                juce::Thread::sleep (1);

            --s->holding;
        };
    }

    struct State
    {
        std::atomic<int> holding { 0 };
        std::atomic<bool> going { false };
    };

    const juce::File folder;
    const std::shared_ptr<State> state = std::make_shared<State>();
};

// A walk's step or a listing's read held at a file (a folder it lists, a header it reads, the kept index's file) until the
// library's going waits for at least so many (atLeast), as the count given says (Library::getWalksWaitedFor(),
// getListingReadsWaitedFor()), or at the tests' limit if it never does; and the most it saw, and whether that was enough. A
// count says how many the going waits for, not which: a test that holds one thread looks for one at least, as another may
// be counted beside it (the walk the library started with, between its end and its thread's); one that holds two of the
// same count looks for two, so that the one it holds is among them.
struct HeldUntilWaitedFor
{
    using Count = int (*)();

    std::function<void (const juce::File&)> makeHook (juce::File at, Count waitedFor, int atLeast = 1) const
    {
        return [s = state, at, waitedFor, atLeast] (const juce::File& file)
        {
            if (file != at)
                return;

            ++s->holding;
            const auto since = juce::Time::getMillisecondCounterHiRes();
            auto seen = waitedFor();

            while (seen < atLeast && juce::Time::getMillisecondCounterHiRes() - since < phazite::test::hangTimeout)
            {
                juce::Thread::sleep (1);
                seen = std::max (seen, waitedFor());
            }

            s->seen = seen;
            s->waitedFor = seen >= atLeast;
            --s->holding;
        };
    }

    struct State
    {
        std::atomic<int> holding { 0 }, seen { 0 };
        std::atomic<bool> waitedFor { false };
    };

    const std::shared_ptr<State> state = std::make_shared<State>();
};

juce::StringArray getIndexedNames (const phazite::Library& library)
{
    juce::StringArray found;

    for (const auto& item : *library.getIndex())
        found.add (item.name);

    found.sort (true);
    return found;
}
} // namespace

TEST_CASE ("A walk of the library held inside a folder's read holds up neither a change of folders nor, once it is stuck, the "
           "library's going")
{
    // The audit of 2026-11-20: changing the folders, and the library's going, waited for the walk on the message thread.
    TemporaryFolder temp;
    const auto share = temp.folder.getChildFile ("Share"), asleep = share.getChildFile ("Asleep");
    writeSound (asleep.getChildFile ("Deep Kick.wav"), 0.1);
    const auto local = temp.folder.getChildFile ("Local");
    writeSound (local.getChildFile ("Snare Tight.wav"), 0.1);

    REQUIRE (phazite::test::runTimersUntil ([] { return phazite::Library::getWalksUnderWay() == 0; }));
    phazite::Settings settings;
    auto library = std::make_unique<phazite::Library> (phazite::test::getEngineContext(), settings, juce::File());
    library->addUserFolder (local);
    REQUIRE (phazite::test::runTimersUntil ([&library] { return ! library->isIndexing(); }));

    {
        HeldWalks held (asleep);
        library->setBeforeWalkListing (held.makeHook());
        library->addUserFolder (share);
        REQUIRE (phazite::test::runTimersUntil ([&held] { return held.state->holding.load() == 1; }));

        // The folder that doesn't answer removed: it returns while the walk is held.
        library->removeUserFolder (share);
        CHECK (held.state->holding.load() == 1);
        held.state->going = true;
        REQUIRE (
            phazite::test::runTimersUntil ([&library] { return phazite::Library::getWalksUnderWay() == 0 && ! library->isIndexing(); }));
        CHECK (getIndexedNames (*library) == juce::StringArray ("Snare Tight"));
    }

    // The library goes while its walk is held, known stuck (its last step stuckMilliseconds past, by the clock held here):
    // it doesn't wait for it, and the walk, let go, touches nothing of it.
    {
        phazite::test::HeldClock clock;
        HeldWalks held (asleep);
        library->setBeforeWalkListing (held.makeHook());
        library->addUserFolder (share);
        REQUIRE (phazite::test::runTimersUntil ([&held] { return held.state->holding.load() == 1; }));
        clock.advance (4000.0);
        library = nullptr;
        CHECK (held.state->holding.load() == 1);
        CHECK (phazite::Library::getWalksUnderWay() == 1);
    }

    CHECK (phazite::test::runTimersUntil ([] { return phazite::Library::getWalksUnderWay() == 0; }));
}

TEST_CASE ("The library's going waits for its walk under way that isn't stuck to end, so that none runs on as the program ends")
{
    // The smoke test's crash as Phazite quit (2026-12-13): the library went, leaving its walk to end by itself, and the
    // program's end, where JUCE's own objects go, came before the walk's next step, inside a preset's read. Not tested: a
    // walk that becomes stuck while the going waits for it, which the going then leaves behind, as the going's wait is in
    // real time (a condition's) to when the walk would be stuck, which a held clock moved doesn't shorten: three seconds.
    TemporaryFolder temp;
    const auto sounds = temp.folder.getChildFile ("Sounds"), inside = sounds.getChildFile ("Inside");
    writeSound (inside.getChildFile ("Deep Kick.wav"), 0.1);

    REQUIRE (phazite::test::runTimersUntil ([] { return phazite::Library::getWalksUnderWay() == 0; }));
    const phazite::test::HeldClock clock; // which doesn't move: the walk is never stuck, however long it is held
    phazite::Settings settings;
    auto library = std::make_unique<phazite::Library> (phazite::test::getEngineContext(), settings, juce::File());
    REQUIRE (phazite::test::runTimersUntil ([&library] { return ! library->isIndexing(); }));

    // A walk held inside a folder's read until the library's going waits for it.
    const HeldUntilWaitedFor held;
    library->setBeforeWalkListing (held.makeHook (inside, &phazite::Library::getWalksWaitedFor));
    library->addUserFolder (sounds);
    REQUIRE (phazite::test::runTimersUntil ([&held] { return held.state->holding.load() == 1; }));

    // Gone, on the message thread: once the walk has ended, not before.
    library = nullptr;
    CHECK (held.state->waitedFor.load());
    CHECK (held.state->holding.load() == 0);
    CHECK (phazite::Library::getWalksUnderWay() == 0);
}

TEST_CASE ("However often the folders change while a walk is stuck, one more walk starts, which leaves out the stuck root")
{
    // The audit's review, 2026-11-20: each change of the folders while a root hung started one more walk, each stuck in the
    // same root. One walk at a time: the newest wanted waits for the one under way, and starts once that one is known stuck,
    // without the root it is stuck in; once that one returns, a walk takes the root in again.
    TemporaryFolder temp;
    const auto share = temp.folder.getChildFile ("Share"), asleep = share.getChildFile ("Asleep");
    writeSound (asleep.getChildFile ("Deep Kick.wav"), 0.1);
    const auto local = temp.folder.getChildFile ("Local");
    writeSound (local.getChildFile ("Snare Tight.wav"), 0.1);

    REQUIRE (phazite::test::runTimersUntil ([] { return phazite::Library::getWalksUnderWay() == 0; }));
    phazite::test::HeldClock clock;
    phazite::Settings settings;
    phazite::Library library (phazite::test::getEngineContext(), settings, juce::File());
    library.addUserFolder (local);
    REQUIRE (phazite::test::runTimersUntil ([&library] { return ! library.isIndexing(); }));

    HeldWalks held (asleep);
    library.setBeforeWalkListing (held.makeHook());
    library.addUserFolder (share);
    REQUIRE (phazite::test::runTimersUntil ([&held] { return held.state->holding.load() == 1; }));

    // Asked for again and again while it is held: no walk more starts until it is known stuck.
    for (int i = 0; i < 5; ++i)
    {
        library.refresh();
        phazite::test::dispatchPendingMessages();
        juce::Timer::callPendingTimersSynchronously();
        CHECK (phazite::Library::getWalksUnderWay() == 1);
    }

    CHECK (library.isIndexing());

    // Known stuck: one walk more, without the root it is stuck in, which ends; the stuck one is still held.
    clock.advance (4000.0);
    REQUIRE (phazite::test::runTimersUntil ([&library] { return ! library.isIndexing(); }));
    CHECK (phazite::Library::getWalksUnderWay() == 1);
    CHECK (held.state->holding.load() == 1);
    CHECK (getIndexedNames (library) == juce::StringArray ("Snare Tight"));

    // Let go: a walk takes the root in again.
    held.state->going = true;
    REQUIRE (phazite::test::dispatchMessagesUntil (
        [&library]
        { return phazite::Library::getWalksUnderWay() == 0 && ! library.isIndexing() && getIndexedNames (library).size() == 2; }));
    CHECK (getIndexedNames (library) == juce::StringArray ("Deep Kick", "Snare Tight"));
}

namespace
{
void writePreset (const juce::File& file, const juce::String& device, bool instrument)
{
    REQUIRE (file.getParentDirectory().createDirectory());
    REQUIRE (file.replaceWithText ("{ \"kind\": \"device\", \"device\": { \"type\": \"phazite" + device + "\", \"name\": \"" + device
                                   + "\", \"instrument\": " + (instrument ? "true" : "false") + ", \"parameters\": { } } }"));
}

int countIndexed (const phazite::Library& library, const juce::File& file)
{
    const auto index = library.getIndex();
    return (int) std::count_if (index->begin(), index->end(), [&file] (const phazite::LibraryItem& item) { return item.file == file; });
}
} // namespace

TEST_CASE ("The library's going waits for the read of the index kept from the last start that isn't stuck to end")
{
    // The kept index's read, beside the start's walk, reads with what the walk reads with (a preset's names, pooled).
    TemporaryFolder temp;
    const auto presets = temp.folder.getChildFile ("Presets"), facts = temp.folder.getChildFile ("Settings/Library facts.txt");
    const auto kept = facts.getSiblingFile ("Library index.bin");
    writePreset (presets.getChildFile ("EQ/Bright.phazitepreset"), "EQ", false);
    phazite::Settings settings;

    {
        phazite::Library first (phazite::test::getEngineContext(), settings, {}, presets, {}, facts);
        REQUIRE (phazite::test::runTimersUntil ([&first] { return ! first.isIndexing(); }));
        REQUIRE (kept.existsAsFile());
    }

    // The next start's read of it held before it reads the file, until the library's going waits for two: the read and the
    // start's walk, the only two under way. The walk held as it lists the presets until the read has seen the two, so that it
    // is counted then, and so that it doesn't publish its index first, which the read would leave be.
    REQUIRE (phazite::test::runTimersUntil ([] { return phazite::Library::getWalksUnderWay() == 0; }));
    const phazite::test::HeldClock clock; // which doesn't move: neither is ever stuck, however long it is held
    const HeldUntilWaitedFor heldRead;
    const auto walkHolding = std::make_shared<std::atomic<int>> (0);
    auto library = std::make_unique<phazite::Library> (
        phazite::test::getEngineContext(), settings, juce::File(), presets, juce::File(), facts,
        [readHook = heldRead.makeHook (kept, &phazite::Library::getWalksWaitedFor, 2), readState = heldRead.state, presets,
         walkHolding] (const juce::File& file)
        {
            readHook (file);

            if (file != presets)
                return;

            ++*walkHolding;
            const auto since = juce::Time::getMillisecondCounterHiRes();

            while (! readState->waitedFor.load() && juce::Time::getMillisecondCounterHiRes() - since < phazite::test::hangTimeout)
                juce::Thread::sleep (1);

            --*walkHolding;
        });
    // Both held before the library goes: a walk not yet at its hook stops at its next step as the going begins, within
    // microseconds, so that the two it counts last less than the read's hook takes to look (linux-release, 2026-12-13).
    REQUIRE (phazite::test::runTimersUntil ([&heldRead, walkHolding]
                                            { return heldRead.state->holding.load() == 1 && walkHolding->load() == 1; }));

    library = nullptr;
    CAPTURE (heldRead.state->seen.load());
    CHECK (heldRead.state->waitedFor.load());
    CHECK (heldRead.state->holding.load() == 0);
    CHECK (walkHolding->load() == 0);
    CHECK (phazite::Library::getWalksUnderWay() == 0);
}

TEST_CASE ("The library's going waits for a listing's header read that isn't stuck to end, so that none runs on as the program "
           "ends")
{
    // The review of the walks' wait (2026-12-13): a listing reads the headers of the presets the index hasn't (a folder opened
    // in the first seconds of a start, before the walk is in) outside what the going waited for, and a preset's read pools its
    // names (JUCE's StringPool), which go as the program ends.
    TemporaryFolder temp;
    const auto presets = temp.folder.getChildFile ("Presets"), folder = presets.getChildFile ("Synth");
    writePreset (folder.getChildFile ("Acid.phazitepreset"), "Synth", true);

    REQUIRE (phazite::test::runTimersUntil ([] { return phazite::Library::getWalksUnderWay() == 0; }));
    const phazite::test::HeldClock clock; // which doesn't move: the read is never stuck, however long it is held
    phazite::Settings settings;
    auto library = std::make_unique<phazite::Library> (phazite::test::getEngineContext(), settings, juce::File(), presets);
    REQUIRE (phazite::test::runTimersUntil ([&library] { return ! library->isIndexing(); }));

    // A preset the index hasn't, whose header its folder's read reads: held there until the library's going waits for it.
    const auto fresh = folder.getChildFile ("Fresh.phazitepreset");
    writePreset (fresh, "Synth", true);
    const HeldUntilWaitedFor held;
    library->setBeforeHeader (held.makeHook (fresh, &phazite::Library::getListingReadsWaitedFor));
    auto listing = library->startListing (folder, [] (std::optional<std::vector<phazite::LibraryItem>>) {});
    REQUIRE (phazite::test::dispatchMessagesUntil ([&held] { return held.state->holding.load() == 1; }));

    // The listing closed and the library gone, on the message thread: once the read has ended, not before.
    listing = nullptr;
    library = nullptr;
    CHECK (held.state->waitedFor.load());
    CHECK (held.state->holding.load() == 0);
}

namespace
{
// A library of a sound pack alone, at rest: the pack's folder, with Phazite's record of it, read from the disk as it is
// listed (not from the index), so that a listing of it reads its record (Library::findPackHolding()).
struct PackLibrary
{
    PackLibrary()
    {
        REQUIRE (pack.createDirectory());
        REQUIRE (pack.getChildFile ("Bowed.sfz").replaceWithText ("<region> sample=Samples/C3.wav\n"));
        phazite::test::markInstalled (pack, "Stand-In Strings", 1, { "Bowed.sfz" }, { "Samples" });
        REQUIRE (phazite::test::runTimersUntil ([] { return phazite::Library::getWalksUnderWay() == 0; }));
        library = std::make_unique<phazite::Library> (phazite::test::getEngineContext(), settings, juce::File(), presets);
        library->setPacks ({ pack });
        library->setListsFromIndex (false);
        REQUIRE (phazite::test::runTimersUntil ([this] { return ! library->isIndexing(); }));
    }

    TemporaryFolder temp;
    const juce::File presets = temp.folder.getChildFile ("Presets"), pack = temp.folder.getChildFile ("Stand-In Strings");
    phazite::Settings settings;
    std::unique_ptr<phazite::Library> library;
};
} // namespace

TEST_CASE ("The library's going while a folder's listing is held stops its read before the record of the pack it is in")
{
    // Known bug 284's review (2026-12-13): a listing that returns as Phazite quits reads no pack record after the library has
    // gone, as that record's read is a call of its own, taken only while the library is there.
    const phazite::test::HeldClock clock; // which doesn't move: the listing is never stuck, however long it is held
    PackLibrary made;

    const HeldUntilWaitedFor held;
    const auto recordAsked = std::make_shared<std::atomic<bool>> (false);
    made.library->setBeforeListing (held.makeHook (made.pack, &phazite::Library::getListingReadsWaitedFor));
    made.library->setBeforePackRecord ([recordAsked, at = made.pack] (const juce::File& folder)
                                       { recordAsked->store (recordAsked->load() || folder == at); });
    auto listing = made.library->startListing (made.pack, [] (std::optional<std::vector<phazite::LibraryItem>>) {});
    REQUIRE (phazite::test::dispatchMessagesUntil ([&held] { return held.state->holding.load() == 1; }));

    listing = nullptr;
    made.library = nullptr; // waits for the read, which stops at its next step
    CHECK (held.state->waitedFor.load());
    CHECK (held.state->holding.load() == 0);
    CHECK_FALSE (recordAsked->load());
}

TEST_CASE ("A listing that took nearly three seconds gives the record of the pack its folder is in three seconds of its own")
{
    // A pack record's read is a call of its own with its own mark (Read::inCallSince): after a listing of 2.5 s, a record
    // that takes 1 s more isn't stuck, and the library's going waits for it to end, as it waits for any read not stuck.
    phazite::test::HeldClock clock;
    PackLibrary made;

    const HeldUntilWaitedFor held;
    const auto holdRecord = held.makeHook (made.pack, &phazite::Library::getListingReadsWaitedFor);
    made.library->setBeforeListing (
        [&clock, at = made.pack] (const juce::File& folder)
        {
            if (folder == at)
                clock.advance (2500.0);
        });
    made.library->setBeforePackRecord (
        [&clock, holdRecord, at = made.pack] (const juce::File& folder)
        {
            if (folder != at)
                return;

            clock.advance (1000.0);
            holdRecord (folder);
        });
    auto listing = made.library->startListing (made.pack, [] (std::optional<std::vector<phazite::LibraryItem>>) {});
    REQUIRE (phazite::test::dispatchMessagesUntil ([&held] { return held.state->holding.load() == 1; }));

    listing = nullptr;
    made.library = nullptr;
    CHECK (held.state->waitedFor.load());
    CHECK (held.state->holding.load() == 0);
}

TEST_CASE ("A preset saved is put into the index by its path without a walk, and one saved while a walk is under way stays after it")
{
    TemporaryFolder temp;
    const auto presets = temp.folder.getChildFile ("Presets"), factory = temp.folder.getChildFile ("Factory");
    writePreset (presets.getChildFile ("EQ/Bright.phazitepreset"), "EQ", false);
    writePreset (presets.getChildFile ("Synth/Acid.phazitepreset"), "Synth", true);
    writePreset (factory.getChildFile ("Synth/Bass/Sub.phazitepreset"), "Synth", true);

    phazite::Settings settings;
    phazite::Library library (phazite::test::getEngineContext(), settings, {}, presets, factory);
    REQUIRE (phazite::test::runTimersUntil ([&library] { return ! library.isIndexing(); }));
    REQUIRE (library.search ("bright").size() == 1);

    // Every folder a walk lists is counted.
    const auto walked = std::make_shared<std::atomic<int>> (0);
    library.setBeforeWalkListing ([walked] (const juce::File&) { ++*walked; });

    // A new one, in folders the index hasn't: found by search with what it is, its folders with it, and nothing walked.
    const auto warm = presets.getChildFile ("Synth/Pads/Soft/Warm Pad.phazitepreset");
    writePreset (warm, "Synth", true);
    library.notePresetSaved (warm);
    REQUIRE (phazite::test::runTimersUntil ([&library] { return ! library.isIndexing(); }));

    auto found = library.search ("warm pad");
    REQUIRE (found.size() == 1);
    CHECK (found[0].file == warm);
    CHECK (found[0].kind == phazite::LibraryItem::Kind::preset);
    REQUIRE (found[0].preset.has_value());
    CHECK (found[0].preset->device == juce::String ("Synth"));
    CHECK (found[0].preset->isInstrument);
    CHECK (found[0].tags == juce::StringArray { "Preset", "Synth" });
    CHECK (found[0].size == warm.getSize());

    const auto index = library.getWholeIndex();
    CHECK (index->find (presets.getChildFile ("Synth/Pads").getFullPathName()).has_value());
    REQUIRE (index->listChildren (presets.getChildFile ("Synth/Pads/Soft")).has_value());
    CHECK (index->listChildren (presets.getChildFile ("Synth/Pads/Soft"))->size() == 1);
    CHECK (library.search ("soft").size() == 2); // the folder, and the preset in it
    CHECK (walked->load() == 0);

    // Saved over with another device's: its entry replaced, once.
    writePreset (warm, "Wavetable", true);
    library.notePresetSaved (warm);
    REQUIRE (phazite::test::runTimersUntil ([&library] { return ! library.isIndexing(); }));
    found = library.search ("warm pad");
    REQUIRE (found.size() == 1);
    CHECK (found[0].preset->device == juce::String ("Wavetable"));
    CHECK (countIndexed (library, warm) == 1);
    CHECK (walked->load() == 0);

    // Saved into a folder a walk under way has listed already (the user's presets are walked whole before Phazite's): the
    // walk's index has it too.
    {
        HeldWalks held (factory);
        library.setBeforeWalkListing (held.makeHook());
        library.refresh();
        REQUIRE (phazite::test::runTimersUntil ([&held] { return held.state->holding.load() == 1; }));

        const auto dark = presets.getChildFile ("EQ/Dark.phazitepreset");
        writePreset (dark, "EQ", false);
        library.notePresetSaved (dark);
        REQUIRE (phazite::test::runTimersUntil ([&library] { return library.search ("dark").size() == 1; }));

        held.state->going = true;
        REQUIRE (phazite::test::runTimersUntil ([&library] { return ! library.isIndexing(); }));
        CHECK (countIndexed (library, dark) == 1);
        CHECK (countIndexed (library, warm) == 1);
        CHECK (library.search ("dark").size() == 1);
    }

    library.setBeforeWalkListing (nullptr);
}

TEST_CASE ("A listing whose read began before a preset in its folder was told of is answered by a read of its own, whatever the "
           "first read still does")
{
    TemporaryFolder temp;
    const auto presets = temp.folder.getChildFile ("Presets"), factory = temp.folder.getChildFile ("Factory");
    const auto folder = presets.getChildFile ("Synth");
    writePreset (folder.getChildFile ("Acid.phazitepreset"), "Synth", true);

    phazite::Settings settings;
    phazite::Library library (phazite::test::getEngineContext(), settings, {}, presets, factory);
    REQUIRE (phazite::test::runTimersUntil ([&library] { return ! library.isIndexing(); }));

    // A sound the index hasn't: the read gives its rows, then reads its loop data and patches the index, still under way.
    const auto pad = folder.getChildFile ("Pad.wav");
    writeSound (pad, 0.2);

    // The folder's read held as it starts, and again at the sound's header once it has given its rows.
    struct Holds
    {
        std::atomic<bool> listing { false }, header { false }, listingGoes { false }, headerGoes { false };
    };

    const auto holds = std::make_shared<Holds>();
    const auto waitFor = [] (const std::atomic<bool>& going)
    {
        const auto start = juce::Time::getMillisecondCounterHiRes();

        while (! going.load() && juce::Time::getMillisecondCounterHiRes() - start < phazite::test::hangTimeout)
            juce::Thread::sleep (1);
    };

    library.setBeforeListing (
        [holds, waitFor, path = folder.getFullPathName()] (const juce::File& listed)
        {
            if (listed.getFullPathName() == path)
            {
                holds->listing = true;
                waitFor (holds->listingGoes);
            }
        });
    library.setBeforeHeader (
        [holds, waitFor, path = pad.getFullPathName()] (const juce::File& file)
        {
            if (file.getFullPathName() == path)
            {
                holds->header = true;
                waitFor (holds->headerGoes);
            }
        });
    const juce::ScopeGuard letGo { [&library, holds]
                                   {
                                       holds->listingGoes = true;
                                       holds->headerGoes = true;
                                       library.setBeforeListing (nullptr);
                                       library.setBeforeHeader (nullptr);
                                   } };

    // Listed: the index's rows at once; its read started, and a preset in the folder told of meanwhile.
    const auto given = std::make_shared<std::vector<std::optional<std::vector<phazite::LibraryItem>>>>();
    const auto listing = library.startListing (folder, [given] (std::optional<std::vector<phazite::LibraryItem>> rows)
                                               { given->push_back (std::move (rows)); });
    REQUIRE (given->size() == 1);
    REQUIRE (phazite::test::dispatchMessagesUntil ([holds] { return holds->listing.load(); }));
    library.notePresetSaved (folder.getChildFile ("Acid.phazitepreset"));

    // The read goes on: the rows it gives, which may be from before the preset was told of, aren't; it is held in its patch.
    holds->listingGoes = true;
    REQUIRE (phazite::test::dispatchMessagesUntil ([holds] { return holds->header.load(); }));
    phazite::test::dispatchPendingMessages();
    CHECK (given->size() == 1);

    // Let go: the listing is given the folder's rows by a read that began after. Twice in all, as the first read's patch changes
    // no row here (a short sound without loop data gets no tag from its header): were it to change one, the first read would
    // tell its waiters again too, and the count below would say nothing of the read that began after.
    holds->headerGoes = true;
    REQUIRE (phazite::test::dispatchMessagesUntil ([&library] { return ! library.isReadingFolders() && ! library.isIndexing(); }));
    phazite::test::dispatchPendingMessages();
    REQUIRE (given->size() == 2);
    REQUIRE (given->back().has_value());
    CHECK (
        std::any_of (given->back()->begin(), given->back()->end(), [&pad] (const phazite::LibraryItem& item) { return item.file == pad; }));
}

TEST_CASE ("The index is kept from one start to the next: search finds it before the start's walk ends, which brings it up to date")
{
    TemporaryFolder temp;
    const auto sounds = temp.folder.getChildFile ("Sounds"), presets = temp.folder.getChildFile ("Presets");
    const auto facts = temp.folder.getChildFile ("Settings/Library facts.txt"), kept = facts.getSiblingFile ("Library index.bin");
    writeSound (sounds.getChildFile ("Drums/Deep Kick.wav"), 0.1);
    writeSound (sounds.getChildFile ("Drums/Snare Tight.wav"), 0.1);
    writeSound (sounds.getChildFile ("Loops/Break 120 BPM.wav"), 2.0);
    writePreset (presets.getChildFile ("EQ/Bright.phazitepreset"), "EQ", false);

    phazite::Settings settings;
    settings.set (phazite::Settings::browserFolders, juce::StringArray { sounds.getFullPathName() });

    // A start whose walk is held before it lists a folder (the first, or the presets' after the sounds), until let go.
    struct Start
    {
        Start (phazite::Settings& s, const juce::File& p, const juce::File& f, const juce::File& heldIn)
            : held (heldIn),
              library (phazite::test::getEngineContext(), s, {}, p, {}, f, held.makeHook())
        {
            REQUIRE (phazite::test::runTimersUntil ([this] { return held.state->holding.load() == 1; }));
            phazite::test::dispatchPendingMessages(); // the kept index's change told
        }

        void walk()
        {
            held.state->going = true;
            REQUIRE (phazite::test::runTimersUntil ([this] { return ! library.isIndexing(); }));
        }

        HeldWalks held;
        phazite::Library library;
    };

    {
        Start first (settings, presets, facts, sounds);
        CHECK (first.library.getIndex()->empty()); // none kept yet
        first.walk();
    }

    REQUIRE (kept.existsAsFile());
    juce::MemoryBlock bytesKept;
    REQUIRE (kept.loadFileAsData (bytesKept));

    // Between the two runs, one sound added, one removed and one changed in place.
    writeSound (sounds.getChildFile ("Drums/Clap Wide.wav"), 0.1);
    REQUIRE (sounds.getChildFile ("Drums/Deep Kick.wav").deleteFile());
    writeSound (sounds.getChildFile ("Drums/Snare Tight.wav"), 0.3);
    const auto snareSize = sounds.getChildFile ("Drums/Snare Tight.wav").getSize();

    {
        // Before the walk lists anything, what the last run found: the loop by its loop data, the preset with what it is.
        Start second (settings, presets, facts, sounds);
        REQUIRE (phazite::test::runTimersUntil ([&second] { return second.library.getIndex()->size() == 4; }));
        CHECK (second.library.isIndexing());
        CHECK (getIndexedNames (second.library) == juce::StringArray ("Break 120 BPM", "Bright", "Deep Kick", "Snare Tight"));
        CHECK (second.library.search ("kick").size() == 1);
        REQUIRE (second.library.search ("break 120").size() == 1);
        CHECK (second.library.search ("break 120")[0].tags.contains ("Loop"));
        REQUIRE (second.library.search ("bright").size() == 1);
        CHECK (second.library.search ("bright")[0].tags == juce::StringArray { "Preset", "EQ" });
        REQUIRE (second.library.getWholeIndex()->listChildren (sounds.getChildFile ("Drums")).has_value());

        // Then the walk: what changed, as it is now.
        second.walk();
        CHECK (getIndexedNames (second.library) == juce::StringArray ("Break 120 BPM", "Bright", "Clap Wide", "Snare Tight"));
        REQUIRE (second.library.search ("snare").size() == 1);
        CHECK (second.library.search ("snare")[0].size == snareSize);
    }

    {
        juce::MemoryBlock keptNow;
        REQUIRE (kept.loadFileAsData (keptNow));
        CHECK (keptNow != bytesKept); // what the second walk found, kept
    }

    // Kept for other roots than the library's now: not used.
    {
        phazite::Settings others;
        others.set (phazite::Settings::browserFolders,
                    juce::StringArray { sounds.getFullPathName(), temp.folder.getChildFile ("More").getFullPathName() });
        Start third (others, presets, facts, sounds);
        REQUIRE (phazite::test::runTimersUntil ([] { return phazite::Library::getWalksUnderWay() == 1; })); // the kept index read, and left
        CHECK (third.library.getIndex()->empty());
        third.walk();
        CHECK (getIndexedNames (third.library).size() == 4);
    }

    // Damaged: none, and kept anew once the walk ends.
    {
        juce::MemoryBlock bytes;
        REQUIRE (kept.loadFileAsData (bytes));
        static_cast<char*> (bytes.getData())[bytes.getSize() / 2] ^= 0x20;
        REQUIRE (kept.replaceWithData (bytes.getData(), bytes.getSize()));

        Start fourth (settings, presets, facts, sounds);
        REQUIRE (phazite::test::runTimersUntil ([] { return phazite::Library::getWalksUnderWay() == 1; }));
        CHECK (fourth.library.getIndex()->empty());
        fourth.walk();
    }

    juce::MemoryBlock bytes;
    REQUIRE (kept.loadFileAsData (bytes));
    const auto read = phazite::Library::readKeptIndex (bytes.getData(), bytes.getSize(), { juce::File(), sounds, presets, juce::File() },
                                                       phazite::test::getEngineContext().getAudioFileExtensions());
    REQUIRE (read != nullptr);
    CHECK (read->files.size() == 4);

    // What another build made of a file (here a tag of its own) is shown until the walk has made the item by this build's
    // rules, which it then is.
    {
        auto changed = std::make_shared<phazite::LibraryIndex> (*read);

        for (auto& item : changed->files)
            item.tags.add ("Made Elsewhere");

        const auto written = phazite::Library::writeKeptIndex (*changed);
        REQUIRE (kept.replaceWithData (written.bytes.getData(), written.bytes.getSize()));

        // Held at the presets, once the walk has listed the sounds.
        Start fifth (settings, presets, facts, presets);
        REQUIRE (phazite::test::runTimersUntil ([&fifth] { return fifth.library.getIndex()->size() == 4; }));
        CHECK (fifth.library.getIndex()->front().tags.contains ("Made Elsewhere"));

        // A folder the walk has listed, changed on the disk since and opened while the kept index is in: its read patches the
        // index, with items of its own, not the kept index's, which the walk's publishing puts in again over its own.
        writeSound (sounds.getChildFile ("Drums/Rim Shot.wav"), 0.1);
        const auto listing =
            fifth.library.startListing (sounds.getChildFile ("Drums"), [] (std::optional<std::vector<phazite::LibraryItem>>) {});
        REQUIRE (phazite::test::dispatchMessagesUntil ([&fifth] { return ! fifth.library.isReadingFolders(); }));
        CHECK (fifth.library.search ("rim shot").size() == 1);
        fifth.walk();

        CHECK (fifth.library.getIndex()->size() == 5);

        for (const auto& item : *fifth.library.getIndex())
            CHECK_FALSE (item.tags.contains ("Made Elsewhere"));
    }

    // Cut short anywhere: none.
    for (size_t size = 0; size < bytes.getSize(); size += 7)
        CHECK (phazite::Library::readKeptIndex (bytes.getData(), size, { juce::File(), sounds, presets, juce::File() },
                                                phazite::test::getEngineContext().getAudioFileExtensions())
               == nullptr);
}

TEST_CASE ("A folder listed while the start's walk is still to come to it wants no walk of its own, and one the walk passed does")
{
    TemporaryFolder temp;
    const auto sounds = temp.folder.getChildFile ("Sounds"), presets = temp.folder.getChildFile ("Presets");
    const auto facts = temp.folder.getChildFile ("Settings/Library facts.txt");
    const auto drums = sounds.getChildFile ("Drums");
    writeSound (drums.getChildFile ("Kick.wav"), 0.1);
    writePreset (presets.getChildFile ("EQ/Bright.phazitepreset"), "EQ", false);

    phazite::Settings settings;
    settings.set (phazite::Settings::browserFolders, juce::StringArray { sounds.getFullPathName() });

    {
        phazite::Library first (phazite::test::getEngineContext(), settings, {}, presets, {}, facts);
        REQUIRE (phazite::test::runTimersUntil ([&first] { return ! first.isIndexing(); }));
    }

    // A start whose walk is held before it lists a folder, with each walk counted (each lists the sounds' folder first);
    // Drums opened once the kept index is in, which holds it whole: its rows read from the disk, the index patched.
    struct Start
    {
        Start (phazite::Settings& s, const juce::File& p, const juce::File& f, const juce::File& soundsFolder, const juce::File& heldIn)
            : held (heldIn),
              library (phazite::test::getEngineContext(), s, {}, p, {}, f,
                       [walked = walks, soundsFolder, hold = held.makeHook()] (const juce::File& folder)
                       {
                           if (folder == soundsFolder)
                               ++*walked;

                           hold (folder);
                       })
        {
            REQUIRE (phazite::test::runTimersUntil ([this] { return held.state->holding.load() == 1 && ! library.getIndex()->empty(); }));
        }

        void open (const juce::File& folder)
        {
            const auto listing = library.startListing (folder, [] (std::optional<std::vector<phazite::LibraryItem>>) {});
            REQUIRE (phazite::test::dispatchMessagesUntil ([this] { return ! library.isReadingFolders(); }));
            phazite::test::dispatchPendingMessages(); // the index's change told, and a walk wanted with it
        }

        void walk()
        {
            held.state->going = true;
            REQUIRE (phazite::test::runTimersUntil ([this] { return ! library.isIndexing(); }));
        }

        const std::shared_ptr<std::atomic<int>> walks = std::make_shared<std::atomic<int>> (0);
        HeldWalks held;
        phazite::Library library;
    };

    // A folder came in Drums since the last run; the walk held before it lists Drums.
    writeSound (drums.getChildFile ("Snaps/Snap.wav"), 0.1);

    {
        Start start (settings, presets, facts, sounds, drums);
        start.open (drums);
        REQUIRE (start.library.getWholeIndex()->find (drums.getChildFile ("Snaps").getFullPathName()).has_value());
        start.walk();
        CHECK (start.walks->load() == 1);
        CHECK (getIndexedNames (start.library) == juce::StringArray ("Bright", "Kick", "Snap"));
    }

    // Held at the presets, once the walk has listed the sounds: a folder that comes in Drums meanwhile is missed by it, and a
    // listing that meets it wants another walk, which finds what it holds.
    {
        Start start (settings, presets, facts, sounds, presets);
        writeSound (drums.getChildFile ("Toms/Tom.wav"), 0.1);
        start.open (drums);
        start.walk();
        CHECK (start.walks->load() == 2);
        CHECK (getIndexedNames (start.library) == juce::StringArray ("Bright", "Kick", "Snap", "Tom"));
    }
}

TEST_CASE ("A first start's index is in before any sound's loop data is read, which are read for the folders the browser lists first")
{
    // Two of the user's folders, walked in turn, and nothing kept yet: every sound's header still to read.
    TemporaryFolder temp;
    const auto first = temp.folder.getChildFile ("First"), second = temp.folder.getChildFile ("Second");
    const auto facts = temp.folder.getChildFile ("Settings/Library facts.txt");
    writeSound (first.getChildFile ("Kick A.wav"), 0.1);
    writeSound (first.getChildFile ("Kick B.wav"), 0.1);
    writeSound (second.getChildFile ("Snare A.wav"), 0.1);
    writeSound (second.getChildFile ("Snare B.wav"), 0.1);

    phazite::Settings settings;
    settings.set (phazite::Settings::browserFolders, juce::StringArray { first.getFullPathName(), second.getFullPathName() });

    // Each header the walk reads, in turn; the first held, and the first of the folder the browser doesn't list.
    struct Headers
    {
        std::mutex lock;
        juce::Array<juce::File> read;
        std::atomic<bool> holding { false }, going { false }, firstGoing { false };
    };

    const auto headers = std::make_shared<Headers>();
    const auto hold = [headers] (std::atomic<bool>& until)
    {
        headers->holding = true;

        for (const auto since = juce::Time::getMillisecondCounterHiRes();
             ! until.load() && juce::Time::getMillisecondCounterHiRes() - since < phazite::test::hangTimeout;)
            juce::Thread::sleep (1);

        headers->holding = false;
    };

    // The walk held before it lists the second folder, which the browser lists meanwhile.
    HeldWalks held (second);
    phazite::Library library (phazite::test::getEngineContext(), settings, {}, {}, {}, facts, held.makeHook());
    library.setBeforeHeader (
        [headers, hold, first] (const juce::File& file)
        {
            const auto isFirst = [headers]
            {
                const std::scoped_lock locked (headers->lock);
                return headers->read.isEmpty();
            }();

            {
                const std::scoped_lock locked (headers->lock);
                headers->read.add (file);
            }

            if (isFirst)
                hold (headers->firstGoing);
            else if (file.isAChildOf (first))
                hold (headers->going);
        });

    REQUIRE (phazite::test::runTimersUntil ([&held] { return held.state->holding.load() == 1; }));
    const auto listing = library.startListing (second, [] (std::optional<std::vector<phazite::LibraryItem>>) {});
    REQUIRE (phazite::test::dispatchMessagesUntil ([&library] { return ! library.isReadingFolders(); }));
    held.state->going = true;

    // The first header held: every sound already in, by name, and found by search; and that header the listed folder's.
    REQUIRE (phazite::test::runTimersUntil ([headers] { return headers->holding.load(); }));
    CHECK (library.getIndex()->size() == 4);
    CHECK (library.search ("kick").size() == 2);
    CHECK (library.isReadingHeaders());

    {
        const std::scoped_lock locked (headers->lock);
        REQUIRE (headers->read.size() == 1);
        CHECK (headers->read[0].isAChildOf (second));
    }

    // Held again at the first folder's first: what was read of the listed folder handed over, and kept in the facts file.
    headers->firstGoing = true;
    REQUIRE (phazite::test::runTimersUntil (
        [headers, &first]
        {
            const std::scoped_lock locked (headers->lock);
            return headers->holding.load() && headers->read.getLast().isAChildOf (first);
        }));

    {
        const std::scoped_lock locked (headers->lock);
        CHECK (headers->read.size() == 3);
        CHECK (headers->read[1].isAChildOf (second));
    }

    REQUIRE (facts.existsAsFile());
    const auto kept = facts.loadFileAsString();
    CHECK (kept.contains (second.getChildFile ("Snare A.wav").getFullPathName()));
    CHECK (kept.contains (second.getChildFile ("Snare B.wav").getFullPathName()));
    CHECK_FALSE (kept.contains (first.getFullPathName()));

    // A walk started again meanwhile (the folders changed) reads none of what was handed over again.
    library.refresh();
    headers->going = true;
    REQUIRE (phazite::test::runTimersUntil ([&library] { return ! library.isIndexing(); }));
    CHECK_FALSE (library.isReadingHeaders());

    const std::scoped_lock locked (headers->lock);

    for (const auto* name : { "Snare A.wav", "Snare B.wav" })
        CHECK (std::count (headers->read.begin(), headers->read.end(), second.getChildFile (name)) == 1);

    CHECK (facts.loadFileAsString().contains (first.getChildFile ("Kick B.wav").getFullPathName()));
}

namespace
{
juce::StringArray getFoundPaths (const phazite::Library& library, const juce::String& query)
{
    juce::StringArray paths;

    for (const auto& item : library.search (query))
        paths.add (item.file.getFullPathName());

    return paths;
}
} // namespace

TEST_CASE ("Search gives what it finds alike in the same order from a kept index as from the walk, where nothing changed")
{
    // Two sounds of one name: one in a folder that comes before it, one in the root (the walk lists the folder's first).
    TemporaryFolder temp;
    const auto sounds = temp.folder.getChildFile ("Sounds"), facts = temp.folder.getChildFile ("Settings/Library facts.txt");
    writeSound (sounds.getChildFile ("Kick.wav"), 0.1);
    writeSound (sounds.getChildFile ("A/Kick.wav"), 0.1);
    writeSound (sounds.getChildFile ("B/Kick.wav"), 0.1);
    phazite::Settings settings;
    settings.set (phazite::Settings::browserFolders, juce::StringArray { sounds.getFullPathName() });

    {
        phazite::Library first (phazite::test::getEngineContext(), settings, {}, {}, {}, facts);
        REQUIRE (phazite::test::runTimersUntil ([&first] { return ! first.isIndexing(); }));
    }

    HeldWalks held (sounds);
    phazite::Library library (phazite::test::getEngineContext(), settings, {}, {}, {}, facts, held.makeHook());
    REQUIRE (phazite::test::runTimersUntil ([&library] { return library.getIndex()->size() == 3; }));
    const auto fromKept = getFoundPaths (library, "kick");
    REQUIRE (fromKept.size() == 3);

    held.state->going = true;
    REQUIRE (phazite::test::runTimersUntil ([&library] { return ! library.isIndexing(); }));
    CHECK (getFoundPaths (library, "kick") == fromKept);
}

TEST_CASE ("An instrument's file is an instrument in the index, listed and searched alike from the walk, the disk and a kept index")
{
    // An SFZ file, and one of the kind Phazite's own instruments are, which a user can have in a folder too.
    for (const auto* instrument : { "Upright/Upright.sfz", "Upright/Upright.phaziteinstrument" })
    {
        CAPTURE (instrument);
        TemporaryFolder temp;
        const auto sounds = temp.folder.getChildFile ("Sounds"), facts = temp.folder.getChildFile ("Settings/Library facts.txt");
        writeSound (sounds.getChildFile ("Upright/soft.wav"), 0.1);
        REQUIRE (sounds.getChildFile (instrument).replaceWithText ("<region> sample=soft.wav\n"));
        REQUIRE (sounds.getChildFile ("Upright/Upright.txt").replaceWithText ("not an instrument"));
        phazite::Settings settings;
        settings.set (phazite::Settings::browserFolders, juce::StringArray { sounds.getFullPathName() });

        const auto check = [&sounds] (const phazite::Library& library, const char* where)
        {
            CAPTURE (where);
            const auto listed = library.listFolder (sounds.getChildFile ("Upright"));
            REQUIRE (listed.size() == 2);
            CHECK (listed[0].name == juce::String ("soft"));
            CHECK (listed[0].kind == phazite::LibraryItem::Kind::sound);
            CHECK (listed[1].name == juce::String ("Upright"));
            CHECK (listed[1].kind == phazite::LibraryItem::Kind::instrumentFile);
            CHECK (listed[1].tags == juce::StringArray { "Instrument" });

            const auto found = library.search ("upright");
            REQUIRE (found.size() == 3); // the instrument by its name, the sound by its folder's, then the folder
            CHECK (found[0].kind == phazite::LibraryItem::Kind::instrumentFile);

            // A sound's tags are counted for the filters; an instrument's aren't.
            CHECK (library.getWholeIndex()->soundTags.count ("Instrument") == 0);
        };

        {
            phazite::Library first (phazite::test::getEngineContext(), settings, {}, {}, {}, facts);
            REQUIRE (phazite::test::runTimersUntil ([&first] { return ! first.isIndexing(); }));
            check (first, "walked");
        }

        HeldWalks held (sounds);
        phazite::Library library (phazite::test::getEngineContext(), settings, {}, {}, {}, facts, held.makeHook());
        REQUIRE (phazite::test::runTimersUntil ([&library] { return library.getIndex()->size() == 2; }));
        check (library, "kept");
        held.state->going = true;
        REQUIRE (phazite::test::runTimersUntil ([&library] { return ! library.isIndexing(); }));
    }
}

TEST_CASE ("A preset saved into a folder taken out of the browser since doesn't come back with the next walk")
{
    TemporaryFolder temp;
    const auto mine = temp.folder.getChildFile ("Mine");
    writeSound (mine.getChildFile ("Kick.wav"), 0.1);

    phazite::Settings settings;
    phazite::Library library (phazite::test::getEngineContext(), settings, {});
    library.addUserFolder (mine);
    REQUIRE (phazite::test::runTimersUntil ([&library] { return ! library.isIndexing(); }));

    const auto preset = mine.getChildFile ("My Presets/Bright.phazitepreset");
    writePreset (preset, "EQ", false);
    library.notePresetSaved (preset);
    REQUIRE (phazite::test::runTimersUntil ([&library] { return ! library.isIndexing(); }));
    REQUIRE (countIndexed (library, preset) == 1);

    library.removeUserFolder (mine);
    REQUIRE (phazite::test::runTimersUntil ([&library] { return ! library.isIndexing(); }));
    CHECK (countIndexed (library, preset) == 0);
    CHECK_FALSE (library.getWholeIndex()->find (preset.getParentDirectory().getFullPathName()).has_value());
}

TEST_CASE ("Presets saved one after another keep the index once, and one saved while a walk is under way leaves it to the walk")
{
    TemporaryFolder temp;
    const auto presets = temp.folder.getChildFile ("Presets"), facts = temp.folder.getChildFile ("Settings/Library facts.txt");
    const auto kept = facts.getSiblingFile ("Library index.bin");
    writePreset (presets.getChildFile ("EQ/Bright.phazitepreset"), "EQ", false);

    phazite::Settings settings;
    phazite::Library library (phazite::test::getEngineContext(), settings, {}, presets, {}, facts);
    REQUIRE (phazite::test::runTimersUntil ([&library] { return ! library.isIndexing(); }));
    REQUIRE (kept.existsAsFile());

    const auto writes = std::make_shared<std::atomic<int>> (0);
    const phazite::WholeFileHook counted (
        [writes, kept] (const juce::File& file)
        {
            if (file == kept)
                ++*writes;

            return true;
        });

    // Five told of at once (the first one's header held until all are): written once, as the last is in.
    const auto told = std::make_shared<std::atomic<bool>> (false);
    library.setBeforeHeader (
        [told] (const juce::File&)
        {
            for (const auto since = juce::Time::getMillisecondCounterHiRes();
                 ! told->load() && juce::Time::getMillisecondCounterHiRes() - since < phazite::test::hangTimeout;)
                juce::Thread::sleep (1);
        });

    for (int i = 0; i < 5; ++i)
    {
        const auto preset = presets.getChildFile ("EQ/Saved " + juce::String (i) + ".phazitepreset");
        writePreset (preset, "EQ", false);
        library.notePresetSaved (preset);
    }

    *told = true;
    REQUIRE (phazite::test::runTimersUntil ([&library, writes] { return ! library.isIndexing() && writes->load() >= 1; }));
    CHECK (library.search ("saved").size() == 5);
    CHECK (writes->load() == 1);
    library.setBeforeHeader (nullptr);

    // One told of while a walk is held: nothing written until the walk ends, which writes it with the preset.
    *writes = 0;
    HeldWalks held (presets);
    library.setBeforeWalkListing (held.makeHook());
    library.refresh();
    REQUIRE (phazite::test::runTimersUntil ([&held] { return held.state->holding.load() == 1; }));

    const auto during = presets.getChildFile ("EQ/During.phazitepreset");
    writePreset (during, "EQ", false);
    library.notePresetSaved (during);
    REQUIRE (phazite::test::runTimersUntil ([&library] { return library.search ("during").size() == 1; }));
    CHECK (writes->load() == 0);

    held.state->going = true;
    REQUIRE (phazite::test::runTimersUntil ([&library] { return ! library.isIndexing(); }));
    CHECK (writes->load() == 1);
    library.setBeforeWalkListing (nullptr);
}

TEST_CASE ("A preset with a text longer than the kept index takes is left out of it, and the rest of it is read")
{
    TemporaryFolder temp;
    const auto presets = temp.folder.getChildFile ("Presets"), facts = temp.folder.getChildFile ("Settings/Library facts.txt");
    writePreset (presets.getChildFile ("EQ/Bright.phazitepreset"), "EQ", false);
    writePreset (presets.getChildFile ("Long/Odd.phazitepreset"), juce::String::repeatedString ("X", 40000), false);

    phazite::Settings settings;

    {
        phazite::Library first (phazite::test::getEngineContext(), settings, {}, presets, {}, facts);
        REQUIRE (phazite::test::runTimersUntil ([&first] { return ! first.isIndexing(); }));
        REQUIRE (first.search ("odd").size() == 1);
    }

    // Read at the next start, the walk held until the read has ended: the rest is in, and the walk brings the long one.
    HeldWalks held (presets);
    phazite::Library library (phazite::test::getEngineContext(), settings, {}, presets, {}, facts, held.makeHook());
    REQUIRE (phazite::test::runTimersUntil ([&held] { return held.state->holding.load() == 1; }));
    REQUIRE (phazite::test::runTimersUntil ([] { return phazite::Library::getWalksUnderWay() == 1; }));
    CHECK (library.search ("bright").size() == 1);
    CHECK (library.search ("odd").empty());

    held.state->going = true;
    REQUIRE (phazite::test::runTimersUntil ([&library] { return ! library.isIndexing(); }));
    CHECK (library.search ("odd").size() == 1);
}

TEST_CASE ("A preset saved before the first walk is in doesn't make its folder count as walked")
{
    // The presets' folders not known yet (BrowserModel's rows "not known", not "none") until the walk is in.
    TemporaryFolder temp;
    const auto presets = temp.folder.getChildFile ("Presets"), factory = temp.folder.getChildFile ("Factory");
    writePreset (presets.getChildFile ("EQ/Bright.phazitepreset"), "EQ", false);
    writePreset (factory.getChildFile ("Synth/Bass/Sub.phazitepreset"), "Synth", true);

    phazite::Settings settings;
    HeldWalks held (presets);
    phazite::Library library (phazite::test::getEngineContext(), settings, {}, presets, factory, {}, held.makeHook());
    REQUIRE (phazite::test::runTimersUntil ([&held] { return held.state->holding.load() == 1; }));

    const auto saved = presets.getChildFile ("EQ/Saved.phazitepreset");
    writePreset (saved, "EQ", false);
    library.notePresetSaved (saved);
    REQUIRE (phazite::test::runTimersUntil ([&library, saved] { return countIndexed (library, saved) == 1; }));
    CHECK (library.getWholeIndex()->walkedRoots.isEmpty());
    CHECK (library.isIndexing());

    held.state->going = true;
    REQUIRE (phazite::test::runTimersUntil ([&library] { return ! library.isIndexing(); }));
    CHECK (countIndexed (library, saved) == 1);
    CHECK (library.getWholeIndex()->walkedRoots.size() == 2);
}

TEST_CASE ("A loop previews in time with the project, and a one-shot as it is")
{
    TemporaryFolder temp;
    const auto song = phazite::createSong();
    phazite::setTempo (*song, 100.0);
    phazite::ProjectContext context (phazite::test::getEngineContext()); // with the project open
    setSong (context, song.get());

    // Two bars at the tempo in its name.
    const auto loop = writeSound (temp.folder.getChildFile ("Break 120 BPM.wav"), 4.0);
    const auto kick = writeSound (temp.folder.getChildFile ("Kick.wav"), 0.4);

    const auto previewerOwner = phazite::createPreviewer (phazite::test::getEngineContext());
    auto& previewer = *previewerOwner;
    REQUIRE (previewer.play (loop, context));
    CHECK (previewer.isInTime());
    CHECK (previewer.getFile() == loop);

    REQUIRE (previewer.play (kick, context));
    CHECK_FALSE (previewer.isInTime());

    previewer.stop();
    CHECK (previewer.getFile() == juce::File());
    CHECK_FALSE (previewer.play (temp.folder.getChildFile ("Missing.wav"), context));
    setSong (context, nullptr);
}

TEST_CASE ("Sounds named as Phazite Sounds names them get their folders' tags, and those with a tempo play in time")
{
    // A few sounds laid out as the pack lays out its own (recipes.json in the phazite-sounds repository).
    TemporaryFolder temp;
    const auto& pack = temp.folder;
    const auto kick = writeSound (pack.getChildFile ("Drums/Kicks/Kick Punchy.wav"), 0.5);
    const auto bass = writeSound (pack.getChildFile ("808s/808 Long F.wav"), 2.0);
    const auto riser = writeSound (pack.getChildFile ("FX/Riser 4 Bars 128 BPM.wav"), 4 * 4 * 60.0 / 128.0);
    const auto loop = writeSound (pack.getChildFile ("Loops/House 124 BPM.wav"), 2 * 4 * 60.0 / 124.0);

    CHECK (phazite::getSoundTags (kick, pack).contains ("Kick"));
    CHECK (phazite::getSoundTags (bass, pack).contains ("Bass"));

    const auto riserTags = phazite::getSoundTags (riser, pack);
    CHECK (riserTags.contains ("FX"));
    CHECK (riserTags.contains ("One-shot"));

    const auto loopTags = phazite::getSoundTags (loop, pack);
    CHECK (loopTags.contains ("Loop"));
    CHECK (loopTags.contains ("124 BPM"));

    // A sound whose name gives a tempo, and which lasts whole bars at it, plays in time.
    for (const auto& file : { riser, loop })
    {
        INFO (file.getFileName());
        CHECK (phazite::getAudioFileInfo (file).loopBeats > 0.0);
    }
}

TEST_CASE ("An audio file is a loop with beats from its loop data, or from a tempo in its name at which it lasts whole bars")
{
    TemporaryFolder temp;

    // Two seconds at 120 BPM: four beats, a bar. At 90 BPM, three beats, no whole bar; a kick, no tempo at all.
    const auto loop = phazite::getAudioFileInfo (writeSound (temp.folder.getChildFile ("Break 120 BPM.wav"), 2.0));
    CHECK (loop.isValid());
    CHECK (loop.numChannels == 1);
    CHECK (loop.getSeconds() == doctest::Approx (2.0));
    CHECK (loop.loopBeats == doctest::Approx (4.0));
    CHECK (phazite::getAudioFileInfo (writeSound (temp.folder.getChildFile ("Break 90 BPM.wav"), 2.0)).loopBeats == 0.0);
    CHECK (phazite::getAudioFileInfo (writeSound (temp.folder.getChildFile ("Kick.wav"), 2.0)).loopBeats == 0.0);

    // A WAV file's acid chunk says its beats whatever its name, unless it plays once.
    const auto withLoopData = [&temp] (const juce::String& name, bool oneShot)
    {
        const auto file = temp.folder.getChildFile (name);
        juce::AudioBuffer<float> silence (1, 44100);
        silence.clear();
        std::unordered_map<juce::String, juce::String> data;
        data[juce::WavAudioFormat::acidBeats] = "8";
        data[juce::WavAudioFormat::acidOneShot] = oneShot ? "1" : "0";
        std::unique_ptr<juce::OutputStream> stream = std::make_unique<juce::FileOutputStream> (file);

        if (auto writer = juce::WavAudioFormat().createWriterFor (
                stream,
                juce::AudioFormatWriterOptions {}.withSampleRate (44100.0).withNumChannels (1).withBitsPerSample (16).withMetadataValues (
                    data)))
            writer->writeFromAudioSampleBuffer (silence, 0, silence.getNumSamples());

        return phazite::getAudioFileInfo (file);
    };

    CHECK (withLoopData ("Pad.wav", false).loopBeats == doctest::Approx (8.0));
    CHECK (withLoopData ("Hit 120 BPM.wav", true).loopBeats == 0.0);

    // Written again where it was, it is read again.
    writeSound (temp.folder.getChildFile ("Break 120 BPM.wav"), 4.0);
    CHECK (phazite::getAudioFileInfo (temp.folder.getChildFile ("Break 120 BPM.wav")).loopBeats == doctest::Approx (8.0));
}
