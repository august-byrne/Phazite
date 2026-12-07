// SPDX-License-Identifier: AGPL-3.0-or-later
#include "ChangesAlike.h"
#include "TestHelpers.h"
#include "model/base/internal/Schema.h"

#include <atomic>
#include <iostream>

namespace phazite::test
{
namespace
{
    std::atomic<int> pairsCompared { 0 };

    // The count printed as the program ends, where asked.
    struct CountPrinter
    {
        ~CountPrinter()
        {
            if (juce::SystemStats::getEnvironmentVariable ("PHAZITE_CHANGES_ALIKE_COUNT", {}).isNotEmpty())
                std::cout << "Pairs of songs whose changes were compared as values and as trees: " << pairsCompared.load() << std::endl;
        }
    };

    const CountPrinter countPrinter;

    // A state written as the tree its file would hold, without the master's element where it has no master (SongState's own,
    // which no song has, as an empty song's tree has none).
    juce::ValueTree writeAsTree (const SongState& state)
    {
        auto tree = writeSongTree (state);

        if (! state.tracks.master.id.isValid())
            if (const auto master = tree.getChildWithName (schema::MASTER); master.isValid())
                tree.removeChild (master, nullptr);

        return tree;
    }

    void compare (const std::vector<SongChange>& asValues, const std::vector<SongChange>& asTrees)
    {
        ++pairsCompared;
        const auto values = describeChanges (asValues), trees = describeChanges (asTrees);
        CHECK_MESSAGE (values == trees, "the changes of the states:\n  " << values.joinIntoString ("\n  ") << "\nof the trees:\n  "
                                                                         << trees.joinIntoString ("\n  "));
    }
} // namespace

void checkChangesAlike (const SongState& before, const SongState& after, const PluginValues& values)
{
    compare (findChanges (before, after, values), findChanges (writeAsTree (before), writeAsTree (after), values));
}

void checkChangesAlike (const juce::ValueTree& before, const juce::ValueTree& after, const PluginValues& values)
{
    compare (findChanges (readSongTree (before), readSongTree (after), values), findChanges (before, after, values));
}

juce::StringArray describeChanges (const std::vector<SongChange>& changes)
{
    juce::StringArray lines;

    for (const auto& change : changes)
    {
        const auto kind = change.kind == SongChange::Kind::added     ? "added"
                          : change.kind == SongChange::Kind::removed ? "removed"
                                                                     : "changed";
        const auto where = change.where == SongChange::Where::track    ? "track"
                           : change.where == SongChange::Where::master ? "master"
                                                                       : "song";
        lines.add (juce::String (kind) + " " + where + " " + juce::String (change.trackID) + " \"" + change.name
                   + "\": " + change.what.joinIntoString (", "));
    }

    return lines;
}

int countPairsCompared()
{
    return pairsCompared.load();
}
} // namespace phazite::test
