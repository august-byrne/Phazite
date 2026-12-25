// SPDX-License-Identifier: AGPL-3.0-or-later
// What the Versions view shows, as the model describes it without a window (model/versions/VersionsViewModel.h): each state the
// view can be in, by value.
#include "TestEngine.h"
#include "TestHelpers.h"
#include "TestSong.h"
#include "UiTestHelpers.h"
#include "model/project/internal/Project.h"
#include "model/project/internal/ProjectContext.h"
#include "model/versions/VersionsModel.h"
#include "model/versions/VersionsViewModel.h"

#include <algorithm>
#include <optional>
#include <vector>

namespace
{
using namespace phazite::test;
using Description = phazite::VersionsViewDescription;
using Rows = std::vector<Description::HistoryRow>;
using Lines = std::vector<Description::HistoryLine>;

phazite::VersionsViewState makeState (bool showsAutomaticSaves = true)
{
    return { .showsAutomaticSaves = showsAutomaticSaves, .saveKey = "Ctrl+Enter" };
}

// As the view asks for it, once the changes are worked out.
Description describe (phazite::ProjectContext& context, const phazite::VersionsViewState& state = makeState())
{
    return phazite::describeVersionsView (withChangesIn (context), state);
}

// The history's lines by their rows, top first (the description lists a version's in the order of the versions' ids).
Lines getLinesByRow (const Description& d)
{
    auto lines = d.historyLines;
    std::sort (lines.begin(), lines.end(),
               [] (const auto& a, const auto& b) { return a.top != b.top ? a.top < b.top : a.bottom < b.bottom; });
    return lines;
}

juce::String keepVersion (phazite::ProjectContext& context, const juce::String& name)
{
    REQUIRE (waitForVersionHistory (context));
    phazite::setVersionDraft (context, name, {});
    std::optional<juce::Result> result;
    REQUIRE (phazite::saveVersion (context, [&result] (juce::Result r) { result = r; }));
    REQUIRE (dispatchMessagesUntil ([&result] { return result.has_value(); }, versionHistoryTimeout));
    REQUIRE (result->wasOk());
    REQUIRE (waitForVersionHistory (context));
    return phazite::getLastVersion (context)->id;
}

juce::String findBranch (const phazite::ProjectContext& context, const juce::String& name)
{
    for (const auto& branch : phazite::getBranches (context))
        if (branch.name == name)
            return branch.id;

    return {};
}
} // namespace

TEST_CASE ("With no project open, or one never saved, the Versions view says that versions start once the project has a file")
{
    phazite::ProjectContext context { getEngineContext() };
    const auto none = phazite::describeVersionsView (context, makeState());
    CHECK_FALSE (none.hasProject);
    CHECK_FALSE (none.keepsVersions);
    CHECK (none.emptyText == "Versions start once the project has a file.");
    CHECK_FALSE (none.branch.has_value());
    CHECK (none.versions.empty());
    CHECK (none.historyRows == Rows { {} }); // the changes' row alone
    CHECK (none.historyLines.empty());
    CHECK (none.changesHeading == Description::Heading { "Changes", {}, 0 });
    CHECK_FALSE (none.canSave);
    CHECK (none.saveText == "Save Version");
    CHECK (none.fieldPrompt == "Name this version (Ctrl+Enter to save it)");
    CHECK (none.roomText.isEmpty());
    CHECK (none.newerText.isEmpty());
    CHECK_FALSE (none.offersTakeNewer);
    CHECK (none.openBar == Description::OpenBar {});
    CHECK (none.undoHistory.steps.empty());
    CHECK (phazite::describeVersionsView (context, makeState()) == none); // asked again: the same

    const auto song = phazite::createSong();
    phazite::setSong (context, song.get());
    const auto neverSaved = phazite::describeVersionsView (context, makeState());
    CHECK (neverSaved.hasProject);
    CHECK_FALSE (neverSaved.keepsVersions);
    CHECK (neverSaved.emptyText == "Versions start once the project has a file.");
    CHECK_FALSE (neverSaved.branch.has_value());
    CHECK (neverSaved.historyRows == Rows { {} });
    CHECK_FALSE (neverSaved.canSave);
    CHECK (neverSaved.fieldPrompt == "Name this version (Ctrl+Enter to save it)");
    CHECK (neverSaved != none);
    phazite::setSong (context, nullptr);
}

TEST_CASE ("A project's first version on main shows no changes; a track added is one, which names the version Save Version would save")
{
    TestSong s;
    REQUIRE (waitForVersionHistory (s.context));
    const auto first = describe (s.context);
    REQUIRE (first.versions.size() == 1);
    REQUIRE (first.branch.has_value());
    const auto initial = first.versions[0].id;
    const auto main = first.branch->id;
    CHECK (first.hasProject);
    CHECK (first.keepsVersions);
    CHECK (first.branch->name == "main");
    CHECK (first.branches.size() == 1);
    CHECK (first.lastVersion == initial);
    CHECK (first.changesFollow == initial);
    CHECK (first.lines == Description::Lines::changes);
    CHECK (first.changes.empty());
    CHECK (first.emptyText == "No changes since the last version.");
    CHECK (first.changesHeading == Description::Heading { "Changes", {}, 0 });
    CHECK (first.changesActions);
    CHECK_FALSE (first.showsDone);
    CHECK_FALSE (first.showsMerge);
    CHECK_FALSE (first.showsCancel);
    CHECK_FALSE (first.canSave);
    CHECK (first.saveText == "Save Version");
    CHECK (first.fieldPrompt == "Name this version (Ctrl+Enter to save it on 'main')");
    CHECK (first.roomText.startsWith ("Versions take "));
    CHECK (first.roomText.contains (", bounces "));
    CHECK_FALSE (first.anyBounce);
    CHECK (first.historyRows == Rows { {}, { .version = 0 } });
    CHECK (first.historyLines == Lines { { 0, 1, 0, 0, true, main } });
    CHECK (first.getHistoryRow (initial) == 1);
    CHECK (first.getHistoryRow ({}) == 0);
    CHECK (first.getRowVersion (0) == nullptr);
    CHECK (first.getRowVersion (1) == &first.versions[0]);
    CHECK (describe (s.context) == first); // nothing changed: the same

    s.addTrack ("Drums");
    REQUIRE (dispatchMessagesUntil ([&s] { return phazite::hasSomethingToCommit (withChangesIn (s.context)); }));
    const auto changed = describe (s.context);
    REQUIRE (changed.changes.size() == 1);
    CHECK (changed.changes[0].name == "Drums");
    CHECK (changed.changes[0].kind == phazite::VersionChange::Kind::added);
    CHECK (changed.lines == Description::Lines::changes);
    CHECK (changed.getNumChanges() == 1);
    CHECK (changed.changesHeading == Description::Heading { "Changes", {}, 1 });
    CHECK (changed.emptyText.isEmpty());
    CHECK (changed.changesActions);
    CHECK (changed.canSave);
    CHECK (changed.fieldPrompt == "Add Drums (Ctrl+Enter to save it on 'main')");
    CHECK_FALSE (changed.undoHistory.steps.empty());
    CHECK (changed != first);

    // A name typed, as the model holds it: the field shows the draft, the note on the lines after the name.
    phazite::setVersionDraft (s.context, "Drums in", "With a fill");
    CHECK (describe (s.context).draft == "Drums in\nWith a fill");
    CHECK (phazite::getVersionDraft (s.context) == "Drums in\nWith a fill");
}

TEST_CASE ("The automatic saves between two versions: one alone a row, more folded into a group the view unfolds, none while hidden")
{
    TestSong s;
    const auto bass = s.addTrack ("Bass");
    const auto first = keepVersion (s.context, "First");

    // Changes discarded: the song as it was before, an automatic save since "First", each time.
    const auto discardChange = [&s, bass] (float volume)
    {
        s.setVolume (bass, volume);
        REQUIRE (dispatchMessagesUntil ([&s] { return phazite::countChanges (withChangesIn (s.context)) > 0; }));
        REQUIRE (finished (s.context, [&s] { return phazite::discardAllChanges (s.context); }));
        REQUIRE (waitForVersionHistory (s.context));
    };

    discardChange (-6.0f);
    auto state = makeState();
    const auto alone = describe (s.context, state);
    REQUIRE (alone.snapshots.size() == 1);
    REQUIRE (alone.versions.size() == 2);
    CHECK (alone.versions[0].id == first);
    CHECK (alone.historyRows == Rows { {}, { .snapshot = 0 }, { .version = 0 }, { .version = 1 } });
    CHECK (alone.snapshotGroups.empty());
    CHECK (alone.getRowSnapshot (1) == &alone.snapshots[0]);
    CHECK (alone.getSnapshotRow (0) == 1);
    CHECK (alone.getSnapshotGroupRow (0) == -1);

    discardChange (-3.0f);
    const auto folded = describe (s.context, state);
    REQUIRE (folded.snapshots.size() == 2);
    CHECK (folded.snapshotGroups == std::vector<Description::SnapshotGroup> { { 0, 2, first } });
    CHECK (folded.historyRows == Rows { {}, { .group = 0 }, { .version = 0 }, { .version = 1 } });
    CHECK (folded.getRowGroup (1) == &folded.snapshotGroups[0]);
    CHECK (folded.getRowSnapshot (1) == nullptr);
    CHECK (folded.getSnapshotRow (0) == -1);
    CHECK (folded.getSnapshotGroupRow (1) == 1);
    CHECK (folded.getHistoryRow (first) == 2);

    // Unfolded by the view: a row each under the group's, and the lines from the changes' row past them.
    state.unfoldedGroups.insert (first);
    const auto unfolded = describe (s.context, state);
    CHECK (
        unfolded.historyRows
        == Rows { {}, { .group = 0 }, { .snapshot = 0, .group = 0 }, { .snapshot = 1, .group = 0 }, { .version = 0 }, { .version = 1 } });
    CHECK (unfolded.getRowGroup (2) == nullptr);
    CHECK (unfolded.getRowSnapshot (3) == &unfolded.snapshots[1]);
    CHECK (unfolded.getSnapshotRow (1) == 3);
    CHECK (unfolded.getHistoryRow (first) == 4);
    REQUIRE (unfolded.branch.has_value());
    CHECK (getLinesByRow (unfolded) == Lines { { 0, 4, 0, 0, true, unfolded.branch->id }, { 4, 5, 0, 0, true, unfolded.branch->id } });

    // Hidden: kept, but not listed.
    state.showsAutomaticSaves = false;
    const auto hidden = describe (s.context, state);
    CHECK (hidden.snapshots.size() == 2);
    CHECK (hidden.snapshotGroups.empty());
    CHECK (hidden.historyRows == Rows { {}, { .version = 0 }, { .version = 1 } });
}

TEST_CASE ("A history with branches: each version on its branch's line, and a version unfolded with what it changed under it")
{
    TestSong s;
    const auto bass = s.addTrack ("Bass");
    const auto verse = keepVersion (s.context, "Verse");
    const auto idea = phazite::newBranchNamed (s.context, "Idea");
    REQUIRE (idea.isNotEmpty());
    REQUIRE (waitForVersionHistory (s.context));
    s.setVolume (bass, -6.0f);
    const auto quieter = keepVersion (s.context, "Quieter");

    auto state = makeState (false); // the automatic saves, which time takes too, aside
    const auto d = describe (s.context, state);
    REQUIRE (d.versions.size() == 3);
    CHECK (d.versions[0].id == quieter);
    CHECK (d.versions[1].id == verse);
    REQUIRE (d.branches.size() == 2);
    const auto main = d.branches[0].id;
    REQUIRE (d.branch.has_value());
    CHECK (d.branch->id == idea);
    CHECK (d.getBranchID() == idea);
    CHECK (d.getBranchName (main) == "main");
    CHECK (d.getBranchName ("none") == juce::String());
    CHECK (d.getLane (main) == 0);
    CHECK (d.getLane (idea) == 1);
    CHECK (d.lastVersion == quieter);
    CHECK (d.changesFollow == quieter);
    CHECK (d.historyRows == Rows { {}, { .version = 0 }, { .version = 1 }, { .version = 2 } });
    CHECK (getLinesByRow (d) == Lines { { 0, 1, 1, 1, true, idea }, { 1, 2, 1, 0, true, idea }, { 2, 3, 0, 0, true, main } });
    CHECK (d.fieldPrompt == "Name this version (Ctrl+Enter to save it on 'Idea')");
    CHECK (d.emptyText == "No changes since the last version.");

    // Unfolded: what it changed under it, pushing the rows below down, and their lines with them.
    juce::ignoreUnused (phazite::getVersionChanges (s.context, quieter)); // read in the background, the first time
    REQUIRE (dispatchMessagesUntil ([&s, &quieter] { return ! phazite::isReadingVersionChanges (s.context, quieter); }));
    state.unfoldedVersion = quieter;
    const auto unfolded = describe (s.context, state);
    CHECK (unfolded.unfoldedVersion == quieter);
    REQUIRE (unfolded.unfoldedChanges.size() == 1);
    CHECK (unfolded.unfoldedChanges[0].name == "Bass");
    CHECK (unfolded.historyRows == Rows { {}, { .version = 0 }, { .version = 0, .change = 0 }, { .version = 1 }, { .version = 2 } });
    CHECK (unfolded.getRowVersion (2) == nullptr);
    CHECK (unfolded.getRowChange (2) == &unfolded.unfoldedChanges[0]);
    CHECK (unfolded.getLineVersion (2) == &unfolded.versions[0]);
    CHECK (unfolded.getHistoryRow (verse) == 3);
    CHECK (getLinesByRow (unfolded) == Lines { { 0, 1, 1, 1, true, idea }, { 1, 3, 1, 0, true, idea }, { 3, 4, 0, 0, true, main } });

    // A version the history no longer lists is folded.
    state.unfoldedVersion = "gone";
    const auto gone = describe (s.context, state);
    CHECK (gone.unfoldedVersion.isEmpty());
    CHECK (gone.unfoldedChanges.empty());
    CHECK (gone == d);
}

TEST_CASE ("A merge's lines, with Merge and Cancel; then, taken, its conflicts while it waits for its version")
{
    TestSong s;
    const auto bass = s.addTrack ("Bass"), drums = s.addTrack ("Drums");
    keepVersion (s.context, "First");
    const auto idea = phazite::newBranchNamed (s.context, "Idea");
    REQUIRE (idea.isNotEmpty());
    REQUIRE (waitForVersionHistory (s.context));
    s.setVolume (bass, -6.0f);
    s.setVolume (drums, -6.0f);
    keepVersion (s.context, "Quieter");
    REQUIRE (finished (s.context, [&s] { return phazite::switchBranch (s.context, findBranch (s.context, "main"), s.save); }));
    s.setVolume (bass, -3.0f);
    keepVersion (s.context, "Bass down a little");

    REQUIRE (finished (s.context, [&s, &idea] { return phazite::mergeBranch (s.context, idea); }));
    const auto listed = describe (s.context, makeState (false));
    CHECK (listed.lines == Description::Lines::merge);
    REQUIRE (listed.mergeLines.size() == 2);
    CHECK (listed.getNumChanges() == 2);
    CHECK (listed.changesHeading == Description::Heading { "Merge", "\"Quieter\" into main", 2 });
    CHECK (listed.showsMerge);
    CHECK (listed.showsCancel);
    CHECK_FALSE (listed.showsDone);
    CHECK_FALSE (listed.changesActions);
    CHECK_FALSE (listed.merging);
    CHECK (listed.emptyText.isEmpty());

    REQUIRE (phazite::finishMerge (s.context));
    REQUIRE (waitForVersionHistory (s.context));
    const auto waiting = describe (s.context, makeState (false));
    CHECK (waiting.lines == Description::Lines::clashes);
    REQUIRE (waiting.clashes.size() == 1);
    CHECK (waiting.clashes[0].line == "Bass");
    CHECK (waiting.changesHeading == Description::Heading { "Merge Changes", {}, 1 });
    CHECK (waiting.merging);
    CHECK (waiting.showsCancel);
    CHECK_FALSE (waiting.showsMerge);
    CHECK_FALSE (waiting.changesActions);
    CHECK (waiting.emptyText.startsWith ("Merging \"Quieter\": save a version to finish."));
    CHECK (juce::StringArray::fromLines (waiting.emptyText).size() == 1 + phazite::getMergeNotes (s.context).size());
}

TEST_CASE ("A version open in the song's place: the bar says so with Back to Now; and a version compared with the song, with Done")
{
    TestSong s;
    const auto bass = s.addTrack ("Bass");
    const auto first = keepVersion (s.context, "First");
    s.setVolume (bass, -6.0f);
    keepVersion (s.context, "Quieter");

    REQUIRE (finished (s.context, [&s, &first] { return phazite::openVersion (s.context, first, s.save); }));
    const auto open = phazite::describeVersionsView (s.context, makeState (false)); // the changes stay Now's meanwhile
    CHECK (open.openBar.version == first);
    CHECK (open.openBar.text.startsWith ("Looking at \"First\""));
    CHECK (open.openBar.text.endsWith ("\nThe changes below are the song's own (Now)."));
    CHECK (open.openBar.whyNotBack.isEmpty());
    CHECK_FALSE (open.openBar.offersBounce);
    CHECK (phazite::describeOpenVersionBar (s.context, open.versions) == open.openBar);

    REQUIRE (finished (s.context, [&s] { return phazite::backToNow (s.context); }));
    CHECK (describe (s.context, makeState (false)).openBar == Description::OpenBar {});

    // Compared with "First": what differs from it, and Done back to the changes, which can't be discarded meanwhile.
    REQUIRE (finished (s.context, [&s, &first] { return phazite::compareWithVersion (s.context, first); }));
    const auto compared = describe (s.context, makeState (false));
    CHECK (compared.changesHeading == Description::Heading { "Compare with", "\"First\"", 1 });
    REQUIRE (compared.changes.size() == 1);
    CHECK (compared.changes[0].name == "Bass");
    CHECK (compared.showsDone);
    CHECK_FALSE (compared.changesActions);
    CHECK (compared.emptyText.isEmpty());
}
