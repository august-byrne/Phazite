// SPDX-License-Identifier: AGPL-3.0-or-later
// An element of the song's file's form, read through a view, the same whatever holds it: a Document's element (NodeView, over
// what Phazite's reader read: XmlReader.h), or a juce::ValueTree's (TreeView: the versions' working form, the tests'). Each
// area's reader is written once against a view (ElementView, a template instantiated for both), so that a song read from its
// file and one read from a tree are read by the same rules. NodeRef is a Document's element the loader's passes change
// (model/project/internal/SongLoader.h). Any thread; a view is valid as long as what it views, unchanged but by its NodeRef.
#pragma once

#include "model/base/internal/Held.h"
#include "model/base/internal/SchemaDescription.h"
#include "model/base/internal/XmlReader.h"

#include <juce_data_structures/juce_data_structures.h>

#include <concepts>
#include <cstdint>
#include <cstring>
#include <iterator>
#include <memory>
#include <string_view>

namespace phazite
{
namespace schema
{
    // Whether Phazite describes an element type of that number (Schema.h: isKnownType()).
    bool isKnownType (xml::NameID) noexcept;
} // namespace schema

// What every view gives: its type, its properties by their described names, by their texts and by their places, its parent,
// and its children in order, each a view of the same kind.
template <typename View>
concept ElementView = requires (const View view, const schema::Element& type, const schema::Name& name, const juce::Identifier& id,
                                std::string_view text, int i) {
    { view.isValid() } -> std::same_as<bool>;
    { view.hasType (type) } -> std::same_as<bool>;
    { view.getType() } -> std::same_as<juce::Identifier>;
    { view.getTypeName() } -> std::same_as<std::string_view>;
    { view.isKnown() } -> std::same_as<bool>;
    { view[name] } -> std::same_as<Held>;
    { view[id] } -> std::same_as<Held>;
    { view.find (text) } -> std::same_as<Held>;
    { view.hasProperty (name) } -> std::same_as<bool>;
    { view.hasProperty (id) } -> std::same_as<bool>;
    { view.getNumProperties() } -> std::same_as<int>;
    { view.getPropertyNameText (i) } -> std::same_as<std::string_view>;
    { view.getPropertyNameID (i) } -> std::same_as<xml::NameID>;
    { view.getPropertyName (i) } -> std::same_as<juce::Identifier>;
    { view.getProperty (i) } -> std::same_as<Held>;
    { view.getParent() } -> std::same_as<View>;
    { view.getChildWithName (type) } -> std::same_as<View>;
    { view.getNumChildren() } -> std::same_as<int>;
    { view.hasChildren() } -> std::same_as<bool>;
    { *view.begin() } -> std::same_as<View>;
    view.end();
};

//==============================================================================
// A Document's element, and what the loader's passes changed of it: a reference into the Document, which outlives it.
class NodeView
{
public:
    NodeView() noexcept = default;
    NodeView (const xml::Document& d, std::uint32_t i) noexcept
        : document (&d),
          index (i)
    {
    }

    // The Document's root.
    static NodeView root (const xml::Document& d) noexcept { return { d, d.getRoot() }; }

    bool isValid() const noexcept { return document != nullptr && index != xml::Node::none; }
    bool hasType (const schema::Element& type) const noexcept { return isValid() && node().type == type.getNameID(); }
    bool hasType (const juce::Identifier& type) const noexcept;
    juce::Identifier getType() const;
    xml::NameID getTypeID() const noexcept { return isValid() ? node().type : xml::unknownName; }
    std::string_view getTypeName() const noexcept { return isValid() ? node().typeName : std::string_view(); }
    bool isKnown() const noexcept { return isValid() && schema::isKnownType (node().type) && (node().flags & xml::Node::keptOut) == 0; }
    bool isKeptOut() const noexcept { return isValid() && (node().flags & xml::Node::keptOut) != 0; }

    Held operator[] (const schema::Name& name) const noexcept { return get (name.getNameID(), {}); }
    Held operator[] (const juce::Identifier& name) const;
    Held find (std::string_view text) const noexcept;
    bool hasProperty (const schema::Name& name) const noexcept { return findPlace (name.getNameID(), {}) >= 0; }
    bool hasProperty (const juce::Identifier& name) const;

    int getNumProperties() const noexcept { return isValid() ? (int) node().numAttributes : 0; }
    std::string_view getPropertyNameText (int i) const noexcept { return attributes()[i].nameText; }
    xml::NameID getPropertyNameID (int i) const noexcept { return attributes()[i].name; }
    juce::Identifier getPropertyName (int i) const;
    Held getProperty (int i) const noexcept { return attributes()[i].value; }

    // The place of a property among the element's, by its number (or its text, for one without), or -1.
    int findPlace (xml::NameID name, std::string_view text) const noexcept;

    NodeView getParent() const noexcept { return isValid() ? NodeView (*document, node().parent) : NodeView(); }
    NodeView getChildWithName (const schema::Element&) const noexcept;
    int getNumChildren() const noexcept;
    bool hasChildren() const noexcept { return begin() != end(); }

    class Iterator
    {
    public:
        using iterator_category = std::forward_iterator_tag;
        using value_type = NodeView;
        using difference_type = std::ptrdiff_t;
        using pointer = void;
        using reference = NodeView;

        Iterator() noexcept = default;
        Iterator (const xml::Document* d, std::uint32_t i) noexcept
            : document (d),
              index (skipTakenOut (d, i))
        {
        }

        NodeView operator*() const noexcept { return { *document, index }; }
        Iterator& operator++() noexcept
        {
            index = skipTakenOut (document, document->node (index).nextSibling);
            return *this;
        }
        Iterator operator++ (int) noexcept
        {
            auto was = *this;
            ++*this;
            return was;
        }
        bool operator== (const Iterator& other) const noexcept { return index == other.index; }
        bool operator!= (const Iterator& other) const noexcept { return index != other.index; }

    private:
        const xml::Document* document = nullptr;
        std::uint32_t index = xml::Node::none;

        static std::uint32_t skipTakenOut (const xml::Document* d, std::uint32_t i) noexcept
        {
            while (i != xml::Node::none && d->node (i).isTakenOut())
                i = d->node (i).nextSibling;

            return i;
        }
    };

    Iterator begin() const noexcept { return isValid() ? Iterator (document, node().firstChild) : Iterator(); }
    Iterator end() const noexcept { return {}; }

    const xml::Document* getDocument() const noexcept { return document; }
    std::uint32_t getIndex() const noexcept { return index; }

protected:
    const xml::Document* document = nullptr;
    std::uint32_t index = xml::Node::none;

    const xml::Node& node() const noexcept { return document->node (index); }
    const xml::Attribute* attributes() const noexcept { return document->getAttributes (index); }

    Held get (xml::NameID name, std::string_view text) const noexcept
    {
        const auto place = findPlace (name, text);
        return place >= 0 ? attributes()[place].value : Held();
    }
};

//==============================================================================
// A juce::ValueTree's element: a reference to the tree, which outlives it.
class TreeView
{
public:
    TreeView() noexcept = default;
    explicit TreeView (const juce::ValueTree& t) noexcept
        : tree (t)
    {
    }

    bool isValid() const noexcept { return tree.isValid(); }
    bool hasType (const schema::Element& type) const noexcept { return tree.hasType (type); }
    bool hasType (const juce::Identifier& type) const noexcept { return tree.hasType (type); }
    juce::Identifier getType() const noexcept { return tree.getType(); }
    std::string_view getTypeName() const noexcept { return textOf (tree.getType()); }
    bool isKnown() const;

    Held operator[] (const schema::Name& name) const noexcept { return Held::ofVar (tree[name.getName()]); }
    Held operator[] (const juce::Identifier& name) const noexcept { return Held::ofVar (tree[name]); }
    Held find (std::string_view text) const;
    bool hasProperty (const schema::Name& name) const noexcept { return tree.hasProperty (name.getName()); }
    bool hasProperty (const juce::Identifier& name) const noexcept { return tree.hasProperty (name); }

    int getNumProperties() const noexcept { return tree.getNumProperties(); }
    std::string_view getPropertyNameText (int i) const noexcept { return textOf (tree.getPropertyName (i)); }
    xml::NameID getPropertyNameID (int i) const noexcept { return schema::findNameID (tree.getPropertyName (i)); }
    juce::Identifier getPropertyName (int i) const noexcept { return tree.getPropertyName (i); }
    Held getProperty (int i) const noexcept { return Held::ofVar (tree[tree.getPropertyName (i)]); }

    TreeView getParent() const noexcept { return TreeView (tree.getParent()); }
    TreeView getChildWithName (const schema::Element& type) const noexcept { return TreeView (tree.getChildWithName (type)); }
    int getNumChildren() const noexcept { return tree.getNumChildren(); }
    bool hasChildren() const noexcept { return tree.getNumChildren() > 0; }

    class Iterator
    {
    public:
        using iterator_category = std::forward_iterator_tag;
        using value_type = TreeView;
        using difference_type = std::ptrdiff_t;
        using pointer = void;
        using reference = TreeView;

        Iterator() noexcept = default;
        Iterator (const juce::ValueTree& t, int i) noexcept
            : tree (&t),
              index (i)
        {
        }

        TreeView operator*() const noexcept { return TreeView (tree->getChild (index)); }
        Iterator& operator++() noexcept
        {
            ++index;
            return *this;
        }
        Iterator operator++ (int) noexcept
        {
            auto was = *this;
            ++index;
            return was;
        }
        bool operator== (const Iterator& other) const noexcept { return index == other.index; }
        bool operator!= (const Iterator& other) const noexcept { return index != other.index; }

    private:
        const juce::ValueTree* tree = nullptr;
        int index = 0;
    };

    Iterator begin() const noexcept { return { tree, 0 }; }
    Iterator end() const noexcept { return { tree, tree.getNumChildren() }; }

    const juce::ValueTree& getTree() const noexcept { return tree; }

private:
    juce::ValueTree tree;

    static std::string_view textOf (const juce::Identifier& name) noexcept
    {
        const auto* text = name.getCharPointer().getAddress();
        return text != nullptr ? std::string_view (text, std::strlen (text)) : std::string_view();
    }
};

//==============================================================================
// An element of the song's file's form and everything in it, held by Phazite itself and changed in place: what the versions
// merge three songs in and a merge's clash keeps (model/versions/internal/SongMerge.h), each written from its state by the
// song's writers (ElementTree.h: writeElementTree()) and the merged one read back into a state by the song's readers
// (readElementTree()). It behaves as a tree of the file's form is expected to where the code leans on it: a handle that several
// hold (two handles of one element are equal), an element added to one parent at a time, a property set again kept in its place
// and a new one added last, an element taken out of its parent still there for whoever holds it (its parent none). It is a view
// of the file's form too, so that the schema's rules and the song's readers read it as they read a Document's element. Any
// thread, one at a time for each tree.
class ElementTree
{
public:
    ElementTree() noexcept = default;
    explicit ElementTree (const juce::Identifier& type);

    bool isValid() const noexcept { return node != nullptr; }
    bool operator== (const ElementTree& other) const noexcept { return node == other.node; }
    bool operator!= (const ElementTree& other) const noexcept { return node != other.node; }

    //==============================================================================
    // As a view (ElementView.h).
    bool hasType (const schema::Element& type) const noexcept;
    bool hasType (const juce::Identifier& type) const noexcept;
    juce::Identifier getType() const noexcept;
    std::string_view getTypeName() const noexcept;
    bool isKnown() const;

    Held operator[] (const schema::Name& name) const noexcept;
    Held operator[] (const juce::Identifier& name) const noexcept;
    Held find (std::string_view text) const;
    bool hasProperty (const schema::Name& name) const noexcept;
    bool hasProperty (const juce::Identifier& name) const noexcept;

    int getNumProperties() const noexcept;
    std::string_view getPropertyNameText (int i) const noexcept;
    xml::NameID getPropertyNameID (int i) const noexcept;
    juce::Identifier getPropertyName (int i) const noexcept;
    Held getProperty (int i) const noexcept;

    ElementTree getParent() const noexcept;
    ElementTree getChildWithName (const schema::Element& type) const noexcept;
    ElementTree getChildWithName (const juce::Identifier& type) const noexcept;
    int getNumChildren() const noexcept;
    bool hasChildren() const noexcept { return getNumChildren() > 0; }

    class Iterator
    {
    public:
        using iterator_category = std::forward_iterator_tag;
        using value_type = ElementTree;
        using difference_type = std::ptrdiff_t;
        using pointer = void;
        using reference = ElementTree;

        Iterator() noexcept = default;
        Iterator (const ElementTree& t, int i) noexcept
            : tree (&t),
              index (i)
        {
        }

        ElementTree operator*() const noexcept { return tree->getChild (index); }
        Iterator& operator++() noexcept
        {
            ++index;
            return *this;
        }
        Iterator operator++ (int) noexcept
        {
            auto was = *this;
            ++index;
            return was;
        }
        bool operator== (const Iterator& other) const noexcept { return index == other.index; }
        bool operator!= (const Iterator& other) const noexcept { return index != other.index; }

    private:
        const ElementTree* tree = nullptr;
        int index = 0;
    };

    // Its children in their order, at the time each is reached: one added or taken out meanwhile moves the rest.
    Iterator begin() const noexcept { return { *this, 0 }; }
    Iterator end() const noexcept { return { *this, getNumChildren() }; }

    //==============================================================================
    // A property's value as a juce::var holds it (void for none), or where it is held (nullptr for none).
    const juce::var& getValue (const juce::Identifier& name) const noexcept;
    const juce::var* getPropertyPointer (const juce::Identifier& name) const noexcept;

    ElementTree getChild (int index) const noexcept;
    int indexOf (const ElementTree& child) const noexcept;

    // The child of its parent that many places after it (before it, for a negative count); none past either end.
    ElementTree getSibling (int delta) const noexcept;

    // Whether it is inside that element, however deep.
    bool isAChildOf (const ElementTree& possibleParent) const noexcept;

    //==============================================================================
    // What changes it: a property set (in its place, or last) or taken out; a child added at a place (last for -1 or past the
    // end; it must have no parent), taken out (its parent none), or moved among the others.
    void setProperty (const juce::Identifier& name, juce::var value);
    void removeProperty (const juce::Identifier& name);
    void addChild (const ElementTree& child, int index);
    void appendChild (const ElementTree& child) { addChild (child, -1); }
    void removeChild (const ElementTree& child);
    void removeChild (int index);
    void moveChild (int currentIndex, int newIndex);

    // Its properties and children those of another, copies of its children (as juce::ValueTree::copyPropertiesAndChildrenFrom()).
    void copyPropertiesAndChildrenFrom (const ElementTree& source);

    // A copy of it and everything in it, with no parent.
    ElementTree createCopy() const;

    // Whether two elements hold the same: as juce::ValueTree::isEquivalentTo() tells (ElementView.h: isEquivalent()).
    bool isEquivalentTo (const ElementTree& other) const;

private:
    struct Node;
    std::shared_ptr<Node> node;

    explicit ElementTree (std::shared_ptr<Node> n) noexcept
        : node (std::move (n))
    {
    }
};

//==============================================================================
// A Document's element the loader's passes change: what NodeView reads, and a property set or taken out, the element taken out
// with everything in it. Its children walked are NodeRefs, one taken out meanwhile passed over.
class NodeRef : public NodeView
{
public:
    NodeRef() noexcept = default;
    NodeRef (xml::Document& d, std::uint32_t i) noexcept
        : NodeView (d, i),
          own (&d)
    {
    }

    static NodeRef root (xml::Document& d) noexcept { return { d, d.getRoot() }; }

    // A property set to a value: a switch, a whole number, a number, a text (kept by the Document).
    void setProperty (const schema::Name& name, const Held& value) { own->setAttribute (index, name.getNameID(), nameText (name), value); }
    void setProperty (const schema::Name& name, const juce::var& value);
    void setProperty (const juce::Identifier& name, const juce::var& value);
    void setText (const schema::Name& name, const juce::String& text);

    // The property at a place set again, to a value as above.
    void setPropertyAt (int place, const juce::var& value);

    void removeProperty (const schema::Name& name);
    void removeProperty (const juce::Identifier& name);
    void removePropertyAt (int place) { own->removeAttribute (index, (std::uint32_t) place); }

    // The element taken out of its parent, with everything in it.
    void remove() noexcept { own->takeOut (index); }

    NodeRef getParent() const noexcept { return isValid() ? NodeRef (*own, node().parent) : NodeRef(); }
    NodeRef getChildWithName (const schema::Element& type) const noexcept
    {
        const auto found = NodeView::getChildWithName (type);
        return found.isValid() ? NodeRef (*own, found.getIndex()) : NodeRef();
    }

    class Iterator
    {
    public:
        using iterator_category = std::forward_iterator_tag;
        using value_type = NodeRef;
        using difference_type = std::ptrdiff_t;
        using pointer = void;
        using reference = NodeRef;

        Iterator() noexcept = default;
        Iterator (xml::Document* d, NodeView::Iterator i) noexcept
            : document (d),
              at (i)
        {
        }

        NodeRef operator*() const noexcept { return { *document, (*at).getIndex() }; }
        Iterator& operator++() noexcept
        {
            ++at;
            return *this;
        }
        bool operator== (const Iterator& other) const noexcept { return at == other.at; }
        bool operator!= (const Iterator& other) const noexcept { return at != other.at; }

    private:
        xml::Document* document = nullptr;
        NodeView::Iterator at {};
    };

    Iterator begin() const noexcept { return { own, NodeView::begin() }; }
    Iterator end() const noexcept { return { own, NodeView::end() }; }

    xml::Document& getOwnDocument() const noexcept { return *own; }

private:
    xml::Document* own = nullptr;

    static std::string_view nameText (const schema::Name& name) noexcept
    {
        const auto* text = name.getCharPointer().getAddress();
        return { text, std::strlen (text) };
    }

    Held toHeld (const juce::var& value);
};

// Whether two elements are the same as juce::ValueTree::isEquivalentTo() tells: the same type, the same properties (each the
// same juce::var), and the same children in the same order, each so.
template <ElementView View>
bool isEquivalent (const View& a, const View& b)
{
    if (a.getTypeName() != b.getTypeName() || a.getNumProperties() != b.getNumProperties() || a.getNumChildren() != b.getNumChildren())
        return false;

    for (int i = 0; i < a.getNumProperties(); ++i)
    {
        const auto name = a.getPropertyNameText (i);
        auto found = false;

        for (int j = 0; j < b.getNumProperties() && ! found; ++j)
        {
            if (b.getPropertyNameText (j) != name)
                continue;

            if (! a.getProperty (i).isSameVar (b.getProperty (j)))
                return false;

            found = true;
        }

        if (! found)
            return false;
    }

    for (auto x = a.begin(), y = b.begin(); x != a.end() && y != b.end(); ++x, ++y)
        if (! isEquivalent (*x, *y))
            return false;

    return true;
}

// A value of a juce::var as a Document holds it: a text kept by the Document, a switch, a whole number, a number.
Held toDocumentValue (xml::Document&, const juce::var&);
} // namespace phazite
