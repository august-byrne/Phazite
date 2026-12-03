// SPDX-License-Identifier: AGPL-3.0-or-later
#include "internal/XmlReader.h"

#include <algorithm>
#include <atomic>
#include <new>
#include <string_view>
#include <unordered_set>

namespace phazite::xml
{
//==============================================================================
std::uint32_t Document::addElement (std::uint32_t parent, NameID type, std::string_view typeName)
{
    jassert ((parent == Node::none) == nodes.empty());
    const auto index = (std::uint32_t) nodes.size();
    auto& added = nodes.emplace_back();
    added.type = type;
    added.typeName = typeName;
    added.parent = parent;
    added.firstAttribute = (std::uint32_t) attributes.size();

    if (parent != Node::none)
    {
        auto& holder = nodes[parent];

        if (holder.lastChild == Node::none)
            holder.firstChild = index;
        else
            nodes[holder.lastChild].nextSibling = index;

        holder.lastChild = index;
    }

    return index;
}

void Document::moveAttributesToEnd (std::uint32_t element)
{
    auto& node = nodes[element];

    if (node.numAttributes == 0)
    {
        node.firstAttribute = (std::uint32_t) attributes.size();
        return;
    }

    if (node.firstAttribute + node.numAttributes == attributes.size())
        return;

    const std::vector<Attribute> own (attributes.begin() + node.firstAttribute,
                                      attributes.begin() + node.firstAttribute + node.numAttributes);
    node.firstAttribute = (std::uint32_t) attributes.size();
    attributes.insert (attributes.end(), own.begin(), own.end());
}

void Document::addAttribute (std::uint32_t element, NameID name, std::string_view nameText, Held value)
{
    moveAttributesToEnd (element);
    attributes.push_back ({ name, nameText, value });
    ++nodes[element].numAttributes;
}

void Document::setAttribute (std::uint32_t element, NameID name, std::string_view nameText, Held value)
{
    const auto& node = nodes[element];

    for (auto i = node.firstAttribute; i < node.firstAttribute + node.numAttributes; ++i)
    {
        auto& attribute = attributes[i];

        if (name != unknownName ? attribute.name == name : (attribute.name == unknownName && attribute.nameText == nameText))
        {
            attribute.value = value;
            return;
        }
    }

    addAttribute (element, name, nameText, value);
}

void Document::removeAttribute (std::uint32_t element, std::uint32_t place)
{
    auto& node = nodes[element];
    jassert (place < node.numAttributes);
    const auto first = attributes.begin() + node.firstAttribute;
    std::move (first + place + 1, first + node.numAttributes, first + place);
    --node.numAttributes;
}

std::string_view Document::keep (std::string text)
{
    return *ownTexts.emplace_back (std::make_unique<std::string> (std::move (text)));
}

void Document::reserve (std::size_t numNodes, std::size_t numAttributes)
{
    nodes.reserve (nodes.size() + numNodes);
    attributes.reserve (attributes.size() + numAttributes);
}

juce::String Document::getText (std::uint32_t element) const
{
    juce::String text;

    for (const auto& [holder, piece] : textPieces)
        if (holder == element)
            text += piece.text();

    return text;
}

void Document::addText (std::uint32_t element, Held text)
{
    textPieces.emplace_back (element, text);
}

//==============================================================================
namespace
{
    bool isSpace (char c) noexcept
    {
        return c == ' ' || (c >= 9 && c <= 13);
    }

    bool isNameCharacter (char c) noexcept
    {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == ':' || c == '.' || c == '-'
               || (unsigned char) c >= 0x80;
    }

    void appendCodePoint (std::uint32_t c, juce::MemoryOutputStream& out)
    {
        if (c < 0x80)
        {
            out.writeByte ((char) c);
        }
        else if (c < 0x800)
        {
            out.writeByte ((char) (0xc0 | (c >> 6)));
            out.writeByte ((char) (0x80 | (c & 0x3f)));
        }
        else if (c < 0x10000)
        {
            out.writeByte ((char) (0xe0 | (c >> 12)));
            out.writeByte ((char) (0x80 | ((c >> 6) & 0x3f)));
            out.writeByte ((char) (0x80 | (c & 0x3f)));
        }
        else
        {
            out.writeByte ((char) (0xf0 | (c >> 18)));
            out.writeByte ((char) (0x80 | ((c >> 12) & 0x3f)));
            out.writeByte ((char) (0x80 | ((c >> 6) & 0x3f)));
            out.writeByte ((char) (0x80 | (c & 0x3f)));
        }
    }

    constexpr std::uint32_t replacement = 0xfffd;

    // UTF-16 with its byte-order mark as UTF-8 (a surrogate without its other half as U+FFFD; an odd last byte left out).
    std::shared_ptr<const juce::MemoryBlock> fromUtf16 (const std::uint8_t* data, std::size_t size, bool littleEndian)
    {
        juce::MemoryOutputStream out (size + size / 2 + 16);
        const auto unitAt = [data, littleEndian] (std::size_t i)
        { return (std::uint32_t) (littleEndian ? data[i] | (data[i + 1] << 8) : (data[i] << 8) | data[i + 1]); };

        for (std::size_t i = 2; i + 1 < size; i += 2)
        {
            const auto unit = unitAt (i);

            if (unit >= 0xd800 && unit <= 0xdbff && i + 3 < size)
            {
                if (const auto low = unitAt (i + 2); low >= 0xdc00 && low <= 0xdfff)
                {
                    appendCodePoint (0x10000 + ((unit - 0xd800) << 10) + (low - 0xdc00), out);
                    i += 2;
                    continue;
                }
            }

            appendCodePoint (unit >= 0xd800 && unit <= 0xdfff ? replacement : unit, out);
        }

        return std::make_shared<const juce::MemoryBlock> (out.getData(), out.getDataSize());
    }

    // The length of the valid UTF-8 sequence at a place (Unicode's table 3-7), or 0 where none starts there.
    std::size_t sequenceAt (const std::uint8_t* data, std::size_t size, std::size_t i) noexcept
    {
        const auto b = data[i];

        if (b < 0x80)
            return 1;

        const auto continues = [data, size] (std::size_t at, std::uint8_t low, std::uint8_t high)
        { return at < size && data[at] >= low && data[at] <= high; };

        if (b >= 0xc2 && b <= 0xdf)
            return continues (i + 1, 0x80, 0xbf) ? 2 : 0;

        if (b >= 0xe0 && b <= 0xef)
        {
            const auto low = b == 0xe0 ? 0xa0 : 0x80, high = b == 0xed ? 0x9f : 0xbf;
            return continues (i + 1, (std::uint8_t) low, (std::uint8_t) high) && continues (i + 2, 0x80, 0xbf) ? 3 : 0;
        }

        if (b >= 0xf0 && b <= 0xf4)
        {
            const auto low = b == 0xf0 ? 0x90 : 0x80, high = b == 0xf4 ? 0x8f : 0xbf;
            return continues (i + 1, (std::uint8_t) low, (std::uint8_t) high) && continues (i + 2, 0x80, 0xbf)
                           && continues (i + 3, 0x80, 0xbf)
                       ? 4
                       : 0;
        }

        return 0;
    }

    // The text as UTF-8 that holds nothing else: as it is where it is so (nothing copied), else a copy with each byte that
    // isn't part of a valid sequence replaced by U+FFFD.
    std::shared_ptr<const juce::MemoryBlock> asUtf8 (std::shared_ptr<const juce::MemoryBlock> bytes, std::size_t start, bool& replaced)
    {
        const auto* data = static_cast<const std::uint8_t*> (bytes->getData());
        const auto size = bytes->getSize();
        auto i = start;

        while (i < size)
        {
            if (data[i] < 0x80)
            {
                ++i;
                continue;
            }

            if (const auto length = sequenceAt (data, size, i); length > 0)
                i += length;
            else
                break;
        }

        if (i == size)
            return bytes;

        replaced = true;
        juce::MemoryOutputStream out (size + 64);
        out.write (data, i);

        while (i < size)
        {
            if (const auto length = sequenceAt (data, size, i); length > 0)
            {
                out.write (data + i, length);
                i += length;
            }
            else
            {
                appendCodePoint (replacement, out);
                ++i;
            }
        }

        return std::make_shared<const juce::MemoryBlock> (out.getData(), out.getDataSize());
    }

    // One pass over the text, an element at a time, the open ones on a list (no recursion).
    class Parser
    {
    public:
        Parser (const char* textToRead, std::size_t textSize, std::size_t firstByte, const NameTable& table, const Limits& limitsToKeep,
                Text textBetweenTags, Read& readInto)
            : s (textToRead),
              n (textSize),
              p (firstByte),
              names (table),
              limits (limitsToKeep),
              keepText (textBetweenTags == Text::kept),
              result (readInto),
              document (readInto.document)
        {
        }

        void parse (bool rootTagAlone)
        {
            // Room for a song's usual share of elements and attributes in its text, up to a bound: a text that is one long
            // value (a plug-in's state) has few, and past the bound the lists grow as they fill.
            constexpr std::size_t mostNodesAhead = 1u << 20, mostAttributesAhead = 1u << 22;
            document.reserve (std::min (n / 64 + 4, mostNodesAhead), std::min (n / 16 + 4, mostAttributesAhead));

            if (! skipProlog())
                return;

            if (! readStartTag())
                return;

            if (rootTagAlone)
                return;

            while (! open.empty())
                if (! readContent())
                    return;

            readAfterTheRoot();
        }

    private:
        const char* s;
        const std::size_t n;
        std::size_t p;
        const NameTable& names;
        const Limits& limits;
        const bool keepText;
        Read& result;
        Document& document;
        std::vector<std::uint32_t> open {};
        std::unordered_set<std::string_view> seenNames {};

        // The byte at a place; NUL past the end, as a NUL byte ends the text.
        char at (std::size_t i) const noexcept { return i < n ? s[i] : '\0'; }
        char current() const noexcept { return at (p); }

        bool startsWith (std::string_view what) const noexcept
        {
            return p <= n && n - p >= what.size() && std::string_view (s + p, what.size()) == what;
        }

        bool fail (Problem problem)
        {
            result.problem = problem;
            result.at = std::min (p, n);
            return false;
        }

        void skipSpaces() noexcept
        {
            while (isSpace (current()))
                ++p;
        }

        // Past what ends a comment, a processing instruction or a CDATA section, or the text ends inside it.
        bool skipPast (std::string_view end)
        {
            for (;; ++p)
            {
                if (current() == '\0')
                    return fail (Problem::unclosed);

                if (startsWith (end))
                {
                    p += end.size();
                    return true;
                }
            }
        }

        // A document type declaration, to its matching '>': the '<' and '>' inside it counted, its internal subset ([...]),
        // its comments and processing instructions (whatever quotes they hold) and its quoted texts passed over, nothing in
        // it read.
        bool skipDocumentType()
        {
            document.notes.documentType = true;
            p += 2; // "<!"
            auto depth = 1, subset = 0;

            while (depth > 0)
            {
                const auto c = current();

                if (c == '\0')
                    return fail (Problem::unclosed);

                if (startsWith ("<!--"))
                {
                    p += 4;

                    if (! skipPast ("-->"))
                        return false;

                    continue;
                }

                if (startsWith ("<?"))
                {
                    p += 2;

                    if (! skipPast ("?>"))
                        return false;

                    continue;
                }

                if (c == '"' || c == '\'')
                {
                    for (++p; current() != c; ++p)
                        if (current() == '\0')
                            return fail (Problem::unclosed);
                }
                else if (c == '[')
                    ++subset;
                else if (c == ']')
                    subset = std::max (0, subset - 1);
                else if (c == '<')
                    ++depth;
                else if (c == '>' && (--depth > 0 || subset > 0))
                    depth = std::max (depth, 1);

                ++p;
            }

            return true;
        }

        bool skipProlog()
        {
            for (;;)
            {
                skipSpaces();

                if (current() == '\0')
                    return fail (Problem::noElement);

                if (current() != '<')
                    return fail (Problem::malformedTag);

                // Cut short where only the start of "<?", "<!--" or "<!DOCTYPE" is left.
                if (const std::string_view left (s + p, std::min (n - p, (std::size_t) 9));
                    left.size() < 9 && (std::string_view ("<!DOCTYPE").starts_with (left) || std::string_view ("<!--").starts_with (left)))
                    return fail (Problem::unclosed);

                if (startsWith ("<?"))
                {
                    if (! skipPast ("?>"))
                        return false;
                }
                else if (startsWith ("<!--"))
                {
                    p += 4;

                    if (! skipPast ("-->"))
                        return false;
                }
                else if (startsWith ("<!DOCTYPE"))
                {
                    if (! skipDocumentType())
                        return false;
                }
                else if (isNameCharacter (at (p + 1)))
                {
                    return true;
                }
                else
                {
                    return fail (Problem::malformedTag);
                }
            }
        }

        std::string_view readName()
        {
            const auto start = p;

            while (isNameCharacter (current()))
                ++p;

            return { s + start, p - start };
        }

        // An entity or a character reference at '&', checked and passed over. A reference of any count of digits (leading
        // zeros as many as it has); one to what is no character is read as U+FFFD (Held.h), and noted.
        bool skipEntity()
        {
            ++p; // '&'

            if (current() == '#')
            {
                ++p;
                const auto hex = current() == 'x' || current() == 'X';

                if (hex)
                    ++p;

                const auto start = p;

                while (hex ? juce::CharacterFunctions::getHexDigitValue ((juce::juce_wchar) (unsigned char) current()) >= 0
                           : (current() >= '0' && current() <= '9'))
                    ++p;

                if (current() == '\0')
                    return fail (Problem::unclosed);

                if (p == start || current() != ';')
                    return fail (Problem::badCharacterReference);

                if (! xml::isCharacterReference (std::string_view (s + start, p - start), hex))
                    document.notes.replacedBytes = true;

                ++p;
                return true;
            }

            const auto name = readName();

            if (current() != ';' || ! (name == "amp" || name == "lt" || name == "gt" || name == "quot" || name == "apos"))
                return fail (current() == '\0' ? Problem::unclosed : Problem::unknownEntity);

            ++p;
            return true;
        }

        bool isNamedTwice (std::uint32_t element, NameID name, std::string_view nameText)
        {
            const auto& node = document.node (element);
            const auto* attributes = document.getAttributes (element);

            if (node.numAttributes < 16)
            {
                for (std::uint32_t i = 0; i < node.numAttributes; ++i)
                    if (name != unknownName ? attributes[i].name == name : attributes[i].nameText == nameText)
                        return true;

                return false;
            }

            if (node.numAttributes == 16) // the names so far, once an element has many
            {
                seenNames.clear();

                for (std::uint32_t i = 0; i < node.numAttributes; ++i)
                    seenNames.insert (attributes[i].nameText);
            }

            return ! seenNames.insert (nameText).second;
        }

        // A start tag at '<', its element added, open unless it ends with "/>".
        bool readStartTag()
        {
            ++p; // '<'
            const auto name = readName();

            if (name.empty())
                return fail (Problem::malformedTag);

            if ((int) open.size() + 1 > limits.mostDepth)
                return fail (Problem::tooDeep);

            const auto element = document.addElement (open.empty() ? Node::none : open.back(), names.find (name), name);
            auto numNames = 0u; // as written, twice included

            for (;;)
            {
                skipSpaces();
                const auto c = current();

                if (c == '/')
                {
                    if (at (p + 1) != '>')
                        return fail (at (p + 1) == '\0' ? Problem::unclosed : Problem::malformedTag);

                    p += 2;
                    return true;
                }

                if (c == '>')
                {
                    ++p;
                    open.push_back (element);
                    return true;
                }

                if (c == '\0')
                    return fail (Problem::unclosed);

                if (! isNameCharacter (c))
                    return fail (Problem::malformedTag);

                const auto attributeName = readName();
                skipSpaces();

                if (current() != '=')
                    return fail (current() == '\0' ? Problem::unclosed : Problem::malformedTag);

                ++p;
                skipSpaces();
                const auto quote = current();

                if (quote != '"' && quote != '\'')
                    return fail (quote == '\0' ? Problem::unclosed : Problem::malformedTag);

                const auto start = ++p;
                auto escaped = false;

                for (;;)
                {
                    const auto v = current();

                    if (v == '\0')
                        return fail (Problem::unclosed);

                    if (v == quote)
                        break;

                    if (v == '&')
                    {
                        escaped = true;

                        if (! skipEntity())
                            return false;
                    }
                    else
                    {
                        ++p;
                    }
                }

                const std::string_view value (s + start, p - start);
                ++p; // the closing quote

                if (++numNames > 0xffff)
                    return fail (Problem::tooManyAttributes);

                const auto id = names.find (attributeName);

                if (isNamedTwice (element, id, attributeName))
                    document.notes.attributeTwice = true; // the first holds
                else
                    document.addAttribute (element, id, attributeName, Held::ofText (value, escaped));
            }
        }

        // Text in the open element, to the next '<', its entities checked: kept as a piece of the element's text (Text::kept).
        bool readTextPiece()
        {
            const auto start = p;
            auto escaped = false;

            while (current() != '<' && current() != '\0')
            {
                if (current() == '&')
                {
                    escaped = true;

                    if (! skipEntity())
                        return false;
                }
                else
                {
                    ++p;
                }
            }

            document.addText (open.back(), Held::ofText ({ s + start, p - start }, escaped));
            return true;
        }

        // What follows in the open element: its end tag, a child, a comment, text.
        bool readContent()
        {
            const auto c = current();

            if (c == '\0')
                return fail (Problem::unclosed);

            if (keepText && c != '<')
                return readTextPiece();

            if (c == '&')
                return skipEntity();

            if (c != '<')
            {
                ++p;
                return true;
            }

            const auto next = at (p + 1);

            if (next == '/')
            {
                p += 2;
                const auto name = readName();
                skipSpaces();

                if (current() != '>')
                    return fail (current() == '\0' ? Problem::unclosed : Problem::malformedTag);

                if (name != document.node (open.back()).typeName)
                    return fail (Problem::mismatchedEnd);

                ++p;
                open.pop_back();
                return true;
            }

            if (startsWith ("<!--"))
            {
                p += 4;
                return skipPast ("-->");
            }

            if (startsWith ("<![CDATA["))
            {
                p += 9;
                const auto start = p;

                if (! skipPast ("]]>"))
                    return false;

                if (keepText)
                    document.addText (open.back(), Held::ofText ({ s + start, p - 3 - start }, false));

                return true;
            }

            if (next == '?')
                return skipPast ("?>");

            if (next == '\0')
                return fail (Problem::unclosed);

            if (! isNameCharacter (next))
                return fail (Problem::malformedTag);

            return readStartTag();
        }

        // After the root: white space, comments, processing instructions, and a NUL byte, which ends the text.
        void readAfterTheRoot()
        {
            for (;;)
            {
                skipSpaces();

                if (current() == '\0')
                    return;

                if (startsWith ("<!--"))
                {
                    p += 4;

                    if (! skipPast ("-->"))
                        return;
                }
                else if (startsWith ("<?"))
                {
                    if (! skipPast ("?>"))
                        return;
                }
                else
                {
                    fail (Problem::afterTheRoot);
                    return;
                }
            }
        }
    };

    Read readText (std::shared_ptr<const juce::MemoryBlock> bytes, const NameTable& names, Limits limits, Text textBetweenTags,
                   bool rootTagAlone)
    {
        Read result;

        if (bytes == nullptr || bytes->isEmpty())
        {
            result.problem = Problem::noElement;
            return result;
        }

        if (bytes->getSize() > limits.mostBytes)
        {
            result.problem = Problem::tooLarge;
            return result;
        }

        const auto* raw = static_cast<const std::uint8_t*> (bytes->getData());
        const auto size = bytes->getSize();
        std::size_t start = 0;

        if (size >= 2 && ((raw[0] == 0xff && raw[1] == 0xfe) || (raw[0] == 0xfe && raw[1] == 0xff)))
        {
            result.document.notes.fromUtf16 = true;
            bytes = fromUtf16 (raw, size, raw[0] == 0xff);

            if (bytes->getSize() > limits.mostBytes)
            {
                result.problem = Problem::tooLarge;
                return result;
            }
        }
        else if (size >= 3 && raw[0] == 0xef && raw[1] == 0xbb && raw[2] == 0xbf)
        {
            start = 3;
        }

        bytes = asUtf8 (std::move (bytes), start, result.document.notes.replacedBytes);

        // Each byte that isn't UTF-8 made three: the limit again, on the text as read.
        if (bytes->getSize() > limits.mostBytes)
        {
            result.problem = Problem::tooLarge;
            return result;
        }

        result.document.keepBytes (bytes);

        const auto* text = static_cast<const char*> (bytes->getData());
        Parser (text, bytes->getSize(), start, names, limits, textBetweenTags, result).parse (rootTagAlone);

        if (result.problem != Problem::none)
        {
            result.line = 1 + (int) std::count (text, text + std::min (result.at, bytes->getSize()), '\n');
            const auto notes = result.document.notes;
            result.document = Document();
            result.document.notes = notes;
        }

        return result;
    }
} // namespace

namespace
{
    std::atomic<int> documentsRead { 0 }, otherDocumentsRead { 0 }; // countDocumentsRead(), countOtherDocumentsRead()
} // namespace

namespace
{
    // What couldn't be had to read a text with, at the reader's edge, the one place it is caught: a refusal like the others.
    Read refusedForMemory()
    {
        Read refused;
        refused.problem = Problem::tooLargeHere;
        return refused;
    }
} // namespace

Read read (std::shared_ptr<const juce::MemoryBlock> bytes, const NameTable& names, Limits limits, Text textBetweenTags)
{
    ++documentsRead;

    try
    {
        return readText (std::move (bytes), names, limits, textBetweenTags, false);
    }
    catch (const std::bad_alloc&)
    {
        return refusedForMemory();
    }
}

Read readOther (std::shared_ptr<const juce::MemoryBlock> bytes, const NameTable& names, Limits limits, Text textBetweenTags)
{
    ++otherDocumentsRead;

    try
    {
        return readText (std::move (bytes), names, limits, textBetweenTags, false);
    }
    catch (const std::bad_alloc&)
    {
        return refusedForMemory();
    }
}

int countDocumentsRead()
{
    return documentsRead.load();
}

int countOtherDocumentsRead()
{
    return otherDocumentsRead.load();
}

Read readRootTag (std::shared_ptr<const juce::MemoryBlock> bytes, const NameTable& names)
{
    try
    {
        return readText (std::move (bytes), names, {}, Text::skipped, true);
    }
    catch (const std::bad_alloc&)
    {
        return refusedForMemory();
    }
}

juce::String Read::describe() const
{
    const auto what = [this]() -> juce::String
    {
        switch (problem)
        {
            case Problem::none:
                return "nothing wrong";
            case Problem::tooLarge:
                return "the file is larger than a song's file can be (2 GB)";
            case Problem::tooLargeHere:
                return "there isn't the memory to read the file on this computer now: close other programs and open it again";
            case Problem::tooDeep:
                return "its elements are nested more than 256 deep, which no song is";
            case Problem::tooManyAttributes:
                return "an element has more than 65,535 attributes, which no song's has";
            case Problem::noElement:
                return "it holds no XML element: it isn't a song's file";
            case Problem::malformedTag:
                return "a tag isn't written as XML writes one (a value without its quotes, a space after '<', a name missing)";
            case Problem::unclosed:
                return "the file ends before what it began is closed: it was cut short. Open a backup, an autosave or a version "
                       "from its History";
            case Problem::mismatchedEnd:
                return "an end tag closes another element than the one open";
            case Problem::unknownEntity:
                return "an entity other than &amp;, &lt;, &gt;, &quot; and &apos;, which XML doesn't define";
            case Problem::badCharacterReference:
                return "a character reference (&#...;) without its digits or its ';'";
            case Problem::afterTheRoot:
                return "something follows the song's element: two files may have been joined";
        }

        return {};
    }();

    return line > 0 ? "line " + juce::String (line) + ": " + what : what;
}
} // namespace phazite::xml
