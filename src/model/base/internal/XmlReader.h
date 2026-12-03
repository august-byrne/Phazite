// SPDX-License-Identifier: AGPL-3.0-or-later
// Phazite's own reader of XML: a text's bytes made a Document of elements and their attributes, each a view into the bytes,
// for the song's text (a project file, a version's piece). What XML 1.0 asks of a reader of this format, and nothing else: the
// declaration, comments and processing instructions skipped; elements and attributes; the five named entities and character
// references; text and CDATA between tags skipped (the song holds none), or kept where asked (Text::kept: a DAWproject's
// metadata, model/project/internal/DawProject.h); a document type declaration skipped (its comments,
// processing instructions and quoted texts passed over whole), nothing in it expanded. Four leniencies keep the files
// Phazite always opened opening: a name of any letters, digits, "_", ":", ".", "-" and any character past ASCII; "<" in a
// value; raw tabs and line ends in a value, kept as they are; and NUL bytes and white space after the root. Everything else
// that isn't well-formed XML is refused, each with its reason (Problem): a text cut short among them, as Phazite writes a
// file whole or not at all. A byte that isn't UTF-8, and a character reference to what is no character (&#0;, a surrogate,
// past U+10FFFF, digits past any character), read as U+FFFD. Text from anyone: bounded in size (after it is made UTF-8 too)
// and depth, never lets an exception out, never reads past its bytes, and no recursion of its own. Any thread.
#pragma once

#include "model/base/internal/Held.h"
#include "model/base/internal/NameID.h"

#include <juce_core/juce_core.h>

#include <cstdint>
#include <limits>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace phazite::xml
{
// The largest text the reader takes, as UTF-8: the largest for which every size and index in it is safe. A value's length
// is made an int (Held.h: text(), juce::String's), and an element's or an attribute's index is a std::uint32_t (Node).
inline constexpr std::size_t largestText = (std::size_t) std::numeric_limits<int>::max();
static_assert (largestText <= (std::size_t) std::numeric_limits<int>::max(), "a value's length is made an int");
static_assert (largestText <= (std::size_t) std::numeric_limits<std::uint32_t>::max(), "an element's index is a std::uint32_t");

struct Limits
{
    std::size_t mostBytes = largestText; // a test's smaller limit, given (tests/XmlReaderTests.cpp)
    int mostDepth = 256;                 // elements nested: the passes and the readers that walk a song recurse: this keeps them
};

// Why a text isn't a Document.
enum class Problem
{
    none,
    tooLarge,              // past Limits::mostBytes, as it is or once made UTF-8
    tooLargeHere,          // the memory to read it couldn't be had (a std::bad_alloc, caught at read()'s edge)
    tooDeep,               // an element at a level past Limits::mostDepth, with an end tag of its own or none ("<A/>")
    tooManyAttributes,     // an element with more than 65,535 attributes as written: a pass that takes some out moves the rest
    noElement,             // no root element
    malformedTag,          // a '<' that starts nothing XML has, a name missing, an attribute without '=', a value without quotes
    unclosed,              // the text ends inside a tag, a comment, a value, or before an element is closed (a NUL byte ends it)
    mismatchedEnd,         // an end tag that isn't the open element's
    unknownEntity,         // an '&' that isn't one of the five nor a character reference (a document type's entities among them)
    badCharacterReference, // a character reference without digits or without its ';'
    afterTheRoot           // something other than white space, comments, processing instructions or NUL bytes after the root
};

struct Node
{
    static constexpr std::uint32_t none = 0xffffffff;

    NameID type = unknownName;
    std::string_view typeName {}; // as the text has it
    std::uint32_t parent = none, firstChild = none, lastChild = none, nextSibling = none;
    std::uint32_t firstAttribute = 0, numAttributes = 0;
    std::uint8_t flags = 0;

    static constexpr std::uint8_t takenOut = 1; // a loader's pass took it out, with all it holds
    static constexpr std::uint8_t keptOut = 2;  // a version's stand-in for a piece that couldn't be read: no pass reads it

    bool isTakenOut() const noexcept { return (flags & takenOut) != 0; }
};

struct Attribute
{
    NameID name = unknownName;
    std::string_view nameText {};
    Held value {}; // the text between its quotes (its entities unescaped as it is read), or a value a loader's pass set
};

// The elements of one text, or of several (a version's pieces joined, each piece's bytes kept), in one array, a parent before
// its children; and what a loader's passes changed of them (an element taken out, an attribute set or taken out), without
// moving an element. An element's attributes are next to each other, in their order (one added goes last, as in a
// juce::ValueTree), which is what reads them by place.
class Document
{
public:
    Document() = default;
    Document (Document&&) noexcept = default;
    Document& operator= (Document&&) noexcept = default;
    Document (const Document&) = delete;
    Document& operator= (const Document&) = delete;

    bool isEmpty() const noexcept { return nodes.empty(); }
    std::uint32_t getRoot() const noexcept { return nodes.empty() ? Node::none : 0; }
    std::uint32_t getNumNodes() const noexcept { return (std::uint32_t) nodes.size(); }
    const Node& node (std::uint32_t index) const noexcept { return nodes[index]; }
    const Attribute* getAttributes (std::uint32_t index) const noexcept { return attributes.data() + nodes[index].firstAttribute; }

    // An element added: the root where none is there yet (parent none), else the last child of the parent given. Its
    // attributes are added to the element added last, before its children are (the order the reader and a sink go in).
    std::uint32_t addElement (std::uint32_t parent, NameID type, std::string_view typeName);
    void addAttribute (std::uint32_t element, NameID name, std::string_view nameText, Held value);

    // What a loader's passes change: an attribute set (in its place, or last where the element hasn't it), or taken out (the
    // others move up); an element taken out with everything in it; an element's flags.
    void setAttribute (std::uint32_t element, NameID name, std::string_view nameText, Held value);
    void removeAttribute (std::uint32_t element, std::uint32_t place);
    void takeOut (std::uint32_t element) noexcept { nodes[element].flags |= Node::takenOut; }
    void setFlags (std::uint32_t element, std::uint8_t flags) noexcept { nodes[element].flags |= flags; }

    // An element's type's number changed, its name's text as it is: a stand-in's made unknown while the passes run.
    void setType (std::uint32_t element, NameID type) noexcept { nodes[element].type = type; }

    // A Document's own copy of a text it holds a view of (a value a pass sets, a version's stand-in, a name of a tree's): kept
    // as long as the Document.
    std::string_view keep (std::string text);

    // The bytes the views point into, kept as long as the Document; and those another Document's views point into (a version's
    // piece, whose elements this one takes in).
    void keepBytes (std::shared_ptr<const juce::MemoryBlock> bytes) { texts.push_back (std::move (bytes)); }
    void keepBytesOf (const Document& other) { texts.insert (texts.end(), other.texts.begin(), other.texts.end()); }

    void reserve (std::size_t numNodes, std::size_t numAttributes);

    // The text an element holds between its tags, its own and not its children's, where the reader kept it (Text::kept): its
    // pieces of text and of CDATA joined in their order, the text's entities unescaped, its line ends as they are; empty
    // where it holds none, or none was kept. And a piece of it added (the reader's).
    juce::String getText (std::uint32_t element) const;
    void addText (std::uint32_t element, Held text);

    // What the reader did that a file Phazite wrote never needs: bytes that weren't UTF-8, or character references to what is
    // no character, read as U+FFFD; an attribute given twice left out (its first holds); a document type skipped; UTF-16
    // read. For the tests and the fuzzers, never for the song.
    struct Notes
    {
        bool replacedBytes = false, attributeTwice = false, documentType = false, fromUtf16 = false;
    };

    Notes notes {};

private:
    std::vector<std::shared_ptr<const juce::MemoryBlock>> texts; // the bytes the views point into
    std::vector<Node> nodes;
    std::vector<Attribute> attributes;
    std::vector<std::unique_ptr<std::string>> ownTexts;
    std::vector<std::pair<std::uint32_t, Held>> textPieces; // the text kept between tags, each piece by its element, in order

    void moveAttributesToEnd (std::uint32_t element);
};

struct Read
{
    Document document {};
    Problem problem = Problem::none;
    std::size_t at = 0; // the byte it was found at, in the text as read (UTF-8)
    int line = 0;       // its line, from 1

    // What went wrong and where ("line 12: an end tag that closes another element"), for the error a project shows.
    juce::String describe() const;
};

// Whether the text between tags is skipped (a song's, which holds none) or kept (Document::getText()).
enum class Text
{
    skipped,
    kept
};

// A text's bytes read as a Document. UTF-8 (a byte-order mark skipped); UTF-16 with a byte-order mark read as UTF-16 (a lone
// surrogate as U+FFFD); any byte that isn't part of UTF-8 replaced by U+FFFD. Names numbered with the table given. The
// bytes are kept by the Document.
Read read (std::shared_ptr<const juce::MemoryBlock> bytes, const NameTable&, Limits = {}, Text = Text::skipped);

// The same, for a text that is no song read to be loaded (a DAWproject's, a record of the versions' store, a piece read for
// the pieces it names): counted apart from read()'s.
Read readOther (std::shared_ptr<const juce::MemoryBlock> bytes, const NameTable&, Limits = {}, Text = Text::skipped);

// How many texts read() read since Phazite started, on any thread: what the speed gates count of an open and of a version's
// song (tests/PerformanceGateTests.cpp); and how many readOther() read.
int countDocumentsRead();
int countOtherDocumentsRead();

// Only the root's start tag (the versions' names a project file says it grew from: model/versions/internal/VersionHistory.h,
// findVersionsNamedByProject()): its attributes, without reading what follows it.
Read readRootTag (std::shared_ptr<const juce::MemoryBlock> bytes, const NameTable&);
} // namespace phazite::xml
