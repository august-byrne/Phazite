// SPDX-License-Identifier: AGPL-3.0-or-later
// The tests' trees given to the model's functions that take its own (TreeForm.h).
#include "TreeForm.h"

#include "model/base/internal/ElementSink.h"
#include "model/base/internal/ElementTree.h"
#include "model/base/internal/Schema.h"
#include "model/base/internal/SongOwnValue.h"
#include "model/base/internal/SongText.h"
#include "model/base/internal/WholeState.h"
#include "model/base/internal/XmlReader.h"
#include "model/versions/internal/SongPieces.h"
#include "model/versions/internal/StandIns.h"
#include "model/versions/internal/VersionHistory.h"
#include "model/versions/internal/VersionStore.h"

#include <memory>
#include <optional>
#include <vector>

namespace phazite::test
{
ElementTree toElementTree (const juce::ValueTree& tree)
{
    if (! tree.isValid())
        return {};

    ElementTree element (tree.getType());

    for (int i = 0; i < tree.getNumProperties(); ++i)
        element.setProperty (tree.getPropertyName (i), tree.getProperty (tree.getPropertyName (i)));

    for (const auto& child : tree)
        element.appendChild (toElementTree (child));

    return element;
}

juce::ValueTree toValueTree (const ElementTree& element)
{
    if (! element.isValid())
        return {};

    juce::ValueTree tree (element.getType());

    for (int i = 0; i < element.getNumProperties(); ++i)
        tree.setProperty (element.getPropertyName (i), element.getValue (element.getPropertyName (i)), nullptr);

    for (const auto child : element)
        tree.appendChild (toValueTree (child), nullptr);

    return tree;
}

MergeSides sidesOf (const juce::ValueTree& base, const juce::ValueTree& before, const juce::ValueTree& theirs)
{
    return { toElementTree (base), toElementTree (before), toElementTree (theirs) };
}
} // namespace phazite::test

namespace phazite
{
void setWaitingMerge (Song& song, const juce::ValueTree& merging)
{
    setWaitingMerge (song, merging.isValid() ? std::optional (readMergingRecord (merging)) : std::nullopt);
}

void translateIDs (const juce::ValueTree& song, const std::vector<RenumberedID>& renumbered)
{
    const auto element = test::toElementTree (song);
    translateIDs (element, renumbered);
    juce::ValueTree (song).copyPropertiesAndChildrenFrom (test::toValueTree (element), nullptr);
}

Translation findTranslation (const juce::ValueTree& base, const juce::ValueTree& theirs, const std::vector<RenumberedID>& recorded,
                             const std::function<std::uint64_t()>& makeID, const std::vector<RenumberedID>& crossed)
{
    return findTranslation (test::toElementTree (base), test::toElementTree (theirs), recorded, makeID, crossed);
}

juce::ValueTree findByPath (const juce::ValueTree& song, const juce::StringArray& path)
{
    // Found in the model's copy, then the same element of the tree given, by its indices from the song down.
    const auto element = test::toElementTree (song);
    auto found = findByPath (element, path);

    if (! found.isValid())
        return {};

    juce::Array<int> indices;

    for (auto at = found; at != element; at = at.getParent())
        indices.insert (0, at.getParent().indexOf (at));

    auto tree = song;

    for (const auto index : indices)
        tree = tree.getChild (index);

    return tree;
}

bool holdsEachIDOnce (const juce::ValueTree& song)
{
    return holdsEachIDOnce (test::toElementTree (song));
}

std::vector<RenumberedID> crossRenumbering (const std::vector<RenumberedID>& theirMerges, const std::vector<RenumberedID>& ourMerges,
                                            const std::vector<RenumberedID>& theirMergesAtParting,
                                            const std::vector<RenumberedID>& ourMergesAtParting, const juce::ValueTree& base,
                                            const juce::ValueTree& theirSong, const std::function<std::uint64_t()>& makeID)
{
    return crossRenumbering (theirMerges, ourMerges, theirMergesAtParting, ourMergesAtParting, test::toElementTree (base),
                             test::toElementTree (theirSong), makeID);
}

bool holdsStandIn (const juce::ValueTree& element)
{
    return holdsStandIn (test::toElementTree (element));
}
} // namespace phazite

namespace phazite::test
{
juce::ValueTree toTree (const JoinedSong& joined)
{
    if (joined.whole.has_value())
        return writeSongTree (*joined.whole);

    if (! joined.joined.has_value())
        return {};

    TreeSink sink;
    copyElement (NodeView::root (*joined.joined), sink);
    return sink.take();
}
} // namespace phazite::test

namespace phazite
{
SongPieces splitSong (const juce::ValueTree& song, const PluginParameterValues& parameters)
{
    return splitSong (test::toElementTree (song), parameters);
}

SongInPart readSongTreeInPart (const juce::ValueTree& consistent)
{
    if (! consistent.hasType (schema::PHAZITE))
        return {};

    if (! holdsStandIn (consistent))
        return SongInPart { readSongTree (consistent), {} };

    // The model's copy, the stand-ins taken out of it once they are kept, each from its own parent.
    auto copy = test::toElementTree (consistent);
    std::vector<ElementTree> standIns;
    SongInPart song;
    song.standIns = findStandIns (copy, &standIns);

    for (const auto& standIn : standIns)
        standIn.getParent().removeChild (standIn);

    song.state = readElementTree (copy);
    return song;
}

namespace
{
    void writePlainElement (juce::OutputStream& out, const juce::ValueTree& element)
    {
        auto properties = getPropertyTexts (element);
        sortByName (properties);
        writeStartTag (out, element.getType().toString(), properties);

        if (element.getNumChildren() == 0)
        {
            out << "/>";
            return;
        }

        out << '>';

        for (const auto& child : element)
            writePlainElement (out, child);

        out << "</" << element.getType().toString() << '>';
    }
} // namespace

juce::MemoryBlock writeElement (const juce::ValueTree& element)
{
    juce::MemoryOutputStream out;
    writePlainElement (out, element);
    return { out.getData(), out.getDataSize() };
}

juce::ValueTree readElement (const juce::MemoryBlock& block)
{
    if (! juce::CharPointer_UTF8::isValidString (static_cast<const char*> (block.getData()), (int) block.getSize()))
        return {};

    const auto read = xml::read (std::make_shared<const juce::MemoryBlock> (block), schema::getNameTable());

    if (read.problem != xml::Problem::none)
        return {};

    TreeSink sink;
    copyElement (NodeView::root (read.document), sink);
    return sink.take();
}

juce::StringArray findAudioFilePaths (const juce::ValueTree& song)
{
    return findAudioFilePaths (test::toElementTree (song));
}
} // namespace phazite
