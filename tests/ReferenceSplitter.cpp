// SPDX-License-Identifier: AGPL-3.0-or-later
#include "ReferenceSplitter.h"
#include "TreeForm.h"

#include "model/base/internal/Schema.h"
#include "model/base/internal/SongText.h"
#include "model/base/internal/WholeState.h"

#include <cstdint>
#include <utility>

namespace phazite::test
{
namespace
{
    namespace versions = schema::versions;

    // A parent's notes or points are in runs from this many of them on, each run ending after one whose text's FNV-1a hash
    // is a multiple of averageRun (docs/versions-format.md).
    constexpr int fewestInRuns = 128;
    constexpr std::uint64_t averageRun = 64;

    std::uint64_t hashForRuns (const char* data, size_t size) noexcept
    {
        std::uint64_t hash = 14695981039346656037ull; // FNV-1a, 64 bits

        for (size_t i = 0; i < size; ++i)
        {
            hash ^= (std::uint8_t) data[i];
            hash *= 1099511628211ull;
        }

        return hash;
    }

    juce::MemoryBlock toBlock (juce::MemoryOutputStream& out)
    {
        return { out.getData(), out.getDataSize() };
    }

    // An element whole on one line, its properties by their names' bytes.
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

    void writeEmptyElement (juce::OutputStream& out, const juce::Identifier& type, PropertyTexts properties)
    {
        sortByName (properties);
        writeStartTag (out, type.toString(), properties);
        out << "/>";
    }

    struct Splitter
    {
        SongPieces& result;
        const PluginParameterValues& parameters;

        juce::String keep (juce::MemoryBlock block)
        {
            auto name = getPieceName (block);
            result.pieces.emplace (name, std::move (block));
            return name;
        }

        // A piece in its place: its name, the type of what it holds, and the properties of that element's key.
        void writeReference (juce::OutputStream& out, const juce::String& name, const juce::String& type,
                             const juce::ValueTree& element = {})
        {
            PropertyTexts properties { { versions::pieceHash.toString(), name }, { versions::pieceType.toString(), type } };

            if (element.isValid())
                for (const auto& key : schema::getKeyProperties (element.getType()))
                    if (element.hasProperty (key))
                        properties.emplace_back (key, writeValue (element[key]));

            writeEmptyElement (out, versions::PIECE, std::move (properties));
        }

        // A plug-in's parameters' values, if given, as a piece of their own: its name, or none.
        juce::String keepParameters (const juce::ValueTree& element)
        {
            if (! element.hasType (schema::DEVICE))
                return {};

            const auto id = (std::uint64_t) element[schema::deviceID].toString().getLargeIntValue();
            const auto found = parameters.find (id);

            if (found == parameters.end() || found->second.empty())
                return {};

            juce::ValueTree values (versions::PARAMETERS);

            for (const auto& parameter : found->second)
                values.appendChild (juce::ValueTree (versions::PARAMETER, { { versions::parameterID, parameter.id },
                                                                            { versions::parameterName, parameter.name },
                                                                            { versions::parameterValue, parameter.value } }),
                                    nullptr);

            juce::MemoryOutputStream out;
            writePlainElement (out, values);
            return keep (toBlock (out));
        }

        // An element, which a piece of its own holds, as its piece: its name.
        juce::String split (const juce::ValueTree& element)
        {
            juce::MemoryOutputStream out;
            write (out, element);
            return keep (toBlock (out));
        }

        // An element into the piece being written: its properties, but those whose values are bytes, each a piece of its
        // own named by a _bytes element first among its children; its plug-in's parameters' values, likewise; then its
        // children, those that are pieces of their own each a reference in its place, and many notes or points in runs.
        void write (juce::OutputStream& out, const juce::ValueTree& element)
        {
            PropertyTexts properties, bytes;

            for (int i = 0; i < element.getNumProperties(); ++i)
            {
                const auto name = element.getPropertyName (i);
                auto text = writeValue (element[name]);

                // Bytes that come back as the same text, out of line; others (none, or not base 64) as they are.
                if (schema::isBytesProperty (element, name))
                {
                    if (const auto decoded = readBytes (text);
                        decoded.has_value() && decoded->getSize() > 0 && writeBytes (*decoded) == text)
                    {
                        bytes.emplace_back (name.toString(), keep (*decoded));
                        continue;
                    }
                }

                properties.emplace_back (name.toString(), std::move (text));
            }

            sortByName (properties);
            sortByName (bytes);
            const auto type = element.getType().toString();
            writeStartTag (out, type, properties);

            const auto parametersPiece = keepParameters (element);

            if (bytes.empty() && parametersPiece.isEmpty() && element.getNumChildren() == 0)
            {
                out << "/>";
                return;
            }

            out << '>';

            for (const auto& [name, piece] : bytes)
                writeEmptyElement (out, versions::BYTES,
                                   { { versions::bytesHash.toString(), piece }, { versions::bytesName.toString(), name } });

            if (parametersPiece.isNotEmpty())
                writeEmptyElement (out, versions::PARAMETERS, { { versions::parametersHash.toString(), parametersPiece } });

            int numInRuns = 0;

            for (const auto& child : element)
                numInRuns += schema::goesInRuns (child) ? 1 : 0;

            const auto inRuns = numInRuns >= fewestInRuns;
            juce::MemoryOutputStream run;
            bool runOpen = false;

            const auto endRun = [&]
            {
                if (! runOpen)
                    return;

                run << "</" << versions::RUN.toString() << '>';
                writeReference (out, keep (toBlock (run)), versions::RUN.toString());
                run.reset();
                runOpen = false;
            };

            for (const auto& child : element)
            {
                if (inRuns && schema::goesInRuns (child))
                {
                    if (! runOpen)
                    {
                        run << '<' << versions::RUN.toString() << '>';
                        runOpen = true;
                    }

                    const auto start = run.getDataSize();
                    writePlainElement (run, child);
                    const auto* data = static_cast<const char*> (run.getData()) + start;

                    if (hashForRuns (data, run.getDataSize() - start) % averageRun == 0)
                        endRun();

                    continue;
                }

                endRun();

                if (schema::isPieceOfItsOwn (child))
                    writeReference (out, split (child), child.getType().toString(), child);
                else
                    write (out, child);
            }

            endRun();
            out << "</" << type << '>';
        }
    };
} // namespace

SongPieces splitAsReference (const juce::ValueTree& song, const PluginParameterValues& parameters)
{
    SongPieces result;
    Splitter splitter { result, parameters };
    result.song = splitter.split (song);
    return result;
}
} // namespace phazite::test

namespace phazite::test
{
SongPieces splitStateAsReference (const SongState& state, const PluginParameterValues& parameters)
{
    return splitAsReference (writeSongTree (state), parameters);
}
} // namespace phazite::test
