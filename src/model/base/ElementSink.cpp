// SPDX-License-Identifier: AGPL-3.0-or-later
#include "internal/ElementSink.h"
#include "internal/SongText.h"

#include <algorithm>
#include <atomic>
#include <charconv>
#include <cstring>

namespace phazite
{
namespace
{
    void writeSpaces (juce::OutputStream& out, int count)
    {
        for (int i = 0; i < count; ++i)
            out.writeByte (' ');
    }

    void writeBytes (juce::OutputStream& out, std::string_view text)
    {
        out.write (text.data(), text.size());
    }

    // A type's length in characters (its UTF-8's code points), as the continued properties are indented by it.
    int countCharacters (std::string_view text) noexcept
    {
        auto count = 0;

        for (const auto c : text)
            if (((unsigned char) c & 0xc0) != 0x80)
                ++count;

        return count;
    }
} // namespace

//==============================================================================
TextSink::TextSink (juce::OutputStream& stream)
    : out (stream)
{
    out << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n\n";
}

std::string_view TextSink::textOf (const juce::Identifier& name) noexcept
{
    const auto* text = name.getCharPointer().getAddress();
    return { text, std::strlen (text) };
}

void TextSink::begin (std::string_view type)
{
    if (! open.empty() && ! open.back().tagWritten)
        writeStartTag (true);

    open.push_back ({ type, open.empty() ? 0 : open.back().indent + 2, false });
}

TextSink::~TextSink()
{
    jassert (open.empty()); // every element begun was ended
}

void TextSink::add (std::string_view name, size_t start)
{
    // A property of the element begun last, before a child of it began, once.
    jassert (! open.empty() && ! open.back().tagWritten);
    jassert (std::none_of (pending.begin(), pending.end(), [name] (const Pending& each) { return each.name == name; }));
    pending.push_back ({ name, start, (size_t) values.getPosition() - start });
}

void TextSink::setSwitch (std::string_view name, bool value)
{
    const auto start = (size_t) values.getPosition();
    values.writeByte (value ? '1' : '0');
    add (name, start);
}

void TextSink::setWhole (std::string_view name, std::int64_t value)
{
    const auto start = (size_t) values.getPosition();
    NumberText text;
    writeBytes (values, { text.data(), (size_t) (std::to_chars (text.data(), text.data() + text.size(), value).ptr - text.data()) });
    add (name, start);
}

void TextSink::setNumber (std::string_view name, double value)
{
    const auto start = (size_t) values.getPosition();
    NumberText text;
    writeBytes (values, writeNumber (value, text));
    add (name, start);
}

void TextSink::setText (std::string_view name, const juce::String& value)
{
    const auto start = (size_t) values.getPosition();
    writeEscaped (values, value);
    add (name, start);
}

void TextSink::set (std::string_view name, const juce::var& value)
{
    if (value.isBool())
        setSwitch (name, (bool) value);
    else if (value.isInt() || value.isInt64())
        setWhole (name, (juce::int64) value);
    else if (value.isDouble())
        setNumber (name, (double) value);
    else
        setText (name, value.toString());
}

void TextSink::set (std::string_view name, const Held& value)
{
    if (value.isText())
        setText (name, value.text());
    else
        set (name, value.toVar());
}

void TextSink::writeStartTag (bool withChildren)
{
    auto& element = open.back();
    element.tagWritten = true;

    // The properties in the order of their names' bytes (juce::String::compare()'s order for UTF-8).
    order.resize (pending.size());

    for (size_t i = 0; i < order.size(); ++i)
        order[i] = i;

    std::sort (order.begin(), order.end(), [this] (size_t a, size_t b) { return pending[a].name < pending[b].name; });

    writeSpaces (out, element.indent);
    out << '<';
    writeBytes (out, element.type);
    const auto* data = static_cast<const char*> (values.getData());

    for (size_t i = 0; i < order.size(); ++i)
    {
        if (i == 0)
        {
            out << ' ';
        }
        else
        {
            out << '\n';
            writeSpaces (out, element.indent + 1 + countCharacters (element.type) + 1);
        }

        const auto& property = pending[order[i]];
        writeBytes (out, property.name);
        out << "=\"";
        writeBytes (out, { data + property.start, property.length });
        out << '"';
    }

    out << (withChildren ? ">\n" : "/>\n");
    pending.clear();
    values.reset();
}

void TextSink::end()
{
    if (! open.back().tagWritten)
    {
        writeStartTag (false);
    }
    else
    {
        writeSpaces (out, open.back().indent);
        out << "</";
        writeBytes (out, open.back().type);
        out << ">\n";
    }

    open.pop_back();
}

//==============================================================================
namespace
{
    std::atomic<int> treesMade { 0 };
    thread_local int treesMadeHere = 0;
} // namespace

int countTreesMade()
{
    return treesMade.load();
}

int countTreesMadeOnThisThread()
{
    return treesMadeHere;
}

void TreeSink::begin (const juce::Identifier& type)
{
    juce::ValueTree element (type);

    if (open.empty())
    {
        ++treesMade;
        ++treesMadeHere;
        root = element;
    }
    else
        open.back().appendChild (element, nullptr);

    open.push_back (element);
}

void TreeSink::begin (std::string_view type)
{
    begin (juce::Identifier (juce::String::fromUTF8 (type.data(), (int) type.size())));
}

void TreeSink::set (std::string_view name, const juce::var& value)
{
    current().setProperty (juce::Identifier (juce::String::fromUTF8 (name.data(), (int) name.size())), value, nullptr);
}

void TreeSink::end()
{
    open.pop_back();
}

//==============================================================================
void PropertySink::set (std::string_view name, const juce::var& value)
{
    if (depth == 0)
        add (juce::Identifier (juce::String::fromUTF8 (name.data(), (int) name.size())), value);
}

void PropertySink::add (const juce::Identifier& name, juce::var value)
{
    if (depth != 0)
        return;

    for (auto& [held, was] : properties)
    {
        if (held == name)
        {
            was = std::move (value);
            return;
        }
    }

    properties.emplace_back (name, std::move (value));
}

//==============================================================================
ElementListSink::ElementListSink()
    : elements (1),
      open { 0 }
{
}

void ElementListSink::begin (const juce::Identifier& type)
{
    elements.push_back ({ .type = type, .depth = (int) open.size(), .properties = {} });
    open.push_back (elements.size() - 1);
}

void ElementListSink::begin (std::string_view type)
{
    begin (juce::Identifier (juce::String::fromUTF8 (type.data(), (int) type.size())));
}

void ElementListSink::set (std::string_view name, const juce::var& value)
{
    add (juce::Identifier (juce::String::fromUTF8 (name.data(), (int) name.size())), value);
}

void ElementListSink::add (const juce::Identifier& name, juce::var value)
{
    auto& properties = elements[open.back()].properties;

    for (auto& [held, was] : properties)
    {
        if (held == name)
        {
            was = std::move (value);
            return;
        }
    }

    properties.emplace_back (name, std::move (value));
}

//==============================================================================
std::string_view VirtualSink::textOf (const juce::Identifier& name) noexcept
{
    const auto* text = name.getCharPointer().getAddress();
    return { text, std::strlen (text) };
}

//==============================================================================
void DocumentSink::begin (const schema::Element& type)
{
    const auto* text = type.getCharPointer().getAddress();
    open.push_back (document.addElement (open.empty() ? xml::Node::none : open.back(), type.getNameID(), { text, std::strlen (text) }));
}

void DocumentSink::begin (const juce::Identifier& type)
{
    const auto* text = type.getCharPointer().getAddress();
    begin (std::string_view (text, std::strlen (text)));
}

void DocumentSink::begin (std::string_view type)
{
    const auto id = schema::getNameTable().find (type);

    // A described name's text is the description's own; another's is kept by the Document, as what it is copied from may not
    // last as long.
    const auto& identifier = schema::getIdentifier (id);
    const auto text =
        id != xml::unknownName ? std::string_view (identifier.getCharPointer().getAddress()) : document.keep (std::string (type));
    open.push_back (document.addElement (open.empty() ? xml::Node::none : open.back(), id, text));
}

void DocumentSink::add (const schema::Name& name, const Held& value)
{
    const auto* text = name.getCharPointer().getAddress();
    document.addAttribute (open.back(), name.getNameID(), { text, std::strlen (text) }, value);
}

void DocumentSink::set (const schema::Name& name, const juce::var& value)
{
    add (name, toDocumentValue (document, value));
}

void DocumentSink::set (const juce::Identifier& name, const juce::var& value)
{
    const auto* text = name.getCharPointer().getAddress();
    set (std::string_view (text, std::strlen (text)), value);
}

void DocumentSink::set (std::string_view name, const juce::var& value)
{
    const auto id = schema::getNameTable().find (name);
    const auto& identifier = schema::getIdentifier (id);
    const auto text =
        id != xml::unknownName ? std::string_view (identifier.getCharPointer().getAddress()) : document.keep (std::string (name));
    document.addAttribute (open.back(), id, text, toDocumentValue (document, value));
}

void DocumentSink::set (std::string_view name, const Held& value)
{
    if (value.isText())
        set (name, juce::var (value.text()));
    else
        set (name, value.toVar());
}
} // namespace phazite
