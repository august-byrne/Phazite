// SPDX-License-Identifier: AGPL-3.0-or-later
#include "TestSongTrees.h"
#include "TreeForm.h"
#include "model/base/internal/DeviceStoreValue.h"
#include "model/base/internal/DevicesValue.h"
#include "model/base/internal/ElementSink.h"
#include "model/base/internal/ElementView.h"
#include "model/base/internal/ModulationValue.h"
#include "model/base/internal/SendsValue.h"
#include "model/base/internal/SongOwnValue.h"
#include "model/base/internal/TrackSwitchesValue.h"
#include "model/base/internal/TracksOutside.h"
#include "model/base/internal/TracksValue.h"
#include "model/base/internal/XmlReader.h"
#include "model/project/internal/Project.h"

namespace phazite
{
std::optional<SongState> loadSongTree (const juce::ValueTree& song, const juce::File& projectFolder, ReadAs read)
{
    DocumentSink sink;
    copyElement (test::toElementTree (song), sink);
    auto document = sink.take();
    return loadSong (document, projectFolder, read);
}

Song::Ptr makeSong (const juce::ValueTree& state, const juce::File& file, const juce::File& cacheFolder)
{
    JUCE_ASSERT_MESSAGE_THREAD

    if (! state.hasType (schema::PHAZITE))
        return {};

    auto loaded = loadSongTree (state, file != juce::File() ? file.getParentDirectory() : juce::File());

    if (! loaded.has_value())
        return {};

    return makeSong (std::move (*loaded), file, cacheFolder);
}

namespace
{
    // What the passes made of a Document copied from a tree (DocumentSink, an element for each of the tree's, in its order)
    // written back into the tree, in place: an element taken out taken out of it, each other's properties those the Document's
    // element holds (one kept in its place, one added after the others), so that what holds an element of the tree still does.
    void writeBack (const xml::Document& document, std::uint32_t index, juce::ValueTree tree)
    {
        const NodeView node (document, index);

        for (auto i = tree.getNumProperties(); --i >= 0;)
            if (const auto name = tree.getPropertyName (i); ! node.hasProperty (name))
                tree.removeProperty (name, nullptr);

        for (int i = 0; i < node.getNumProperties(); ++i)
        {
            const auto name = node.getPropertyName (i);
            const auto value = node.getProperty (i).toVar();

            if (const auto* held = tree.getPropertyPointer (name); held == nullptr || ! (held->hasSameTypeAs (value) && *held == value))
                tree.setProperty (name, value, nullptr);
        }

        auto place = 0;

        for (auto child = document.node (index).firstChild; child != xml::Node::none; child = document.node (child).nextSibling)
        {
            if (document.node (child).isTakenOut())
            {
                tree.removeChild (place, nullptr);
                continue;
            }

            writeBack (document, child, tree.getChild (place++));
        }
    }

    // Each element of a tree that the loader made consistent as the song holds it, read and written back by its area's one rule
    // (the song's own, modulators and macros, sends, devices with their store, tracks with their switches and view), only through
    // what can hold it (never a clip's notes). On the model's copy of the whole tree, made once: a copy for each element made
    // the tests that make big songs consistent grow as the square of the song.
    void keepAsHeld (ElementTree tree)
    {
        for (auto child : tree)
        {
            if (child.hasType (schema::MODULATOR) || child.hasType (schema::MACRO))
            {
                keepModulatorAsHeld (child);
                continue;
            }

            if (child.hasType (schema::SEND))
            {
                keepSendAsHeld (child);
                continue;
            }

            if (child.hasType (schema::DEVICE) || child.hasType (schema::CONTAINER) || child.hasType (schema::CHAIN))
                keepDeviceAsHeld (child);

            if (child.hasType (schema::DEVICE) || child.hasType (schema::CHAIN))
                keepStoreAsHeld (child);

            if (child.hasType (schema::TRACK) || child.hasType (schema::MASTER))
            {
                keepTrackAsHeld (child);
                keepSwitchesAsHeld (child);
                keepViewAsHeld (child);
            }

            if (child.hasType (schema::TRACKS) || child.hasType (schema::TRACK) || child.hasType (schema::MASTER)
                || child.hasType (schema::CONTAINER) || child.hasType (schema::CHAIN))
                keepAsHeld (child);
        }
    }
} // namespace

void makeConsistent (juce::ValueTree& song, const juce::File& projectFolder, ReadAs read)
{
    makeConsistent (song, projectFolder, read, schema::getTables());
}

void makeConsistent (juce::ValueTree& song, const juce::File& projectFolder, ReadAs read, const schema::Tables& tables)
{
    DocumentSink sink;
    copyElement (test::toElementTree (song), sink);
    auto document = sink.take();
    makeDocumentConsistent (document, projectFolder, read, tables);
    writeBack (document, document.getRoot(), song);

    const auto copy = test::toElementTree (song);
    keepSongOwnAsHeld (copy);
    keepAsHeld (copy);
    test::syncInto (song, copy);
}
} // namespace phazite
