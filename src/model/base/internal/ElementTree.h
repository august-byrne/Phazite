// SPDX-License-Identifier: AGPL-3.0-or-later
// An element of the song's file's form and everything in it, held by Phazite itself and changed in place: what the versions
// merge three songs in (model/versions/internal/SongMerge.h), each written from its state by the song's writers
// (writeElementTree()) and the merged one read back into a state by the song's readers (readElementTree()). It behaves as a
// juce::ValueTree does where a merge leans on it: a handle that several hold (two handles of one element are equal), an element
// added to one parent at a time, a property set again kept in its place and a new one added last, an element taken out of its
// parent still there for whoever holds it (its parent none). It is a view of the song's file's form too (ElementView.h), so that
// the schema's rules and the song's readers read it as they read a Document's element. Any thread, one at a time for each tree.
#pragma once

#include "model/base/internal/ElementView.h"
#include "model/base/internal/Held.h"
#include "model/base/internal/Schema.h"
#include "model/base/internal/SongState.h"

#include <juce_core/juce_core.h>

#include <cstdint>
#include <memory>
#include <string_view>
#include <utility>
#include <vector>

namespace phazite
{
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
// The song whole of a state, as writeSongTree() writes it (WholeState.h: writeSongInto()): each value as the song's writers
// set it (a switch, a number as a double, a text; a whole number as an int64, where writeSongTree() makes an int of an int's),
// each element's properties in the order they are set. A version's song as the store reads it whole is such a tree too
// (VersionStore.h: readSong(), SongPieces.h: joinSong()).
ElementTree writeElementTree (const SongState&);

// A song's tree read into a state by the song's readers (SongState.h: readSongElements()), through a Document of it, as a
// consistent song is read from its file.
SongState readElementTree (const ElementTree& consistent);

// How many elements writeElementTree() wrote since the program started, on any thread: what the speed gates count of a merge.
std::int64_t countElementsWritten() noexcept;

// The schema's rules of an element (Schema.h) for an ElementTree, as for any view: its key; and the song's next ID, past every
// ID it holds (findNextID()).
namespace schema
{
    extern template juce::String getElementKey (const ElementTree&);
}

extern template std::uint64_t findLargestID (const ElementTree&, std::uint64_t);
std::uint64_t findNextID (const ElementTree& song);
} // namespace phazite
