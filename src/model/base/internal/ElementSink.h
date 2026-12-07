// SPDX-License-Identifier: AGPL-3.0-or-later
// Where the song's writers write the file's form, an element at a time (ElementSink): begin an element (in the one begun last
// and not ended; the first is the root), set its properties, end it. Each writer is written once against a sink, a template
// instantiated for each: the text of a project file (TextSink, docs/project-format.md section 2), a juce::ValueTree (TreeSink:
// the versions' working form, the tests'), and a Document (DocumentSink: a tree read as a file is, by the loader:
// model/project/internal/SongLoader.h). So the text a song writes and the tree it writes can't drift apart. Any thread.
#pragma once

#include "model/base/internal/ElementView.h"
#include "model/base/internal/Held.h"
#include "model/base/internal/SchemaDescription.h"
#include "model/base/internal/XmlReader.h"

#include <juce_data_structures/juce_data_structures.h>

#include <concepts>
#include <cstdint>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

namespace phazite
{
// A whole number a writer sets (an int, an ID as std::int64_t or juce::int64), never a switch.
template <typename T>
concept WholeNumber = std::integral<T> && ! std::same_as<T, bool>;

// A whole number as a juce::var holds it: an int where it is one, else an int64 (an ID).
template <WholeNumber Int>
juce::var toWholeVar (Int value)
{
    if constexpr (sizeof (Int) < sizeof (std::int64_t) && std::is_signed_v<Int>)
        return juce::var ((int) value);
    else
        return juce::var ((juce::int64) value);
}

template <typename Sink>
concept ElementSink = requires (Sink& sink, const schema::Element& type, const schema::Name& name, std::string_view text,
                                const juce::String& string, const juce::var& var, const Held& held) {
    sink.begin (type);
    sink.begin (text); // by its text: an element Phazite doesn't describe, copied from a view
    sink.set (name, true);
    sink.set (name, 1);
    sink.set (name, (std::int64_t) 1);
    sink.set (name, 1.0f);
    sink.set (name, 1.0);
    sink.set (name, string);
    sink.set (name, var);
    sink.set (text, var);  // by its text: a VALUES' parameter, a family's name
    sink.set (text, held); // a view's value, as it holds it
    sink.end();
};

//==============================================================================
// The text of a project file: an XML declaration, then each element on a line of its own, indented two spaces a level; its
// properties sorted by their names (their bytes), each on a line of its own, the first beside the element's type and the
// others under it; lines ending in a line feed. Each value written as writeValue() writes one of its C++ type
// (model/base/internal/SongText.h: a float's value in its fewest digits, a double's in 15, a whole number's digits, a switch
// as 1 or 0, text escaped).
class TextSink
{
public:
    explicit TextSink (juce::OutputStream&);
    ~TextSink();
    TextSink (const TextSink&) = delete;
    TextSink& operator= (const TextSink&) = delete;

    void begin (const schema::Element& type) { begin (textOf (type)); }
    void begin (const juce::Identifier& type) { begin (textOf (type)); }
    void begin (std::string_view type);

    void set (const schema::Name& name, bool value) { setSwitch (textOf (name), value); }
    template <WholeNumber Int>
    void set (const schema::Name& name, Int value)
    {
        setWhole (textOf (name), (std::int64_t) value);
    }
    void set (const schema::Name& name, const char* value) { setText (textOf (name), value); }
    void set (const schema::Name& name, float value) { setNumber (textOf (name), (double) value); }
    void set (const schema::Name& name, double value) { setNumber (textOf (name), value); }
    void set (const schema::Name& name, const juce::String& value) { setText (textOf (name), value); }
    void set (const schema::Name& name, const juce::var& value) { set (textOf (name), value); }
    void set (const juce::Identifier& name, const juce::var& value) { set (textOf (name), value); }
    void set (std::string_view name, const juce::var& value);
    void set (std::string_view name, const Held& value);

    void end();

private:
    juce::OutputStream& out;

    struct Open
    {
        std::string_view type {};
        int indent = 0;
        bool tagWritten = false;
    };

    struct Pending
    {
        std::string_view name {};
        size_t start = 0, length = 0; // in values
    };

    std::vector<Open> open;
    std::vector<Pending> pending;
    std::vector<size_t> order;
    juce::MemoryOutputStream values; // the pending properties' values, escaped

    static std::string_view textOf (const juce::Identifier&) noexcept;
    void setSwitch (std::string_view name, bool);
    void setWhole (std::string_view name, std::int64_t);
    void setNumber (std::string_view name, double);
    void setText (std::string_view name, const juce::String&);
    void add (std::string_view name, size_t start);
    void writeStartTag (bool withChildren);
};

//==============================================================================
// How many trees a TreeSink began since the program started (a new root, whole song or part), on any thread, and on the
// thread that asks: what the speed gates count of a save's path, whatever writes the tree (tests/PerformanceGateTests.cpp).
int countTreesMade();
int countTreesMadeOnThisThread();

// A juce::ValueTree: each element a ValueTree of its type, each value a juce::var of its C++ type (a float as the double it
// is). A new one (take()), or into one given: its properties set, its elements appended after those it holds.
class TreeSink
{
public:
    TreeSink() = default;
    explicit TreeSink (juce::ValueTree into)
        : root (into),
          open { into }
    {
    }

    void begin (const schema::Element& type) { begin (type.getName()); }
    void begin (const juce::Identifier& type);
    void begin (std::string_view type);

    void set (const schema::Name& name, bool value) { current().setProperty (name.getName(), value, nullptr); }
    template <WholeNumber Int>
    void set (const schema::Name& name, Int value)
    {
        current().setProperty (name.getName(), toWholeVar (value), nullptr);
    }
    void set (const schema::Name& name, const char* value) { set (name, juce::String (value)); }
    void set (const schema::Name& name, float value) { current().setProperty (name.getName(), (double) value, nullptr); }
    void set (const schema::Name& name, double value) { current().setProperty (name.getName(), value, nullptr); }
    void set (const schema::Name& name, const juce::String& value) { current().setProperty (name.getName(), value, nullptr); }
    void set (const schema::Name& name, const juce::var& value) { current().setProperty (name.getName(), value, nullptr); }
    void set (const juce::Identifier& name, const juce::var& value) { current().setProperty (name, value, nullptr); }
    void set (std::string_view name, const juce::var& value);
    void set (std::string_view name, const Held& value) { set (name, value.toVar()); }

    void end();

    // The root, once it has ended.
    juce::ValueTree take() { return std::exchange (root, {}); }

private:
    juce::ValueTree root;
    std::vector<juce::ValueTree> open;

    juce::ValueTree& current() noexcept { return open.back(); }
};

//==============================================================================
// One element's own properties as a list, each name with its value as a TreeSink sets it (a float as the double it is, a
// whole number an int or an int64), in the order they were set (a name set again keeps its place), and nothing of the
// elements begun in it: what compares an element's properties as its file would hold them without a tree made (the
// versions' differences: model/versions/SongDiff.cpp). Its writer writes into the element begun last, as into any sink.
class PropertySink
{
public:
    using Properties = std::vector<std::pair<juce::Identifier, juce::var>>;

    void begin (const schema::Element&) { ++depth; }
    void begin (const juce::Identifier&) { ++depth; }
    void begin (std::string_view) { ++depth; }

    void set (const schema::Name& name, bool value) { add (name.getName(), value); }
    template <WholeNumber Int>
    void set (const schema::Name& name, Int value)
    {
        add (name.getName(), toWholeVar (value));
    }
    void set (const schema::Name& name, const char* value) { add (name.getName(), juce::String (value)); }
    void set (const schema::Name& name, float value) { add (name.getName(), (double) value); }
    void set (const schema::Name& name, double value) { add (name.getName(), value); }
    void set (const schema::Name& name, const juce::String& value) { add (name.getName(), value); }
    void set (const schema::Name& name, const juce::var& value) { add (name.getName(), value); }
    void set (const juce::Identifier& name, const juce::var& value) { add (name, value); }
    void set (std::string_view name, const juce::var& value);
    void set (std::string_view name, const Held& value) { set (name, value.toVar()); }

    void end() { --depth; }

    const Properties& get() const noexcept { return properties; }

private:
    Properties properties;
    int depth = 0;

    void add (const juce::Identifier& name, juce::var value);
};

//==============================================================================
// Every element written, in the order they were begun, each with its type, its depth (1 for one begun in none) and its own
// properties as a PropertySink lists them; the properties set before any element was begun in a first entry of no type at
// depth 0. What compares a part of a state, an item or an entry, as its file would hold it, element by element, without a
// tree made (the versions' differences: model/versions/SongDiff.cpp).
class ElementListSink
{
public:
    struct Element
    {
        juce::Identifier type {};
        int depth = 0;
        PropertySink::Properties properties {};
    };

    ElementListSink();

    void begin (const schema::Element& type) { begin (type.getName()); }
    void begin (const juce::Identifier& type);
    void begin (std::string_view type);

    void set (const schema::Name& name, bool value) { add (name.getName(), value); }
    template <WholeNumber Int>
    void set (const schema::Name& name, Int value)
    {
        add (name.getName(), toWholeVar (value));
    }
    void set (const schema::Name& name, const char* value) { add (name.getName(), juce::String (value)); }
    void set (const schema::Name& name, float value) { add (name.getName(), (double) value); }
    void set (const schema::Name& name, double value) { add (name.getName(), value); }
    void set (const schema::Name& name, const juce::String& value) { add (name.getName(), value); }
    void set (const schema::Name& name, const juce::var& value) { add (name.getName(), value); }
    void set (const juce::Identifier& name, const juce::var& value) { add (name, value); }
    void set (std::string_view name, const juce::var& value);
    void set (std::string_view name, const Held& value) { set (name, value.toVar()); }

    void end() { open.pop_back(); }

    const std::vector<Element>& get() const noexcept { return elements; }

private:
    std::vector<Element> elements;
    std::vector<size_t> open; // the elements begun and not ended, the first entry's place first

    void add (const juce::Identifier& name, juce::var value);
};

//==============================================================================
// A sink defined above the song's writers (the versions' cutter, which cuts a song into its pieces as it is written:
// model/versions/SongPieces.cpp), through virtual functions: the writers are instantiated once for it, as for each sink here.
// Each value comes as TextSink takes it (a switch, a whole number, a number, a text, or a var or a view's value as they
// are), in the order the writers set it. And what the song's writer offers such a sink before it
// writes a part itself: a clip whole, by its value and its notes, which the sink may write itself from what it kept of the
// same values (true) or leave to the writer (false, as a sink that keeps nothing does). WholeState.h: writeSongInto().
struct ClipValue;
struct ClipNotes;

class VirtualSink
{
public:
    virtual ~VirtualSink() = default;

    void begin (const schema::Element& type) { beginElement (textOf (type)); }
    void begin (const juce::Identifier& type) { beginElement (textOf (type)); }
    void begin (std::string_view type) { beginElement (type); }

    void set (const schema::Name& name, bool value) { setSwitch (textOf (name), value); }
    template <WholeNumber Int>
    void set (const schema::Name& name, Int value)
    {
        setWhole (textOf (name), (std::int64_t) value);
    }
    void set (const schema::Name& name, const char* value) { setText (textOf (name), juce::String (value)); }
    void set (const schema::Name& name, float value) { setNumber (textOf (name), (double) value); }
    void set (const schema::Name& name, double value) { setNumber (textOf (name), value); }
    void set (const schema::Name& name, const juce::String& value) { setText (textOf (name), value); }
    void set (const schema::Name& name, const juce::var& value) { setVar (textOf (name), value); }
    void set (const juce::Identifier& name, const juce::var& value) { setVar (textOf (name), value); }
    void set (std::string_view name, const juce::var& value) { setVar (name, value); }
    void set (std::string_view name, const Held& value) { setHeld (name, value); }

    void end() { endElement(); }

    virtual bool writeKeptClip (const ClipValue&, const ClipNotes*) { return false; }

protected:
    static std::string_view textOf (const juce::Identifier&) noexcept;

    virtual void beginElement (std::string_view type) = 0;
    virtual void setSwitch (std::string_view name, bool) = 0;
    virtual void setWhole (std::string_view name, std::int64_t) = 0;
    virtual void setNumber (std::string_view name, double) = 0;
    virtual void setText (std::string_view name, const juce::String&) = 0;
    virtual void setVar (std::string_view name, const juce::var&) = 0;
    virtual void setHeld (std::string_view name, const Held&) = 0;
    virtual void endElement() = 0;
};

//==============================================================================
// A Document: each element added where it goes, each value as a Document holds it (a text kept by it, a switch, a whole
// number, a number).
class DocumentSink
{
public:
    DocumentSink() = default;

    void begin (const schema::Element& type);
    void begin (const juce::Identifier& type);
    void begin (std::string_view type);

    void set (const schema::Name& name, bool value) { add (name, Held (value)); }
    template <WholeNumber Int>
    void set (const schema::Name& name, Int value)
    {
        if constexpr (sizeof (Int) < sizeof (std::int64_t) && std::is_signed_v<Int>)
            add (name, Held ((int) value));
        else
            add (name, Held ((std::int64_t) value));
    }
    void set (const schema::Name& name, const char* value) { set (name, juce::String (value)); }
    void set (const schema::Name& name, float value) { add (name, Held ((double) value)); }
    void set (const schema::Name& name, double value) { add (name, Held (value)); }
    void set (const schema::Name& name, const juce::String& value) { set (name, juce::var (value)); }
    void set (const schema::Name& name, const juce::var& value);
    void set (const juce::Identifier& name, const juce::var& value);
    void set (std::string_view name, const juce::var& value);
    void set (std::string_view name, const Held& value);

    void end() { open.pop_back(); }

    xml::Document take() { return std::move (document); }

private:
    xml::Document document;
    std::vector<std::uint32_t> open;

    void add (const schema::Name&, const Held&);
};

//==============================================================================
// An element and everything in it, from any view into any sink, as it is (elements and properties Phazite doesn't describe
// too): a tree's text, a tree as a Document, a Document as a tree, a Document's text for the numbering's stamp.
template <ElementView View, ElementSink Sink>
void copyElement (const View& element, Sink& into)
{
    into.begin (element.getTypeName());

    for (int i = 0; i < element.getNumProperties(); ++i)
        into.set (element.getPropertyNameText (i), element.getProperty (i));

    for (const auto child : element)
        copyElement (child, into);

    into.end();
}

// What a project file holds of an element (the declaration and the element: TextSink), from any view.
template <ElementView View>
void writeProjectText (juce::OutputStream& out, const View& element)
{
    TextSink sink (out);
    copyElement (element, sink);
}
} // namespace phazite
