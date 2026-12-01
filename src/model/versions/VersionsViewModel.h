// SPDX-License-Identifier: AGPL-3.0-or-later
// What the Versions view shows (ui/versions/VersionsView.h; docs/design/versions.md: The Versions view), without its window:
// its lists and their rows, the history's branch lines, and every word it decides, from the versions' functions
// (VersionsModel.h) and what the view keeps of its own (the version and the automatic saves it unfolded). The view asks for it
// as the versions change and lays out and paints from it alone, doing nothing while it is the one it shows.
#pragma once

#include "model/commands/UndoHistory.h"
#include "model/versions/VersionsModel.h"

#include <optional>
#include <set>
#include <vector>

namespace phazite
{
// What the view keeps of its own, which what it shows follows.
struct VersionsViewState
{
    juce::String unfoldedVersion {};          // the version whose changes show under it in the history; none for none
    std::set<juce::String> unfoldedGroups {}; // the groups of automatic saves unfolded, each by the version they were taken since
    bool showsAutomaticSaves = true;          // Show Automatic Saves (version.showAutomatic), as the settings keep it
    juce::String saveKey {};                  // the key that saves the version typed, as the name field says it ("Ctrl+Enter")
};

struct VersionsViewDescription
{
    // What the list of changes shows: the changes (or what differs from a version compared with), a merge's lines, or a
    // merge's conflicts.
    enum class Lines
    {
        changes,
        merge,
        clashes
    };

    // A row of the history: the changes' row (the first), a version, a line a version changed under it while it is unfolded,
    // an automatic save, or a group's row of the automatic saves between two versions.
    struct HistoryRow
    {
        int version = -1;  // its version's place in versions; none for the changes' row and the automatic saves'
        int change = -1;   // its line's place in unfoldedChanges; none for the version itself
        int snapshot = -1; // an automatic save's place in snapshots
        int group = -1;    // a group's place in snapshotGroups: its own row (no snapshot), or the row of one in it

        bool operator== (const HistoryRow&) const = default;
    };

    // The automatic saves between two versions, folded into one row: its first, how many, and the version they were taken
    // since (none for those older than every version), which names the group.
    struct SnapshotGroup
    {
        int first = 0, count = 0;
        juce::String since;

        bool operator== (const SnapshotGroup&) const = default;
    };

    // The history's lines, from a row to the row of a version it follows: down the column of the newer row's branch, turning
    // into the older's at its end (a version's first parent: its own branch's line, or where its branch started), or turning
    // at the newer end and down the older's column (a merge's other parent); in the colour of the branch named.
    struct HistoryLine
    {
        int top = 0, bottom = 0;         // the rows, the newer first
        int topLane = 0, bottomLane = 0; // their branches' columns
        bool turnsAtBottom = true;
        juce::String branch; // whose colour it has

        bool operator== (const HistoryLine&) const = default;
    };

    // The heading of the list of changes, and the count on its badge.
    struct Heading
    {
        juce::String title, detail;
        int count = 0;

        bool operator== (const Heading&) const = default;
    };

    // The bar across the view's top while a version is open in the song's place: what it says ("Looking at "Verse 2" (3
    // days ago)"...; none while none is open), whether it offers its bounce (Hear Its Bounce: the version's plug-ins aren't
    // installed here, and it has one), and why Back to Now can't go yet (none while it can).
    struct OpenBar
    {
        juce::String version, text;
        bool offersBounce = false;
        juce::String whyNotBack;

        bool operator== (const OpenBar&) const = default;
    };

    bool hasProject = false;
    bool keepsVersions = false;        // the project has a file: the name field and Save Version's menu are enabled
    std::optional<BranchInfo> branch;  // the branch the song is on, which the branch button names; none before the first version
    std::vector<VersionInfo> versions; // every branch's, newest first
    std::vector<BranchInfo> branches;
    std::vector<SnapshotInfo> snapshots; // the automatic saves, newest first

    Lines lines = Lines::changes;
    std::vector<VersionChange> changes; // the changes, or what differs from a version compared with
    std::vector<MergeLine> mergeLines;
    std::vector<ClashInfo> clashes;
    Heading changesHeading;
    bool changesActions = false; // Discard All Changes on the heading: the changes listed, no version compared
    bool showsDone = false;      // from a version's differences back to the changes
    bool showsMerge = false, showsCancel = false;
    bool merging = false;   // a merge waits for its version: its words take two lines
    juce::String emptyText; // what the list says while it lists nothing, and while a merge waits for its version

    juce::String heardVersion;    // none while the song itself is heard
    bool anyBounce = false;       // the history shows play marks
    juce::String bouncingVersion; // an old version's, rendering in the background, and how far it has come
    int bouncePercent = 0;

    juce::String roomText;                 // at the view's foot: what needs saying first, else the room the history takes; none for none
    juce::String newerText, takeNewerName; // the branch's versions the song didn't grow from, and the button's name
    bool offersTakeNewer = false;

    juce::String draft;       // the next version's name and note as the model holds them, as one text
    juce::String fieldPrompt; // what the name field shows while nothing is typed
    bool canSave = false;
    juce::String saveText; // Save Version's

    juce::String lastVersion; // the current branch's last, whose menu offers Undo Last Version; none before the first

    // The history: its rows, the version unfolded with the lines it changed (none while none is), the groups of automatic
    // saves, the version the changes' row's line goes to, and the lines.
    std::vector<HistoryRow> historyRows;
    juce::String unfoldedVersion;
    std::vector<VersionChange> unfoldedChanges;
    std::vector<SnapshotGroup> snapshotGroups;
    juce::String changesFollow;
    std::vector<HistoryLine> historyLines;

    // What the model selects in the history: a version (none for Now), a line under it, or an automatic save (0 for none).
    juce::String selectedVersion;
    std::optional<VersionChange> selectedVersionChange;
    juce::int64 selectedSnapshot = 0;

    OpenBar openBar;
    UndoHistoryInfo undoHistory;

    bool operator== (const VersionsViewDescription&) const = default;

    // By a row of the history: a version's own row's version (not a line's under it), a line's under its version, the
    // version a line is of, an automatic save's own row's, and a group's own row's; null for none.
    const VersionInfo* getRowVersion (int row) const;
    const VersionChange* getRowChange (int row) const;
    const VersionInfo* getLineVersion (int row) const;
    const SnapshotInfo* getRowSnapshot (int row) const;
    const SnapshotGroup* getRowGroup (int row) const;

    // The row of a version (the changes' row for none; -1 for one not listed), and of an automatic save, by its place in
    // snapshots (-1 while it has no row of its own), and of the group it is folded into (-1 for none).
    int getHistoryRow (const juce::String& versionID) const;
    int getSnapshotRow (int snapshot) const;
    int getSnapshotGroupRow (int snapshot) const;

    // A branch's column in the history (the first for one not listed), its name (none for one not listed), and the id of the
    // branch the song is on (none before the first version).
    int getLane (const juce::String& branchID) const;
    juce::String getBranchName (const juce::String& branchID) const;
    juce::String getBranchID() const { return branch.has_value() ? branch->id : juce::String(); }
    int getNumChanges() const noexcept; // the rows of the list of changes, whichever it shows
};

// What the view shows now. Message thread.
VersionsViewDescription describeVersionsView (const ProjectContext&, const VersionsViewState&);

// The next version's name and note as the model holds them while they are typed (setVersionDraft()), as the name field shows
// them: the name, and the note on the lines after it.
juce::String getVersionDraft (const ProjectContext&);

// The bar of the version open in the song's place alone, as the view asks for it again while a plug-in the version has is
// found missing as it joins; with the versions as the view shows them, which say whether the version has a bounce.
VersionsViewDescription::OpenBar describeOpenVersionBar (const ProjectContext&, const std::vector<VersionInfo>& versions);
} // namespace phazite
