// SPDX-License-Identifier: AGPL-3.0-or-later
#include "PiecesAlike.h"
#include "ReferenceSplitter.h"
#include "TestHelpers.h"
#include "TreeForm.h"
#include "model/base/internal/ElementSink.h"
#include "model/base/internal/ElementView.h"
#include "model/base/internal/Schema.h"
#include "model/base/internal/WholeState.h"

#include <cstdint>
#include <optional>

namespace phazite::test
{
namespace
{
    juce::String textOf (const juce::MemoryBlock& block)
    {
        return juce::String::fromUTF8 (static_cast<const char*> (block.getData()), (int) block.getSize());
    }

    // The first difference of two songs' pieces, said: none where they are the same.
    juce::String describeDifference (const SongPieces& cut, const SongPieces& reference)
    {
        if (cut.song != reference.song)
            return "the song's own piece: " + cut.song + " cut, " + reference.song + " the reference's";

        for (const auto& [name, bytes] : reference.pieces)
            if (const auto found = cut.pieces.find (name); found == cut.pieces.end())
                return "a piece the reference's has, the cut not: " + textOf (bytes).substring (0, 2000);

        for (const auto& [name, bytes] : cut.pieces)
        {
            const auto found = reference.pieces.find (name);

            if (found == reference.pieces.end())
                return "a piece the cut has, the reference's not: " + textOf (bytes).substring (0, 2000);

            if (found->second != bytes)
                return "a piece of the same name with other bytes: " + name;
        }

        return {};
    }

    // A text as the writer writes it: without what XML 1.0 can't hold (a control character but a tab and line ends, a
    // surrogate, U+FFFE and U+FFFF), which it drops (SongText.h: writeEscaped()).
    juce::String asWritten (const juce::String& text)
    {
        juce::String kept;

        for (auto p = text.getCharPointer(); ! p.isEmpty();)
            if (const auto c = p.getAndAdvance();
                ! ((c < 0x20 && c != 0x09 && c != 0x0a && c != 0x0d) || (c >= 0xd800 && c <= 0xdfff) || c == 0xfffe || c == 0xffff))
                kept += juce::String::charToString (c);

        return kept;
    }

    // The values given of the parameters of each device in an element, by the device's ID, their texts as written: what a
    // split keeps of them, and a join gives back.
    void collectDevicesValues (const juce::ValueTree& element, const PluginParameterValues& parameters, PluginParameterValues& into)
    {
        if (element.hasType (schema::DEVICE))
        {
            const auto id = (std::uint64_t) element[schema::deviceID].toString().getLargeIntValue();

            if (const auto found = parameters.find (id); found != parameters.end() && ! found->second.empty())
                for (const auto& value : found->second)
                    into[id].push_back ({ asWritten (value.id), asWritten (value.name), value.value });
        }

        for (const auto& child : element)
            collectDevicesValues (child, parameters, into);
    }

    // The pieces joined again as they were cut, before the loader's passes (SongPieces.h: joinSongDocument()), as a tree.
    juce::ValueTree joinAsCut (const SongPieces& pieces, PluginParameterValues& parameters)
    {
        const ReadPiece read = [&pieces] (const juce::String& name) -> std::optional<juce::MemoryBlock>
        {
            if (const auto found = pieces.pieces.find (name); found != pieces.pieces.end())
                return found->second;

            return std::nullopt;
        };

        auto joined = joinSongDocument (pieces.song, read, &parameters);

        if (! joined.has_value())
            return {};

        test::TreeSink sink;
        copyElement (NodeView::root (*joined), sink);
        return sink.take();
    }
} // namespace

ScopedSplitReference::ScopedSplitReference (SplitReference reference)
    : before (getSplitReference())
{
    setSplitReference (reference);
}

ScopedSplitReference::~ScopedSplitReference()
{
    setSplitReference (before);
}

void checkPiecesAlike (const SongState& state, const PluginParameterValues& parameters, SplitMemory* memory, PiecesJoined joined)
{
    const ScopedSplitReference checkedHere (nullptr);
    const auto tree = writeSongTree (state);
    const auto reference = splitAsReference (tree, parameters);

    const auto cold = splitSong (state, parameters);
    {
        INFO ("cut cold");
        CHECK (describeDifference (cold, reference).toStdString() == "");
    }

    if (memory != nullptr)
    {
        const auto warm = splitSong (state, parameters, memory);
        INFO ("cut with what the split before kept");
        CHECK (describeDifference (warm, reference).toStdString() == "");
    }

    {
        INFO ("the model's cut of the tree");
        CHECK (describeDifference (splitSong (tree, parameters), reference).toStdString() == "");
    }

    if (joined == PiecesJoined::too)
    {
        PluginParameterValues parametersJoined;
        const auto again = joinAsCut (cold, parametersJoined);
        INFO ("the pieces joined again");
        REQUIRE (again.isValid());
        CHECK (textOf (writeElement (again)).toStdString() == textOf (writeElement (tree)).toStdString());

        // The values of the parameters of each device the song holds (a DEVICE: Schema.h) given any, as given.
        PluginParameterValues given;
        collectDevicesValues (tree, parameters, given);
        CHECK (parametersJoined == given);
    }
}

PluginParameterValues makeParameterValues (const SongState& state)
{
    PluginParameterValues values;

    for (const auto& [id, device] : state.devices.devices)
        values[id] = { { "cutoff", "Cutoff & <Q>", 0.25f }, { "mix", "Mix", (float) (id % 7) / 7.0f } };

    return values;
}
} // namespace phazite::test
