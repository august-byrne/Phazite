// SPDX-License-Identifier: AGPL-3.0-or-later
#include "internal/SongPieces.h"
#include "model/base/Json.h"
#include "model/base/internal/ElementSink.h"
#include "model/base/internal/ElementView.h"
#include "model/base/internal/Schema.h"
#include "model/base/internal/SongText.h"
#include "model/base/internal/WholeState.h"
#include "model/base/internal/XmlReader.h"
#include "model/project/internal/Project.h"

#include <juce_cryptography/juce_cryptography.h>

#include <algorithm>
#include <atomic>
#include <functional>
#include <memory>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace phazite
{
namespace
{
    namespace versions = schema::versions;

    // A list of an element's notes or points this long or longer is in runs, each ending after about one in averageRun of
    // them: after one whose text's FNV-1a hash is a multiple of averageRun. Where a run ends depends on what it holds alone,
    // so that a note added, changed or taken away changes its own run, and the runs after it stay. How the writer chooses,
    // which a reader needn't know.
    constexpr int fewestInRuns = 128;
    constexpr std::uint64_t averageRun = 64;

    std::uint64_t hashForRuns (const char* data, size_t size) noexcept
    {
        std::uint64_t hash = 14695981039346656037ull; // FNV-1a, 64 bits: the same on every computer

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

    // What tells an element from others of its type in its parent ("TRACK:12"), as a merge's clash names it.
    juce::String describe (const juce::ValueTree& element)
    {
        return element.getType().toString() + ":" + schema::getElementKey (element);
    }

    //==============================================================================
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

            return keep (writeElement (values));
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

    //==============================================================================
    // Whether a text is a name XML takes, as juce::XmlElement::isValidXmlName() tells it: a letter, "_" or ":" first, then those,
    // digits, "-", "." and the characters past ASCII XML 1.0 allows in names.
    bool isNameStart (juce::juce_wchar c) noexcept
    {
        return c == ':' || c == '_' || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= 0xc0 && c <= 0xd6)
               || (c >= 0xd8 && c <= 0xf6) || (c >= 0xf8 && c <= 0x2ff) || (c >= 0x370 && c <= 0x37d) || (c >= 0x37f && c <= 0x1fff)
               || (c >= 0x200c && c <= 0x200d) || (c >= 0x2070 && c <= 0x218f) || (c >= 0x2c00 && c <= 0x2fef)
               || (c >= 0x3001 && c <= 0xd7ff) || (c >= 0xf900 && c <= 0xfdcf) || (c >= 0xfdf0 && c <= 0xfffd)
               || (c >= 0x10000 && c <= 0xeffff);
    }

    bool isNameBody (juce::juce_wchar c) noexcept
    {
        return isNameStart (c) || c == '-' || c == '.' || (c >= '0' && c <= '9') || c == 0xb7 || (c >= 0x300 && c <= 0x36f)
               || (c >= 0x203f && c <= 0x2040);
    }

    bool isValidXmlName (const juce::String& text)
    {
        auto p = text.getCharPointer();

        if (p.isEmpty() || ! isNameStart (p.getAndAdvance()))
            return false;

        while (! p.isEmpty())
            if (! isNameBody (p.getAndAdvance()))
                return false;

        return true;
    }

    // What a reference names, made of what the reference says of it: a stand-in, its type and key alone (for the pieces a piece
    // names: findReferences()).
    juce::ValueTree makeStandIn (const NodeView& reference)
    {
        const auto type = reference[versions::pieceType].text();

        if (! isValidXmlName (type))
            return {}; // a damaged reference names no type an element can have

        juce::ValueTree standIn (type);

        for (int i = 0; i < reference.getNumProperties(); ++i)
            if (! reference.getPropertyNameText (i).starts_with ('_'))
                standIn.setProperty (reference.getPropertyName (i), reference.getProperty (i).text(), nullptr);

        standIn.setProperty (versions::missing, true, nullptr);
        return standIn;
    }

    // A text of the store's own names, as a Document's element or attribute is named by it.
    std::string_view textOf (const juce::Identifier& name) noexcept
    {
        return name.getCharPointer().getAddress();
    }

    // A piece's elements joined into one Document, each piece read by Phazite's reader of XML (XmlReader.h), its bytes kept by
    // the Document; a piece's reference in its place made the piece's element (or a run's elements), a _bytes' piece the
    // property it names, in base 64 (SongText.h: writeBytes()); what can't be read a stand-in (xml::Node::keptOut), listed, or
    // the whole join fails.
    struct Joiner
    {
        const ReadPiece& read;
        PluginParameterValues* parameters;
        std::vector<MissingPiece>* missing; // given: as much as can be read, with stand-ins for the rest
        bool failed = false;
        xml::Document joined {};

        std::optional<xml::Read> parse (const juce::String& name) const
        {
            auto bytes = read (name);

            // A piece whose bytes are no UTF-8 text is damaged, as one whose text is no XML.
            if (! bytes.has_value()
                || ! juce::CharPointer_UTF8::isValidString (static_cast<const char*> (bytes->getData()), (int) bytes->getSize()))
                return std::nullopt;

            auto piece = xml::read (std::make_shared<const juce::MemoryBlock> (std::move (*bytes)), schema::getNameTable());

            if (piece.problem != xml::Problem::none)
                return std::nullopt;

            return piece;
        }

        // A piece that couldn't be read: listed, or the whole join fails.
        void lose (juce::StringArray path, const juce::String& what, const juce::String& piece)
        {
            if (missing == nullptr)
            {
                failed = true;
                return;
            }

            path.add (what);
            missing->push_back ({ path, piece });
        }

        // An element joined so far, as a merge's clash names it ("TRACK:12").
        juce::String describe (std::uint32_t element) const
        {
            const NodeView view (joined, element);
            return juce::String::fromUTF8 (view.getTypeName().data(), (int) view.getTypeName().size()) + ":" + schema::getElementKey (view);
        }

        void markMissing (std::uint32_t element)
        {
            joined.setAttribute (element, xml::unknownName, textOf (versions::missing), Held (true));
            joined.setFlags (element, xml::Node::keptOut);
        }

        // What a reference names, made of what the reference says of it: a stand-in in its place, its type and key alone; its
        // description (describe()), or that of no element where the reference names no type an element can have.
        juce::String addStandIn (const NodeView& reference, std::uint32_t parent)
        {
            const auto type = reference.find (textOf (versions::pieceType)).text();

            if (! isValidXmlName (type))
                return ":"; // a damaged reference names no type an element can have

            if (missing == nullptr)
                return {};

            const auto typeText = joined.keep (type.toStdString());
            const auto standIn = joined.addElement (parent, schema::getNameTable().find (typeText), typeText);

            for (int i = 0; i < reference.getNumProperties(); ++i)
                if (const auto name = reference.getPropertyNameText (i); ! name.starts_with ('_'))
                    joined.addAttribute (standIn, reference.getPropertyNameID (i), name, reference.getProperty (i));

            markMissing (standIn);
            return describe (standIn);
        }

        void readParameters (std::uint32_t device, const juce::String& name)
        {
            const auto piece = parse (name);

            if (! piece.has_value() || parameters == nullptr)
                return;

            auto& values = (*parameters)[(std::uint64_t) NodeView (joined, device)[schema::deviceID].text().getLargeIntValue()];

            for (const auto parameter : NodeView::root (piece->document))
                if (parameter.getTypeName() == textOf (versions::PARAMETER))
                    values.push_back ({ parameter.find (textOf (versions::parameterID)).text(),
                                        parameter.find (textOf (versions::parameterName)).text(),
                                        readFloat (parameter.find (textOf (versions::parameterValue)).text()) });
        }

        // A piece's elements from one of them (a run's each), added under an element of the joined one (none: the root): its
        // bytes kept by the joined Document once, what its reader noted noted there.
        void convert (const xml::Document& piece, std::uint32_t index, std::uint32_t parent, const juce::StringArray& path)
        {
            takeIn (piece);
            convertElement (piece, index, parent, path);
        }

        void takeIn (const xml::Document& piece)
        {
            joined.keepBytesOf (piece);
            joined.notes.replacedBytes = joined.notes.replacedBytes || piece.notes.replacedBytes;
            joined.notes.attributeTwice = joined.notes.attributeTwice || piece.notes.attributeTwice;
            joined.notes.documentType = joined.notes.documentType || piece.notes.documentType;
        }

        // An element of a piece's Document, and everything in it, added under an element of the joined one.
        void convertElement (const xml::Document& piece, std::uint32_t index, std::uint32_t parent, juce::StringArray path)
        {
            const NodeView element (piece, index);
            const auto made = joined.addElement (parent, element.getTypeID(), element.getTypeName());

            for (int i = 0; i < element.getNumProperties(); ++i)
                joined.addAttribute (made, element.getPropertyNameID (i), element.getPropertyNameText (i), element.getProperty (i));

            path.add (describe (made));

            for (const auto child : element)
            {
                const auto type = child.getTypeName();

                if (type == textOf (versions::BYTES))
                {
                    const auto hash = child.find (textOf (versions::bytesHash)).text();
                    const auto name = child.find (textOf (versions::bytesName)).text();

                    // A damaged piece may name no property an element can have (none, or no name XML can write): left out.
                    if (! isValidXmlName (name))
                        continue;

                    if (const auto bytes = read (hash))
                    {
                        const auto nameText = joined.keep (name.toStdString());
                        joined.setAttribute (made, schema::getNameTable().find (nameText), nameText,
                                             Held::ofText (joined.keep (writeBytes (*bytes).toStdString()), false));
                    }
                    else
                    {
                        lose (path, versions::BYTES.toString() + ":" + name, hash);
                        markMissing (made);
                    }
                }
                else if (type == textOf (versions::PARAMETERS))
                {
                    readParameters (made, child.find (textOf (versions::parametersHash)).text());
                }
                else if (type == textOf (versions::PIECE))
                {
                    const auto hash = child.find (textOf (versions::pieceHash)).text();
                    const auto pieceType = child.find (textOf (versions::pieceType)).text();
                    const auto held = parse (hash);
                    const auto heldType = held.has_value() ? NodeView::root (held->document).getTypeName() : std::string_view();

                    if (! held.has_value() || heldType != std::string_view (pieceType.toRawUTF8()))
                    {
                        // A run lost: the element it is in stands in for itself. Another piece: a stand-in in its place.
                        if (pieceType == versions::RUN.toString())
                        {
                            lose (path, pieceType, hash);
                            markMissing (made);
                        }
                        else
                        {
                            lose (path, addStandIn (child, made), hash);
                        }

                        continue;
                    }

                    if (pieceType == versions::RUN.toString())
                    {
                        takeIn (held->document);

                        for (const auto inRun : NodeView::root (held->document))
                            convertElement (held->document, inRun.getIndex(), made, path);
                    }
                    else
                    {
                        convert (held->document, held->document.getRoot(), made, path);
                    }
                }
                else if (! type.starts_with ('_')) // the store's own, which this build doesn't know: left out
                {
                    convertElement (piece, child.getIndex(), made, path);
                }
            }
        }
    };

    //==============================================================================
    // Whether a song holds each item's ID once, and each clip each note's, every one of them one the checks keep (above 0,
    // below 2^62), where the checks look (elements of the types Phazite knows: Schema.h, isKnownType(); a stand-in left out),
    // and isn't one the checks give its IDs anew (Schema.h: mustGiveIDsAnew(), the loader's one rule): else they give some
    // anew (SongLoader.cpp: keepIDs()).
    bool holdsEachIDOnce (const NodeView& song)
    {
        std::set<std::uint64_t> items;
        auto once = true;
        const auto take = [&once] (std::set<std::uint64_t>& seen, const Held& value)
        {
            const auto id = value.id();
            once = once && id > 0 && id < schema::maxID && seen.insert (id).second;
        };

        // A lambda handed itself, not a std::function that holds it, which would allocate on libstdc++ for its three
        // references.
        const auto visit = [&items, &take] (const auto& self, const NodeView& element) -> void
        {
            for (const auto child : element)
            {
                // As the loader walks a song: a stand-in, and an element of a type Phazite doesn't know, which it keeps as it
                // is, with everything in it.
                if (! child.isKnown())
                    continue;

                if (child.hasType (schema::CLIP))
                {
                    std::set<std::uint64_t> notes;

                    for (const auto note : child)
                        if (note.hasType (schema::NOTE))
                            take (notes, note[schema::noteID]);
                }

                const auto type = child.getType();

                if (! child.hasType (schema::NOTE))
                    for (const auto* property : { &schema::trackID, &schema::channelFader, &schema::channelVCA })
                        if (schema::holdsID (type, *property) && (property == &schema::trackID || child.hasProperty (*property)))
                            take (items, child[*property]);

                self (self, child);
            }
        };

        visit (visit, song);
        return once && ! mustGiveIDsAnew (findLargestID (song), song[schema::nextID].id());
    }

    // Whether a joined song holds a stand-in for what couldn't be read: then it is read in part.
    bool holdsStandIn (const NodeView& element)
    {
        if (element.isKeptOut())
            return true;

        for (const auto child : element)
            if (holdsStandIn (child))
                return true;

        return false;
    }
} // namespace

juce::String getPieceName (const juce::MemoryBlock& block)
{
    return juce::SHA256 (block).toHexString();
}

namespace
{
    std::atomic<int> songsSplit { 0 }, songsSplitOnMessageThread { 0 };
}

SongsSplit countSongsSplit()
{
    return { songsSplit.load(), songsSplitOnMessageThread.load() };
}

SongPieces splitSong (const juce::ValueTree& song, const PluginParameterValues& parameters)
{
    if (song.hasType (schema::PHAZITE))
    {
        ++songsSplit;

        if (juce::MessageManager::existsAndIsCurrentThread())
            ++songsSplitOnMessageThread;
    }

    SongPieces result;
    Splitter splitter { result, parameters };
    result.song = splitter.split (song);
    return result;
}

std::optional<xml::Document> joinSongDocument (const juce::String& name, const ReadPiece& read, PluginParameterValues* parameters,
                                               std::vector<MissingPiece>* missing)
{
    Joiner joiner { read, parameters, missing };
    const auto piece = joiner.parse (name);

    if (! piece.has_value())
    {
        if (missing != nullptr)
            missing->push_back ({ {}, name });

        return std::nullopt;
    }

    joiner.convert (piece->document, piece->document.getRoot(), xml::Node::none, {});

    if (joiner.failed)
        return std::nullopt;

    return std::move (joiner.joined);
}

namespace
{
    // What no version holds, taken out of a commit's song once the passes made it consistent (loadCommitDocument()).
    void takeOutWhatIsNoVersions (xml::Document& joined)
    {
        auto song = NodeRef::root (joined);

        for (auto child : song)
            if (child.hasType (schema::MERGING))
                child.remove();

        song.removeProperty (schema::versionsBranch);
        song.removeProperty (schema::versionsBase);
    }
} // namespace

std::optional<SongState> loadCommitDocument (xml::Document& joined, const juce::File& projectFolder)
{
    if (! NodeView::root (joined).hasType (schema::PHAZITE))
        return std::nullopt;

    makeDocumentConsistent (joined, projectFolder, ReadAs::whole);
    takeOutWhatIsNoVersions (joined);
    return readConsistentSong (joined);
}

juce::ValueTree joinSong (const juce::String& name, const ReadPiece& read, PluginParameterValues* parameters,
                          std::vector<MissingPiece>* missing, const juce::File& projectFolder, bool* idsGivenAnew, JoinedAs as)
{
    if (idsGivenAnew != nullptr)
        *idsGivenAnew = false;

    auto joined = joinSongDocument (name, read, parameters, missing);

    if (! joined.has_value())
        return {};

    const auto root = NodeView::root (*joined);

    // A piece that is no song (a track's, joined alone): its numbers made readable alone, as it is.
    if (! root.hasType (schema::PHAZITE))
    {
        makeExponentsReadable (*joined);
        TreeSink sink;
        copyElement (root, sink);
        return sink.take();
    }

    if (idsGivenAnew != nullptr)
        *idsGivenAnew = ! holdsEachIDOnce (root);

    // Read whole, the song as it opens, as the song holds it (SongState.h: writeSongTree()). Read in part, what names an ID it
    // hasn't may name what wasn't read: kept, for the song it is taken into to judge, its stand-ins in their places, each
    // element as the passes left it. The project's file isn't read: the checks take the folder it is in.
    if (! holdsStandIn (root))
    {
        const auto state = as == JoinedAs::commit ? loadCommitDocument (*joined, projectFolder) : loadSong (*joined, projectFolder);
        return state.has_value() ? writeSongTree (*state) : juce::ValueTree();
    }

    makeDocumentConsistent (*joined, projectFolder, ReadAs::inPart);

    if (as == JoinedAs::commit)
        takeOutWhatIsNoVersions (*joined);
    TreeSink sink;
    copyElement (NodeView::root (*joined), sink);
    return sink.take();
}

bool holdsStandIn (const juce::ValueTree& element)
{
    if (element.hasProperty (schema::versions::missing))
        return true;

    for (const auto& child : element)
        if (holdsStandIn (child))
            return true;

    return false;
}

std::vector<PieceReference> findReferences (const juce::MemoryBlock& piece, bool* unknown)
{
    // A piece whose bytes are no UTF-8 text (a plug-in's state) names nothing, as one whose text is no XML.
    std::vector<PieceReference> found;

    if (unknown != nullptr)
        *unknown = false;

    if (! juce::CharPointer_UTF8::isValidString (static_cast<const char*> (piece.getData()), (int) piece.getSize()))
        return found;

    // Read by Phazite's reader of XML (XmlReader.h), as a piece is joined, within a song's limits. One it refuses names none
    // it can tell, though it may name some (another writer's text, as a piece's bytes are checked against its name).
    const auto read = xml::readOther (std::make_shared<const juce::MemoryBlock> (piece), schema::getNameTable());

    if (read.problem != xml::Problem::none)
    {
        if (unknown != nullptr)
        {
            const std::string_view text (static_cast<const char*> (piece.getData()), piece.getSize());

            for (const auto* type : { &versions::PIECE, &versions::BYTES, &versions::PARAMETERS })
                *unknown = *unknown || text.find ("<" + type->toString().toStdString()) != std::string_view::npos;
        }

        return found;
    }

    // The elements in the text's order, a parent before its children (XmlReader.h), without recursion: a reference, and
    // nothing inside it, under the piece's element.
    const auto& document = read.document;
    std::vector<bool> inReference (document.getNumNodes(), false);

    for (std::uint32_t i = 1; i < document.getNumNodes(); ++i)
    {
        const NodeView child (document, i);
        const auto parent = document.node (i).parent;

        if (inReference[parent])
        {
            inReference[i] = true;
            continue;
        }

        inReference[i] = true;

        if (child.hasType (versions::PIECE))
        {
            const auto type = child[versions::pieceType].text();
            found.push_back (
                { child[versions::pieceHash].text(), type == versions::RUN.toString() ? type : describe (makeStandIn (child)) });
        }
        else if (child.hasType (versions::BYTES))
        {
            found.push_back ({ child[versions::bytesHash].text(), versions::BYTES.toString() + ":" + child[versions::bytesName].text() });
        }
        else if (child.hasType (versions::PARAMETERS))
        {
            found.push_back ({ child[versions::parametersHash].text(), versions::PARAMETERS.toString() });
        }
        else
        {
            inReference[i] = false;
        }
    }

    return found;
}

juce::MemoryBlock writeElement (const juce::ValueTree& element)
{
    juce::MemoryOutputStream out;
    writePlainElement (out, element);
    return toBlock (out);
}

juce::ValueTree readElement (const juce::MemoryBlock& block)
{
    if (! juce::CharPointer_UTF8::isValidString (static_cast<const char*> (block.getData()), (int) block.getSize()))
        return {};

    // Read by Phazite's reader of XML (XmlReader.h), which leaves out the text between tags.
    const auto read = xml::read (std::make_shared<const juce::MemoryBlock> (block), schema::getNameTable());

    if (read.problem != xml::Problem::none)
        return {};

    TreeSink sink;
    copyElement (NodeView::root (read.document), sink);
    return sink.take();
}
} // namespace phazite
