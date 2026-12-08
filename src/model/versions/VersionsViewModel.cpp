// SPDX-License-Identifier: AGPL-3.0-or-later
#include "VersionsViewModel.h"

#include <PhaziteText/model-versions.h>

#include <algorithm>
#include <limits>
#include <map>
#include <utility>

namespace phazite
{
namespace words = ::phazite::text::model::versions;

namespace
{
    using Description = VersionsViewDescription;

    // The history's rows: the changes, then each version, and under the one unfolded, a row for each line it changed; and
    // before each version, the automatic saves taken since it (on whichever branch), newest first as they are listed, so that
    // the rows go back in time from the top: one alone as its own row, more as a group's row, with a row for each under it
    // while the group is unfolded. None of them while they are switched off.
    void addHistoryRows (Description& d, const VersionsViewState& state)
    {
        d.historyRows.push_back ({});
        int next = 0;
        const auto addSnapshotsSince = [&d, &state, &next] (juce::int64 time, const juce::String& versionID)
        {
            const auto first = next;

            while (next < (int) d.snapshots.size() && d.snapshots[(size_t) next].time > time)
                ++next;

            if (! state.showsAutomaticSaves || next == first)
                return;

            if (next == first + 1)
            {
                d.historyRows.push_back ({ .snapshot = first });
                return;
            }

            const auto group = (int) d.snapshotGroups.size();
            d.snapshotGroups.push_back ({ first, next - first, versionID });
            d.historyRows.push_back ({ .group = group });

            if (state.unfoldedGroups.count (versionID) > 0)
                for (int i = first; i < next; ++i)
                    d.historyRows.push_back ({ .snapshot = i, .group = group });
        };

        for (int i = 0; i < (int) d.versions.size(); ++i)
        {
            addSnapshotsSince (d.versions[(size_t) i].saved.toMilliseconds(), d.versions[(size_t) i].id);
            d.historyRows.push_back ({ .version = i });

            if (d.versions[(size_t) i].id == d.unfoldedVersion)
                for (int c = 0; c < (int) d.unfoldedChanges.size(); ++c)
                    d.historyRows.push_back ({ .version = i, .change = c });
        }

        addSnapshotsSince (std::numeric_limits<juce::int64>::min(), {}); // those older than every version
    }

    // Each version's lines to the versions it follows, and the changes' row's to the version the song grew from (or, on a
    // branch without versions yet, the one it was made from), by their rows, which the lines under the version unfolded push
    // down.
    void addHistoryLines (Description& d)
    {
        std::map<juce::String, std::pair<int, juce::String>> rows; // a version's row and branch

        for (int row = 0; row < (int) d.historyRows.size(); ++row)
            if (const auto* version = d.getRowVersion (row))
                rows[version->id] = { row, version->branch };

        const auto addLine = [&d, &rows] (int row, const juce::String& branch, const juce::String& parent, bool first)
        {
            const auto found = rows.find (parent);

            if (found == rows.end())
                return;

            const auto& [parentRow, parentBranch] = found->second;
            d.historyLines.push_back (
                { row, parentRow, d.getLane (branch), d.getLane (parentBranch), first, first ? branch : parentBranch });
        };

        addLine (0, d.getBranchID(), d.changesFollow, true);

        for (const auto& [id, place] : rows)
            if (const auto* version = d.getRowVersion (place.first))
                for (int p = 0; p < version->parents.size(); ++p)
                    addLine (place.first, version->branch, version->parents[p], p == 0);
    }

    // What needs saying first: a first save copying the versions (why saving a version, merging and switching are greyed), a
    // branch whose last version can't be read, a bounce or a restore that failed in part, a merge that waits otherwise than
    // it was taken, what Verify History found, a line that went its own way on another computer; else the room the history
    // takes.
    juce::String describeRoom (const ProjectContext& context, const Description& d, bool savingProject)
    {
        juce::String notice;

        for (const auto& text :
             { savingProject ? juce::String (words::view::savingProject) : juce::String(), getSaveProblem (context),
               getReadingProblem (context), getHeadProblem (context), getBaseProblem (context), getBounceProblem (context),
               getRestoreProblem (context), getMergeProblem (context), describeHistoryCheck (context), describeDivergence (context) })
            if (notice.isEmpty())
                notice = text;

        if (notice.isNotEmpty() || d.versions.empty())
            return notice;

        const auto room = getVersionsRoom (context);
        return words::view::room (juce::File::descriptionOfSizeInBytes (room.songs), juce::File::descriptionOfSizeInBytes (room.bounces));
    }

    // The heading of the list of changes, and what there is to say while it lists nothing, and while a merge waits for its
    // version.
    void describeChanges (const ProjectContext& context, Description& d)
    {
        const auto compared = getComparedVersion (context);
        const auto merged = describeMerge (context);
        const auto branchName = d.branch.has_value() ? d.branch->name : juce::String();
        const auto count = d.getNumChanges();
        juce::String comparedName;

        for (const auto& version : d.versions)
            if (version.id == compared)
                comparedName = version.name;

        d.changesHeading = d.lines == Description::Lines::merge
                               ? Description::Heading { words::view::merge, words::view::mergeInto (merged, branchName), count }
                           : d.lines == Description::Lines::clashes ? Description::Heading { words::view::mergeChanges, {}, count }
                           : compared.isNotEmpty()
                               ? Description::Heading { words::view::compareWith, words::names::quoted (comparedName), count }
                               : Description::Heading { words::view::changes, {}, count };

        d.merging = isMerging (context);
        d.changesActions = d.lines == Description::Lines::changes && compared.isEmpty();
        d.showsDone = d.lines == Description::Lines::changes && compared.isNotEmpty();
        d.showsMerge = d.lines == Description::Lines::merge;
        d.showsCancel = d.lines == Description::Lines::merge || d.merging; // a merge waiting for its version can be cancelled too

        auto said = ! d.keepsVersions                     ? juce::String (words::view::startOnceFile)
                    : isReadingVersions (context)         ? juce::String (words::view::readingVersions)
                    : d.lastVersion.isEmpty()             ? juce::String (words::view::noVersionsYet)
                    : count == 0 && compared.isNotEmpty() ? juce::String (words::view::asThatVersion)
                    : count == 0                          ? juce::String (words::view::noChangesSince)
                                                          : juce::String();

        if (d.merging)
        {
            said = juce::String (words::view::merging (merged)) + (said.isNotEmpty() ? " " + said : juce::String());

            for (const auto& note : getMergeNotes (context))
                said << "\n" << note;
        }

        d.emptyText = said;
    }

    // While nothing is typed, the name the version would get, as GitHub Desktop shows it ("Update Bass"), with the key that
    // saves it, as VS Code's field says it; or what to do first where no version can be saved on the branch.
    juce::String describeFieldPrompt (const ProjectContext& context, const Description& d, const juce::String& saveKey)
    {
        if (canResetToReadable (context))
            return words::view::resetToSave;

        if (d.keepsVersions && ! canSaveOnBranch (context))
            return words::view::commandToSave (d.offersTakeNewer ? d.takeNewerName
                                                                 : juce::String (words::commands::version::newBranch::name));

        const auto next = describeNextCommit (context);
        const auto name = next.isNotEmpty() ? next : juce::String (words::view::nameThisVersion);
        return d.branch.has_value() ? words::view::promptOnBranch (name, saveKey, d.branch->name) : words::view::prompt (name, saveKey);
    }
} // namespace

VersionsViewDescription describeVersionsView (const ProjectContext& context, const VersionsViewState& state)
{
    Description d;
    d.hasProject = context.hasProject();
    d.keepsVersions = keepsVersions (context);
    d.changes = getListedChanges (context);
    d.mergeLines = getMergeLines (context);
    d.clashes = getClashes (context);
    d.versions = getVersions (context);
    d.branches = getBranches (context);
    d.snapshots = getSnapshots (context);
    d.heardVersion = getHeardVersion (context);
    d.anyBounce = std::any_of (d.versions.begin(), d.versions.end(), [] (const VersionInfo& version) { return version.hasBounce; });
    d.openBar = describeOpenVersionBar (context, d.versions);

    for (const auto& version : d.versions)
    {
        if (const auto progress = getBounceProgress (context, version.id))
        {
            d.bouncingVersion = version.id;
            d.bouncePercent = juce::roundToInt (*progress * 100.0f);
        }
    }

    const auto savingProject = isSavingProjectFolder (context);
    d.roomText = describeRoom (context, d, savingProject);

    // The branch's versions the song didn't grow from, said under Save Version, with the button that takes them in.
    d.newerText = describeNewerVersions (context);
    d.takeNewerName = describeTakeNewer (context);
    d.offersTakeNewer = d.newerText.isNotEmpty() && canTakeNewerVersions (context);

    // The changes' row follows the version the song grew from.
    d.branch = getCurrentBranch (context);
    const auto base = getBaseVersion (context);
    d.changesFollow = base.has_value() ? base->id : d.branch.has_value() ? d.branch->head : juce::String();

    // The version unfolded, as long as it is there: what it changed under it.
    if (std::any_of (d.versions.begin(), d.versions.end(), [&state] (const VersionInfo& v) { return v.id == state.unfoldedVersion; }))
    {
        d.unfoldedVersion = state.unfoldedVersion;
        d.unfoldedChanges = getVersionChanges (context, d.unfoldedVersion);
    }

    addHistoryRows (d, state);
    addHistoryLines (d);

    // A merge's list while it shows; its conflicts while it waits for its version; otherwise the changes.
    d.lines = ! d.mergeLines.empty() ? Description::Lines::merge
              : ! d.clashes.empty()  ? Description::Lines::clashes
                                     : Description::Lines::changes;

    if (const auto last = getLastVersion (context))
        d.lastVersion = last->id;

    describeChanges (context, d);

    d.draft = getVersionDraft (context);
    d.fieldPrompt = describeFieldPrompt (context, d, state.saveKey);

    d.canSave = canSaveVersion (context);
    d.saveText = savingProject                    ? words::view::savingTheProject
                 : isSavingVersion (context)      ? words::view::savingTheVersion
                 : getBounceWithVersion (context) ? words::view::saveAndBounce
                                                  : words::commands::version::save::name;

    d.selectedVersion = getSelectedVersion (context);
    d.selectedVersionChange = getSelectedVersionChange (context);
    d.selectedSnapshot = getSelectedSnapshot (context);
    d.undoHistory = getUndoHistory (context);
    return d;
}

juce::String getVersionDraft (const ProjectContext& context)
{
    const auto note = getVersionDraftNote (context);
    return getVersionDraftName (context) + (note.isNotEmpty() ? "\n" + note : juce::String());
}

VersionsViewDescription::OpenBar describeOpenVersionBar (const ProjectContext& context, const std::vector<VersionInfo>& versions)
{
    // "Looking at "Verse 2" (3 days ago)", and what of it can't play here (a plug-in not installed), with its bounce where it has
    // one; the Changes under it stay Now's.
    VersionsViewDescription::OpenBar bar;
    bar.version = getOpenVersion (context);
    auto text = describeOpenVersion (context);
    const auto missing = getOpenVersionMissingPlugins (context);
    const auto found = std::find_if (versions.begin(), versions.end(), [&bar] (const VersionInfo& v) { return v.id == bar.version; });
    const auto hasBounce = found != versions.end() && found->hasBounce;

    if (text.isNotEmpty())
    {
        if (! missing.isEmpty())
            text << ". "
                 << juce::String (hasBounce ? words::view::notInstalledWithBounce (missing.size(), missing.joinIntoString (", "))
                                            : words::view::notInstalled (missing.size(), missing.joinIntoString (", ")));

        text << "\n" << juce::String (words::view::changesAreNow);
    }

    bar.text = text;

    // Back to Now greyed while the version can't go yet (a render has it), saying why.
    bar.whyNotBack = bar.version.isNotEmpty() ? whyNotBackToNow (context) : juce::String();
    bar.offersBounce = bar.version.isNotEmpty() && ! missing.isEmpty() && hasBounce;
    return bar;
}

//==============================================================================
const VersionInfo* VersionsViewDescription::getRowVersion (int row) const
{
    if (! juce::isPositiveAndBelow (row, (int) historyRows.size()))
        return nullptr;

    const auto& place = historyRows[(size_t) row];
    return place.change < 0 && juce::isPositiveAndBelow (place.version, (int) versions.size()) ? &versions[(size_t) place.version]
                                                                                               : nullptr;
}

const VersionChange* VersionsViewDescription::getRowChange (int row) const
{
    if (! juce::isPositiveAndBelow (row, (int) historyRows.size()))
        return nullptr;

    const auto& place = historyRows[(size_t) row];
    return juce::isPositiveAndBelow (place.change, (int) unfoldedChanges.size()) ? &unfoldedChanges[(size_t) place.change] : nullptr;
}

const VersionInfo* VersionsViewDescription::getLineVersion (int row) const
{
    if (getRowChange (row) == nullptr)
        return nullptr;

    const auto& place = historyRows[(size_t) row];
    return juce::isPositiveAndBelow (place.version, (int) versions.size()) ? &versions[(size_t) place.version] : nullptr;
}

const SnapshotInfo* VersionsViewDescription::getRowSnapshot (int row) const
{
    if (! juce::isPositiveAndBelow (row, (int) historyRows.size()))
        return nullptr;

    const auto index = historyRows[(size_t) row].snapshot;
    return juce::isPositiveAndBelow (index, (int) snapshots.size()) ? &snapshots[(size_t) index] : nullptr;
}

const VersionsViewDescription::SnapshotGroup* VersionsViewDescription::getRowGroup (int row) const
{
    if (! juce::isPositiveAndBelow (row, (int) historyRows.size()))
        return nullptr;

    const auto& place = historyRows[(size_t) row];
    return place.snapshot < 0 && juce::isPositiveAndBelow (place.group, (int) snapshotGroups.size()) ? &snapshotGroups[(size_t) place.group]
                                                                                                     : nullptr;
}

int VersionsViewDescription::getHistoryRow (const juce::String& versionID) const
{
    if (versionID.isEmpty())
        return 0;

    for (int row = 0; row < (int) historyRows.size(); ++row)
        if (const auto* version = getRowVersion (row); version != nullptr && version->id == versionID)
            return row;

    return -1;
}

int VersionsViewDescription::getSnapshotRow (int snapshot) const
{
    for (int row = 0; row < (int) historyRows.size(); ++row)
        if (snapshot >= 0 && historyRows[(size_t) row].snapshot == snapshot)
            return row;

    return -1;
}

int VersionsViewDescription::getSnapshotGroupRow (int snapshot) const
{
    for (int row = 0; row < (int) historyRows.size(); ++row)
        if (const auto* group = getRowGroup (row); group != nullptr && snapshot >= group->first && snapshot < group->first + group->count)
            return row;

    return -1;
}

int VersionsViewDescription::getLane (const juce::String& branchID) const
{
    for (size_t i = 0; i < branches.size(); ++i)
        if (branches[i].id == branchID)
            return (int) i;

    return 0;
}

juce::String VersionsViewDescription::getBranchName (const juce::String& branchID) const
{
    for (const auto& each : branches)
        if (each.id == branchID)
            return each.name;

    return {};
}

int VersionsViewDescription::getNumChanges() const noexcept
{
    return lines == Lines::merge ? (int) mergeLines.size() : lines == Lines::clashes ? (int) clashes.size() : (int) changes.size();
}
} // namespace phazite
