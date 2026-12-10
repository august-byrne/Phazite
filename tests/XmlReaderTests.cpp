// SPDX-License-Identifier: AGPL-3.0-or-later
// Phazite's reader of XML (model/base/internal/XmlReader.h): what it reads of a song's text, what it takes from others' tools
// (its four leniencies), what it refuses and why, and the values it gives (Held.h) as juce::var gives them; and what XML from
// outside Phazite is kept from JUCE's reader (devices/core/OutsideXml.h), and a text's bytes as it holds them (Utf8.h).
#include "TestHelpers.h"
#include "devices/core/OutsideXml.h"
#include "model/base/Utf8.h"
#include "model/base/internal/ElementView.h"
#include "model/base/internal/Held.h"
#include "model/base/internal/Schema.h"
#include "model/base/internal/SongText.h"
#include "model/base/internal/XmlReader.h"

#include <cmath>
#include <iterator>
#include <limits>
#include <string>

namespace
{
namespace schema = phazite::schema;
namespace xml = phazite::xml;
using phazite::Held;
using phazite::NodeView;

xml::Read readText (const std::string& text, xml::Limits limits = {})
{
    return xml::read (std::make_shared<const juce::MemoryBlock> (text.data(), text.size()), schema::getNameTable(), limits);
}
} // namespace

TEST_CASE ("The reader reads a song's elements and attributes, each value as its text, its entities unescaped")
{
    const auto read = readText ("\xef\xbb\xbf<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<!-- a comment -->\n"
                                "<PHAZITE nextID=\"12\" notes=\"a &amp; b &lt;c&gt; &quot;d&quot; &apos;e&apos; &#65;&#x42;\">\n"
                                "  <TRACKS>text <![CDATA[ more ]]> skipped<TRACK id='5' name=\"Lead\"/></TRACKS>\n"
                                "  <UNKNOWN a=\"1\"><TRACK/></UNKNOWN>\n"
                                "</PHAZITE>\n");
    REQUIRE (read.problem == xml::Problem::none);
    const auto root = NodeView::root (read.document);
    CHECK (root.hasType (schema::PHAZITE));
    CHECK (root.isKnown());
    CHECK (root[schema::nextID].id() == 12);
    CHECK (root[schema::notes].text() == "a & b <c> \"d\" 'e' AB");
    CHECK (root.getNumChildren() == 2);

    const auto track = root.getChildWithName (schema::TRACKS).getChildWithName (schema::TRACK);
    CHECK (track[schema::trackID].id() == 5);
    CHECK (track[schema::trackName].equalsText ("Lead"));
    CHECK (track.getParent().hasType (schema::TRACKS));

    const auto unknown = *std::next (root.begin());
    CHECK (unknown.getTypeName() == "UNKNOWN");
    CHECK_FALSE (unknown.isKnown());
    CHECK (unknown.find ("a").text() == "1");
}

TEST_CASE ("The reader keeps the text between an element's tags where asked, its entities unescaped, and skips it otherwise")
{
    // As a DAWproject's metadata holds its comment (model/project/internal/DawProject.h): the element's own text and CDATA,
    // joined, without its children's or its comments'.
    const std::string text = "<MetaData>\n  <Comment>One &amp; &#x41;<!-- not this --> two<![CDATA[ <three> ]]></Comment>"
                             "<Title>A <b>bold</b> title</Title><Empty/></MetaData>";
    const auto bytes = std::make_shared<const juce::MemoryBlock> (text.data(), text.size());
    const auto kept = xml::read (bytes, schema::getNameTable(), {}, xml::Text::kept);
    REQUIRE (kept.problem == xml::Problem::none);

    const auto root = NodeView::root (kept.document);
    const auto comment = *root.begin();
    const auto title = *std::next (root.begin());
    const auto bold = *title.begin();
    CHECK (comment.getTypeName() == "Comment");
    CHECK (kept.document.getText (comment.getIndex()) == "One & A two <three> ");
    CHECK (kept.document.getText (title.getIndex()) == "A  title");
    CHECK (kept.document.getText (bold.getIndex()) == "bold");
    CHECK (kept.document.getText ((*std::next (root.begin(), 2)).getIndex()).isEmpty());
    CHECK (kept.document.getText (root.getIndex()).trim().isEmpty()); // white space between its children alone

    // Skipped: the same elements, no text.
    const auto skipped = xml::read (bytes, schema::getNameTable());
    REQUIRE (skipped.problem == xml::Problem::none);
    CHECK (skipped.document.getNumNodes() == kept.document.getNumNodes());
    CHECK (skipped.document.getText (comment.getIndex()).isEmpty());

    // Kept or not, an entity XML doesn't define in the text is refused, and a text cut short in it.
    for (const auto mode : { xml::Text::skipped, xml::Text::kept })
    {
        for (const std::string& damaged : { std::string ("<a>R&B</a>"), std::string ("<a>text") })
        {
            CAPTURE (damaged);
            CHECK (xml::read (std::make_shared<const juce::MemoryBlock> (damaged.data(), damaged.size()), schema::getNameTable(), {}, mode)
                       .problem
                   != xml::Problem::none);
        }
    }
}

TEST_CASE ("The reader takes what Phazite always opened: any name's characters, '<' and raw line ends in a value, NUL bytes after the root")
{
    const auto read = readText (std::string ("<PHAZITE><TRACKS><TRACK name=\"a<b\r\n\tc\" na\xc3\xa9me=\"1\"/></TRACKS></PHAZITE>\n")
                                + std::string ("\0\0\0", 3));
    REQUIRE (read.problem == xml::Problem::none);
    const auto track = NodeView::root (read.document).getChildWithName (schema::TRACKS).getChildWithName (schema::TRACK);
    CHECK (track[schema::trackName].text() == "a<b\r\n\tc");
    CHECK (track.getNumProperties() == 2);
}

TEST_CASE ("The reader keeps an attribute's first where it is given twice, and says so")
{
    const auto read = readText ("<PHAZITE nextID=\"3\" nextID=\"4\"/>");
    REQUIRE (read.problem == xml::Problem::none);
    CHECK (NodeView::root (read.document)[schema::nextID].id() == 3);
    CHECK (read.document.notes.attributeTwice);
}

TEST_CASE ("The reader refuses what isn't XML, each with why and where")
{
    const auto refuses = [] (const std::string& text, xml::Problem problem)
    {
        CAPTURE (text);
        const auto read = readText (text);
        CHECK (read.problem == problem);
        CHECK (read.document.isEmpty());
        CHECK (read.describe().isNotEmpty());
    };

    refuses ("", xml::Problem::noElement);
    refuses ("   ", xml::Problem::noElement);
    refuses ("<PHAZITE><TRACKS></TRACK></PHAZITE>", xml::Problem::mismatchedEnd);
    refuses ("<PHAZITE notes=\"&AMP;\"/>", xml::Problem::unknownEntity);
    refuses ("<PHAZITE notes=\"&foo;\"/>", xml::Problem::unknownEntity);
    refuses ("<!DOCTYPE x [<!ENTITY e \"v\">]><PHAZITE notes=\"&e;\"/>", xml::Problem::unknownEntity);
    refuses ("<PHAZITE notes=\"&#;\"/>", xml::Problem::badCharacterReference);
    refuses ("<PHAZITE/><PHAZITE/>", xml::Problem::afterTheRoot);
    refuses ("<PHAZITE/>text", xml::Problem::afterTheRoot);
    refuses ("<PHAZITE", xml::Problem::unclosed);
    refuses ("<PHAZITE notes=\"open", xml::Problem::unclosed);
    refuses ("<PHAZITE><!-- never ends", xml::Problem::unclosed);
    refuses ("<PHAZITE>", xml::Problem::unclosed);
    refuses ("<PHAZITE notes=open/>", xml::Problem::malformedTag);
    refuses ("<PHAZITE notes/>", xml::Problem::malformedTag);
    refuses ("text<PHAZITE/>", xml::Problem::malformedTag);
    refuses (std::string ("<PHAZITE notes=\"a\0b\"/>", 22), xml::Problem::unclosed);

    const auto read = readText ("<PHAZITE>\n<TRACKS>\n</TRACK>");
    CHECK (read.line == 3);
    CHECK (read.describe().startsWith ("line 3: "));
}

TEST_CASE ("The reader refuses each kind of text that isn't well-formed XML with its own reason, at its line")
{
    // Decision 1, extended: a text cut short (Phazite writes a file whole or not at all, and the History and the backups are
    // there for it), a malformed tag, an end tag of another element, an entity XML doesn't define, a character reference
    // without its digits or its ';', and something after the root: each refused, with what a person can act on.
    struct Case
    {
        std::string text;
        xml::Problem problem;
        int line;
        const char* reason;
    };

    const Case cases[] = {
        { "<PHAZITE>\n<TRACKS>\n", xml::Problem::unclosed, 3, "cut short" },
        { "<PHAZITE>\n<TRACKS>\n</TRACKS>\n</PHAZ", xml::Problem::unclosed, 4, "cut short" },
        { "<PHAZITE>\n<TRACKS/>\n</PHAZITE", xml::Problem::unclosed, 3, "cut short" },
        { "<", xml::Problem::unclosed, 1, "cut short" },
        { "<?xml version=\"1.0\"?>\n<!DOCTY", xml::Problem::unclosed, 2, "cut short" },
        { "<PHAZITE\n notes=open/>", xml::Problem::malformedTag, 2, "without its quotes" },
        { "<PHAZITE>\n< TRACKS/>\n</PHAZITE>", xml::Problem::malformedTag, 2, "a space after '<'" },
        { "<PHAZITE>\n</TRACKS>", xml::Problem::mismatchedEnd, 2, "closes another element" },
        { "<PHAZITE\nnotes=\"&AMP;\"/>", xml::Problem::unknownEntity, 2, "doesn't define" },
        { "<PHAZITE\nnotes=\"&#;\"/>", xml::Problem::badCharacterReference, 2, "without its digits or its ';'" },
        { "<PHAZITE notes=\"&#65\"/>", xml::Problem::badCharacterReference, 1, "without its digits or its ';'" },
        { "<PHAZITE/>\n<PHAZITE/>", xml::Problem::afterTheRoot, 2, "follows the song's element" },
        { "   ", xml::Problem::noElement, 1, "no XML element" },
    };

    for (const auto& each : cases)
    {
        CAPTURE (each.text);
        const auto read = readText (each.text);
        CHECK (read.problem == each.problem);
        CHECK (read.line == each.line);
        CHECK (read.describe().startsWith ("line " + juce::String (each.line) + ": "));
        CHECK (read.describe().contains (each.reason));
    }
}

TEST_CASE ("The reader takes well-formed XML JUCE's reader didn't: leading zeros in a reference, quotes in a document type's comments")
{
    {
        const auto read = readText ("<PHAZITE notes=\"&#x000000041;&#0000000000065;\"/>");
        REQUIRE (read.problem == xml::Problem::none);
        CHECK (NodeView::root (read.document)[schema::notes].text() == "AA");
        CHECK_FALSE (read.document.notes.replacedBytes);
    }

    for (const auto* text : { "<!DOCTYPE x [<!-- don't -->]><PHAZITE/>", "<!DOCTYPE x [<!-- say \"hello -->]><PHAZITE/>",
                              "<!DOCTYPE x [<?pi don't ?>]><PHAZITE/>", "<!DOCTYPE x [<?pi \"open ?>]><PHAZITE/>" })
    {
        CAPTURE (text);
        const auto read = readText (text);
        CHECK (read.problem == xml::Problem::none);
        CHECK (NodeView::root (read.document).hasType (schema::PHAZITE));
    }
}

TEST_CASE ("A character reference to what is no character reads as U+FFFD, as a byte that isn't UTF-8 does")
{
    const auto replacement = juce::String::charToString (0xfffd);

    for (const auto* reference : { "&#0;", "&#x0;", "&#xD800;", "&#57343;", "&#x110000;", "&#99999999999999;", "&#x00000000110000;" })
    {
        CAPTURE (reference);
        const auto read = readText (std::string ("<PHAZITE notes=\"a") + reference + "b\"/>");
        REQUIRE (read.problem == xml::Problem::none);
        CHECK (NodeView::root (read.document)[schema::notes].text() == "a" + replacement + "b");
        CHECK (read.document.notes.replacedBytes);
    }
}

TEST_CASE (
    "The reader is bounded in depth: an element at a 257th level is refused, with an end tag of its own or none, without a deep stack")
{
    // depth elements nested, the deepest closed by an end tag of its own or written "<A/>".
    const auto nested = [] (int depth, bool selfClosing)
    {
        std::string text;

        for (int i = 0; i < depth - 1; ++i)
            text += "<A>";

        text += selfClosing ? "<A/>" : "<A></A>";

        for (int i = 0; i < depth - 1; ++i)
            text += "</A>";

        return text;
    };

    for (const auto selfClosing : { false, true })
    {
        CAPTURE (selfClosing);
        CHECK (readText (nested (255, selfClosing)).problem == xml::Problem::none);
        CHECK (readText (nested (256, selfClosing)).problem == xml::Problem::none);
        CHECK (readText (nested (257, selfClosing)).problem == xml::Problem::tooDeep);
        CHECK (readText (nested (100000, selfClosing)).problem == xml::Problem::tooDeep);
    }
}

TEST_CASE ("The reader takes an element of 65,535 attributes and refuses one more, given twice or not")
{
    const auto withAttributes = [] (int count, bool sameName)
    {
        std::string text = "<PHAZITE";

        for (auto i = 0; i < count; ++i)
            text += " a" + (sameName ? std::string() : std::to_string (i)) + "=\"\"";

        return text + "/>";
    };

    for (const auto sameName : { false, true })
    {
        CAPTURE (sameName);
        const auto most = readText (withAttributes (65535, sameName));
        CHECK (most.problem == xml::Problem::none);
        CHECK (NodeView::root (most.document).getNumProperties() == (sameName ? 1 : 65535));

        const auto oneMore = readText (withAttributes (65536, sameName));
        CHECK (oneMore.problem == xml::Problem::tooManyAttributes);
        CHECK (oneMore.describe().contains ("more than 65,535 attributes"));
    }
}

TEST_CASE ("The reader's limit on size holds after the text is made UTF-8, and its default is the largest the reader's sizes can hold")
{
    CHECK (xml::Limits().mostBytes == xml::largestText);
    CHECK (xml::largestText == (std::size_t) std::numeric_limits<int>::max());

    // 70 bytes, 20 of them no UTF-8: 110 once each is U+FFFD.
    std::string text = "<PHAZITE notes=\"";
    text += std::string (20, '\xff');
    text += "\"/>";
    text += std::string (70 - text.size(), ' ');
    REQUIRE (text.size() == 70);

    CHECK (readText (text, { .mostBytes = 69 }).problem == xml::Problem::tooLarge);  // as it is
    CHECK (readText (text, { .mostBytes = 100 }).problem == xml::Problem::tooLarge); // once made UTF-8
    CHECK (readText (text, { .mostBytes = 110 }).problem == xml::Problem::none);

    // UTF-16 of twenty characters of three bytes in UTF-8 and two in UTF-16: 60 bytes, 69 made UTF-8, counted too.
    juce::MemoryOutputStream utf16;
    utf16.write ("\xff\xfe", 2); // its byte-order mark, little-endian

    for (
        const auto c : juce::String (juce::CharPointer_UTF8 (
            "<P n=\"\xe4\xb8\xad\xe4\xb8\xad\xe4\xb8\xad\xe4\xb8\xad\xe4\xb8\xad\xe4\xb8\xad\xe4\xb8\xad\xe4\xb8\xad\xe4\xb8\xad\xe4\xb8\xad\xe4\xb8\xad\xe4\xb8\xad\xe4\xb8\xad\xe4\xb8\xad\xe4\xb8\xad\xe4\xb8\xad\xe4\xb8\xad\xe4\xb8\xad\xe4\xb8\xad\xe4\xb8\xad\"/>")))
        utf16.writeShort ((short) c);

    const auto bytes = std::make_shared<const juce::MemoryBlock> (utf16.getMemoryBlock());
    REQUIRE (bytes->getSize() == 60);
    CHECK (xml::read (bytes, schema::getNameTable(), { .mostBytes = 65 }).problem == xml::Problem::tooLarge);
    CHECK (xml::read (bytes, schema::getNameTable(), { .mostBytes = 69 }).problem == xml::Problem::none);
}

TEST_CASE ("The reader replaces bytes that aren't UTF-8 by U+FFFD, and reads UTF-16 with its byte-order mark")
{
    {
        const auto read = readText ("<PHAZITE notes=\"a\xff"
                                    "b\xc0\xaf"
                                    "c\xed\xa0\x80"
                                    "d\xf0\x9f\x98\"/>");
        REQUIRE (read.problem == xml::Problem::none);
        CHECK (read.document.notes.replacedBytes);
        const auto notes = NodeView::root (read.document)[schema::notes].text();
        CHECK (notes.startsWith ("a"));
        CHECK (notes.containsChar ((juce::juce_wchar) 0xfffd));
        CHECK (juce::CharPointer_UTF8::isValidString (notes.toRawUTF8(), (int) notes.getNumBytesAsUTF8()));
    }

    for (const auto littleEndian : { true, false })
    {
        const auto text = juce::String::fromUTF8 ("<PHAZITE notes=\"\xe2\x99\xab\"/>");
        juce::MemoryOutputStream bytes;
        bytes.writeByte ((char) (littleEndian ? 0xff : 0xfe));
        bytes.writeByte ((char) (littleEndian ? 0xfe : 0xff));

        for (auto p = text.getCharPointer(); ! p.isEmpty();)
        {
            const auto c = (std::uint16_t) p.getAndAdvance();
            bytes.writeByte ((char) (littleEndian ? (c & 0xff) : (c >> 8)));
            bytes.writeByte ((char) (littleEndian ? (c >> 8) : (c & 0xff)));
        }

        const auto read = xml::read (std::make_shared<const juce::MemoryBlock> (bytes.getMemoryBlock()), schema::getNameTable());
        REQUIRE (read.problem == xml::Problem::none);
        CHECK (read.document.notes.fromUtf16);
        CHECK (NodeView::root (read.document)[schema::notes].text() == juce::String::fromUTF8 ("\xe2\x99\xab"));
    }
}

TEST_CASE ("A value read from text gives what juce::var gives of the same text")
{
    for (const std::string text : { "1",
                                    "0",
                                    "12",
                                    "-3",
                                    "12.5",
                                    " 7",
                                    "7abc",
                                    "-",
                                    "",
                                    "true",
                                    " YES ",
                                    "no",
                                    "1e3",
                                    "0x10",
                                    "1e999",
                                    "nan",
                                    "18446744073709551615",
                                    "99999999999999999999",
                                    "-9223372036854775808",
                                    "&#49;2" })
    {
        CAPTURE (text);
        const auto escaped = text.find ('&') != std::string::npos;
        const auto held = Held::ofText (text, escaped);
        std::string unescaped;
        phazite::xml::appendUnescaped (text, unescaped);
        const juce::var var (juce::String::fromUTF8 (unescaped.data(), (int) unescaped.size()));
        CHECK (held.isOn() == (bool) var);
        CHECK (held.whole() == (int) var);
        CHECK (held.wholeLarge() == (juce::int64) var);
        CHECK (held.id() == phazite::readID (var));
        CHECK (held.text() == var.toString());
        CHECK (held.number().has_value() == phazite::readValueNumber (var).has_value());

        if (const auto number = held.number(); number.has_value() && std::isfinite (*number))
            CHECK (juce::exactlyEqual (*number, *phazite::readValueNumber (var)));
    }
}

TEST_CASE ("XML from outside is refused where it holds a character reference left open, and read by JUCE's reader otherwise")
{
    // Known bug 266: JUCE's reader steps over the character that ends "&#x41" without looking at it, and where that is the
    // text's end it reads on past the text. What is read past isn't seen here (the Debug heap sees writes past an end, not
    // reads); the nightly's sanitizer saw it. So a text with any reference left open, cut by its end or by another
    // character, never reaches JUCE's reader.
    using phazite::devices::holdsOpenCharacterReference;
    using phazite::devices::parseOutsideXml;

    for (const auto* open : { "<A>&#x41", "<A>&#65", "<A>&#", "<A>&#x", "<A b=\"&#x41<B/>\"/>", "<A>&#x41<B/></A>", "<A>&#x;</A>",
                              "<A>&#;</A>", "<A>&#12a;</A>", "<A>&#xG;</A>", "<A>&#x41;&#x42</A>" })
    {
        CAPTURE (open);
        CHECK (holdsOpenCharacterReference (open));
        CHECK (parseOutsideXml (open) == nullptr);
    }

    const auto* closed = "<A b=\"&#x41;&#65;\">&#x42;&#X43;&#068;&amp;&lt;</A>";
    CHECK_FALSE (holdsOpenCharacterReference (closed));
    const auto read = parseOutsideXml (closed);
    REQUIRE (read != nullptr);
    CHECK (read->getStringAttribute ("b") == "AA");
    CHECK (read->getAllSubText() == "BCD&<");

    CHECK_FALSE (holdsOpenCharacterReference ("<A b=\"#x41\">&amp;#;</A>"));
    CHECK (parseOutsideXml ("<A/>") != nullptr);
    CHECK (parseOutsideXml ("not XML") == nullptr);
}

TEST_CASE ("XML from outside that declares a document type is refused, as JUCE's reader reads its entities' values again")
{
    // Known bug 266, the second way in: JUCE's reader reads an entity's value from the text's document type as a text of its
    // own (XmlDocument::expandExternalEntity()), with its references expanded, so "&#38;#x41" there, closed as written,
    // becomes "&#x41" at the end of a text of its own, which the reader reads past. No writer of what these readers read
    // (JUCE's XmlElement) writes a document type, so a text with one is refused whole, whatever its entities hold.
    using phazite::devices::holdsDocumentType;
    using phazite::devices::holdsOpenCharacterReference;
    using phazite::devices::parseOutsideXml;

    const auto* openInEntity = "<!DOCTYPE d [<!ENTITY a \"<e>&#38;#x41\">]><d>&a;</d>";
    CHECK_FALSE (holdsOpenCharacterReference (openInEntity)); // closed as written
    CHECK (holdsDocumentType (openInEntity));
    CHECK (parseOutsideXml (openInEntity) == nullptr);

    // One that JUCE's reader reads as it should is refused too: no text these readers get holds one.
    const auto* harmless = "<!DOCTYPE d [<!ENTITY a \"x\">]><d>&a;</d>";
    CHECK (parseOutsideXml (harmless) == nullptr);
    CHECK (parseOutsideXml ("<?xml version=\"1.0\"?>\n<!DOCTYPE d><d/>") == nullptr);
    CHECK (holdsDocumentType ("<!doctype d><d/>"));

    // The words alone, escaped as JUCE's writer escapes them, are no document type.
    const auto* text = "<d a=\"&lt;!DOCTYPE\">&lt;!DOCTYPE</d>";
    CHECK_FALSE (holdsDocumentType (text));
    REQUIRE (parseOutsideXml (text) != nullptr);
    CHECK (parseOutsideXml (text)->getAllSubText() == "<!DOCTYPE");
}

TEST_CASE ("A text's bytes are given as it holds them, UTF-8 or not")
{
    // Known bug 268: a juce::String made of bytes that aren't UTF-8 holds them as they are, and getNumBytesAsUTF8() counts
    // three for each byte, or start of a character cut short, that is no character: a read by that count reads past the
    // text. A byte that is none, and the first two of three.
    const std::string_view broken ("Lead\xff\xe2\x82");
    const juce::String text (juce::CharPointer_UTF8 (broken.data()), juce::CharPointer_UTF8 (broken.data() + broken.size()));
    REQUIRE (text.getNumBytesAsUTF8() > broken.size());

    CHECK (phazite::getBytes (text) == broken);
    CHECK (phazite::getBytes (juce::String ("Plain")) == "Plain");
    CHECK (phazite::getBytes (juce::String::fromUTF8 ("\xc2\xb0")) == "\xc2\xb0");
    CHECK (phazite::getBytes (juce::String()).empty());

    // A tree's text compared by its own bytes, not by more.
    CHECK (Held::ofVar (juce::var (text)).equalsText (broken));
    CHECK_FALSE (Held::ofVar (juce::var (text)).equalsText ("Lead"));
}
