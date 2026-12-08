// SPDX-License-Identifier: AGPL-3.0-or-later
// Every merge of three songs' states compared with the merge of their trees (MergeAlike.h).
#include "MergeAlike.h"
#include "ChangesAlike.h"
#include "ReferenceDiff.h"
#include "ReferenceMerge.h"
#include "SongCheck.h"
#include "TestHelpers.h"
#include "TreeForm.h"
#include "UndoCheck.h"
#include "model/base/internal/ElementTree.h"
#include "model/base/internal/Schema.h"
#include "model/base/internal/SongText.h"
#include "model/versions/internal/SongPieces.h"

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <functional>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace phazite::test
{
namespace
{
    std::atomic<std::uint64_t> mergesCompared { 0 }, mergesDiffering { 0 }, mergesGivenTrees { 0 }, mergesWithTreesMade { 0 };

    juce::String writeText (const SongState& state)
    {
        juce::MemoryOutputStream out;
        writeProjectText (out, state);
        return out.toString();
    }

    // What differs between two states: each area, and where any does, the lines of their text; and their counts of IDs.
    juce::StringArray describeStates (const SongState& expected, const SongState& actual)
    {
        juce::StringArray found;
        const auto areas = findStateDifferences (expected, actual);

        if (! areas.empty())
        {
            found = describeSongDifferences (writeText (expected), writeText (actual));

            for (const auto& area : areas)
                found.add ("area: " + juce::String (area));
        }

        if (expected.nextID != actual.nextID)
            found.add ("count of IDs " + juce::String ((juce::uint64) actual.nextID) + " (the tree form's "
                       + juce::String ((juce::uint64) expected.nextID) + ")");

        return found;
    }

    juce::String describeValue (const juce::var& value)
    {
        return value.isVoid() ? juce::String ("none") : "\"" + value.toString() + "\"";
    }

    juce::String describeElement (const ElementTree& element)
    {
        return element.isValid() ? toValueTree (element).toXmlString().replace ("\n", " ").trim() : juce::String ("none");
    }

    // What differs between two clashes, each field.
    juce::StringArray describeClash (const MergeClash& expected, const MergeClash& actual)
    {
        juce::StringArray found;
        const auto field = [&found] (bool alike, const juce::String& name, const juce::String& theirs, const juce::String& ours)
        {
            if (! alike)
                found.add (name + ": " + ours + " (the tree form's " + theirs + ")");
        };

        field (expected.line == actual.line, "line", expected.line, actual.line);
        field (expected.trackID == actual.trackID, "track", juce::String ((juce::uint64) expected.trackID),
               juce::String ((juce::uint64) actual.trackID));
        field (expected.path == actual.path, "path", expected.path.joinIntoString (" "), actual.path.joinIntoString (" "));
        field (expected.property == actual.property, "property", expected.property.toString(), actual.property.toString());
        field (areValuesAlike (expected.base, actual.base), "base", describeValue (expected.base), describeValue (actual.base));
        field (areValuesAlike (expected.ours, actual.ours), "ours", describeValue (expected.ours), describeValue (actual.ours));
        field (areValuesAlike (expected.theirs, actual.theirs), "theirs", describeValue (expected.theirs), describeValue (actual.theirs));
        field (areElementsAlike (expected.baseElement, actual.baseElement), "base's element", describeElement (expected.baseElement),
               describeElement (actual.baseElement));
        field (areElementsAlike (expected.oursElement, actual.oursElement), "our element", describeElement (expected.oursElement),
               describeElement (actual.oursElement));
        field (areElementsAlike (expected.theirsElement, actual.theirsElement), "their element", describeElement (expected.theirsElement),
               describeElement (actual.theirsElement));
        field (expected.what == actual.what, "what", expected.what, actual.what);
        return found;
    }

    juce::String describeRenumbered (const std::vector<RenumberedID>& all)
    {
        juce::StringArray each;

        for (const auto& id : all)
            each.add (id.clip + " " + juce::String ((juce::uint64) id.from) + ">" + juce::String ((juce::uint64) id.to));

        return "[" + each.joinIntoString (", ") + "]";
    }

    // A difference reported where the test case can fail by it (MergeAlike.h).
    void report (const juce::StringArray& found)
    {
        ++mergesDiffering;
        const auto text = "A merge differs from its tree form:\n" + found.joinIntoString ("\n");

        if (juce::MessageManager::existsAndIsCurrentThread())
        {
            FAIL_CHECK (text);
            return;
        }

        juce::Logger::writeToLog (text);
        jassertfalse;
    }
} // namespace

juce::ValueTree writeAsReference (const SongState& state)
{
    return writeSongTree (state);
}

std::vector<std::string> findMergedTreeProblems (const ElementTree& merged, const ElementTree& ours, const ElementTree& theirs,
                                                 const std::vector<std::uint64_t>& idsMade)
{
    std::vector<std::string> problems;

    // Each ID once and each element in its place, by the consistency check's own rules (SongCheck.h), of the tree as it is.
    // Not its line that the song's count of IDs is behind what it holds: the merged song's count is this side's (above), and
    // the rule "counted" below says what the merge may hold instead.
    for (auto& problem : findFileProblems (toValueTree (merged)))
        if ((problem.rfind ("place", 0) == 0 || problem.rfind ("id", 0) == 0)
            && problem != "id: the song's next ID is one it holds already")
            problems.push_back (std::move (problem));

    // No element of a type Phazite doesn't know, anywhere: none of the songs a merge is given holds one (each written of a state).
    const std::function<void (const ElementTree&)> visit = [&problems, &visit] (const ElementTree& element)
    {
        for (const auto child : element)
        {
            if (! child.isKnown())
                problems.push_back ("unknown: an element " + child.getType().toString().toStdString() + " in "
                                    + element.getType().toString().toStdString());

            visit (child);
        }
    };

    visit (merged);

    // No ID past those either side held and those makeID gave the merge: an ID a merge holds comes from one of them.
    auto counted = std::max (findNextID (ours), findNextID (theirs));

    for (const auto id : idsMade)
        counted = std::max (counted, id + 1);

    if (const auto next = findNextID (merged); next > counted)
        problems.push_back ("counted: the merged song holds ID " + std::to_string (next - 1)
                            + ", past those either side held and the merge drew (" + std::to_string (counted) + " on)");

    return problems;
}

juce::ValueTree readAsVersion (const SongState& state)
{
    const auto pieces = splitSong (state);
    return phazite::test::toTree (joinSong (
        pieces.song,
        [&pieces] (const juce::String& name)
        {
            const auto found = pieces.pieces.find (name);
            return found != pieces.pieces.end() ? std::optional<juce::MemoryBlock> (found->second) : std::nullopt;
        },
        nullptr, nullptr, {}, nullptr, JoinedAs::commit));
}

bool areValuesAlike (const juce::var& a, const juce::var& b)
{
    return a.isVoid() == b.isVoid() && a.toString() == b.toString();
}

bool areElementsAlike (const juce::ValueTree& a, const juce::ValueTree& b)
{
    if (a.isValid() != b.isValid())
        return false;

    if (! a.isValid())
        return true;

    if (a.getType() != b.getType() || a.getNumProperties() != b.getNumProperties() || a.getNumChildren() != b.getNumChildren())
        return false;

    for (int i = 0; i < a.getNumProperties(); ++i)
    {
        const auto name = a.getPropertyName (i);

        if (! b.hasProperty (name) || ! areValuesAlike (a[name], b[name]))
            return false;
    }

    for (int i = 0; i < a.getNumChildren(); ++i)
        if (! areElementsAlike (a.getChild (i), b.getChild (i)))
            return false;

    return true;
}

bool areElementsAlike (const ElementTree& a, const ElementTree& b)
{
    return areElementsAlike (toValueTree (a), toValueTree (b));
}

namespace
{
    // The merge's own tree as the merge made it, before any reader reads it; and the trees a caller wrote for the merge, those
    // of its states.
    void checkMergedTree (const MergeCall& call)
    {
        juce::StringArray found;

        for (const auto& problem : findMergedTreeProblems (*call.merged, call.written->ours, call.written->theirs, *call.idsMade))
            found.add ("the merged song's own tree: " + juce::String (problem));

        if (call.writtenGiven)
        {
            const auto add = [&found] (const juce::String& which, const SongState& state, const ElementTree& written)
            {
                for (const auto& difference : describeStates (state, readElementTree (written)))
                    found.add ("the trees written for it, " + which + "'s: " + difference);
            };

            add ("this side", *call.ours, call.written->ours);
            add ("the other side", *call.theirs, call.written->theirs);

            if (call.base != nullptr)
                add ("the parting", *call.base, call.written->base);
            else if (call.written->base.getNumProperties() > 0 || call.written->base.getNumChildren() > 0)
                found.add ("the trees written for it, the parting's: a song where there is none");

            // And each as the tree form's own writer writes its state (writeAsReference()), the empty song for no parting: a
            // second writer, as a tree that reads back alike can still differ in its form or its order from what the tree
            // form merged before (the model's writer, its translation of IDs, a side written anew from a state read back).
            const auto written = [&found] (const juce::String& which, const juce::ValueTree& expected, const ElementTree& actual)
            {
                if (! areElementsAlike (expected, toValueTree (actual)))
                    found.add ("the trees written for it, " + which
                               + "'s: not as the tree form writes its state: " + describeElement (actual).substring (0, 400)
                               + " (the tree form's " + expected.toXmlString().replace ("\n", " ").substring (0, 400) + ")");
            };

            written ("this side", writeAsReference (*call.ours), call.written->ours);
            written ("the other side", writeAsReference (*call.theirs), call.written->theirs);
            written ("the parting", call.base != nullptr ? writeAsReference (*call.base) : juce::ValueTree (schema::PHAZITE),
                     call.written->base);
        }

        if (! found.isEmpty())
            report (found);
    }
} // namespace

void compareMergeWithReference (const MergeCall& call)
{
    if (call.ours == nullptr || call.theirs == nullptr || call.idsMade == nullptr || call.merged == nullptr || call.written == nullptr)
        return;

    if (call.result == nullptr)
    {
        checkMergedTree (call);
        return;
    }

    juce::StringArray found;

    // The trees the tree form merges: those the caller wrote for the merge (checked above as those of its states), else
    // written of the states here.
    struct
    {
        juce::ValueTree base, ours, theirs;
    } trees;

    if (call.writtenGiven)
    {
        ++mergesGivenTrees;
        trees = { toValueTree (call.written->base), toValueTree (call.written->ours), toValueTree (call.written->theirs) };
    }
    else
    {
        ++mergesWithTreesMade;
        trees.base = call.base != nullptr ? writeAsReference (*call.base) : juce::ValueTree (schema::PHAZITE);
        trees.ours = writeAsReference (*call.ours);
        trees.theirs = writeAsReference (*call.theirs);
    }

    // The lines it was given, where given: the other side's changes from the parting, as the tree form lists them of the trees
    // it merges (ReferenceDiff.h); for no parting, from the empty song, which the model's no song (SongDiff.h: getNoSong())
    // must list alike.
    if (call.lines != nullptr)
        if (const auto expectedLines = findChanges (trees.base, trees.theirs); expectedLines != *call.lines)
            found.add ("the lines it was given: [" + describeChanges (*call.lines).joinIntoString ("; ") + "] (the tree form's ["
                       + describeChanges (expectedLines).joinIntoString ("; ") + "])");

    // The tree form, given the IDs the values form was given, in their order (more than those, each one past the last).
    const auto& made = *call.idsMade;
    std::size_t asked = 0;
    const auto makeID = [&made, &asked]() -> std::uint64_t
    {
        const std::uint64_t last = made.empty() ? 1 : made.back();
        const std::uint64_t id = asked < made.size() ? made[asked] : last + 1 + static_cast<std::uint64_t> (asked - made.size());
        ++asked;
        return id;
    };

    const auto expected = call.lines != nullptr ? reference::mergeSongs (trees.base, trees.ours, trees.theirs, *call.lines, makeID)
                                                : reference::mergeSongs (trees.base, trees.ours, trees.theirs, makeID);
    const auto& actual = *call.result;
    ++mergesCompared;

    // The merged song: the merge's, or, for a merge of its clashes alone, its tree read here.
    const auto actualSong = call.wants == MergeWants::wholeSong ? actual.song : readElementTree (*call.merged);

    if (call.wants == MergeWants::clashesAlone && ! findStateDifferences (actual.song, SongState()).empty())
        found.add ("a merge of its clashes alone read its song");

    for (const auto& difference : describeStates (readSongTreeInPart (expected.song).state, actualSong))
        found.add ("the merged song: " + difference);

    if (expected.clashes.size() != actual.clashes.size())
        found.add (juce::String (actual.clashes.size()) + " clashes (the tree form's " + juce::String (expected.clashes.size()) + ")");

    for (size_t i = 0; i < std::min (expected.clashes.size(), actual.clashes.size()); ++i)
        for (const auto& difference : describeClash (expected.clashes[i], actual.clashes[i]))
            found.add ("clash " + juce::String (i) + ": " + difference);

    if (expected.notes != actual.notes)
        found.add ("notes: [" + actual.notes.joinIntoString ("; ") + "] (the tree form's [" + expected.notes.joinIntoString ("; ") + "])");

    if (expected.renumbered != actual.renumbered)
        found.add ("IDs given anew: " + describeRenumbered (actual.renumbered) + " (the tree form's "
                   + describeRenumbered (expected.renumbered) + ")");

    if (asked != made.size())
        found.add ("IDs asked for: " + juce::String (made.size()) + " (the tree form's " + juce::String (asked) + ")");

    if (! found.isEmpty())
        report (found);
}

std::uint64_t countMergesCompared() noexcept
{
    return mergesCompared.load();
}

std::uint64_t countMergesDiffering() noexcept
{
    return mergesDiffering.load();
}

std::uint64_t countMergesGivenTrees() noexcept
{
    return mergesGivenTrees.load();
}

std::uint64_t countMergesWithTreesMade() noexcept
{
    return mergesWithTreesMade.load();
}
} // namespace phazite::test
