// SPDX-License-Identifier: AGPL-3.0-or-later
#include "internal/ElementTree.h"
#include "internal/ElementSink.h"
#include "internal/Schema.h"
#include "internal/SchemaDescription.h"
#include "internal/WholeState.h"

#include <atomic>
#include <cstring>
#include <memory>
#include <string_view>
#include <utility>
#include <vector>

namespace phazite
{
struct ElementTree::Node
{
    juce::Identifier type;
    std::vector<std::pair<juce::Identifier, juce::var>> properties;
    std::vector<std::shared_ptr<Node>> children;
    Node* parent = nullptr;           // what walks up
    std::weak_ptr<Node> parentHandle; // what a handle of the parent is made of: the parent isn't owned by its children

    explicit Node (const juce::Identifier& t)
        : type (t)
    {
    }

    ~Node()
    {
        for (auto& child : children)
        {
            child->parent = nullptr;
            child->parentHandle.reset();
        }
    }

    Node (const Node&) = delete;
    Node& operator= (const Node&) = delete;

    int findPlace (const juce::Identifier& name) const noexcept
    {
        for (size_t i = 0; i < properties.size(); ++i)
            if (properties[i].first == name)
                return (int) i;

        return -1;
    }

    int indexOf (const Node* child) const noexcept
    {
        for (size_t i = 0; i < children.size(); ++i)
            if (children[i].get() == child)
                return (int) i;

        return -1;
    }
};

namespace
{
    // Room for one more, made as JUCE's arrays make it (half again, and 8), so that an element written a property or a
    // child at a time allocates for them once or twice, not once for each doubling (the gates: the song's tree written
    // allocates no more than a copy and a half of it).
    template <typename Item>
    void makeRoomForOneMore (std::vector<Item>& items)
    {
        if (items.size() == items.capacity())
            items.reserve (items.size() + items.size() / 2 + 8);
    }

    std::string_view textOf (const juce::Identifier& name) noexcept
    {
        const auto* text = name.getCharPointer().getAddress();
        return text != nullptr ? std::string_view (text, std::strlen (text)) : std::string_view();
    }

    const juce::var& noValue()
    {
        static const juce::var none;
        return none;
    }
} // namespace

ElementTree::ElementTree (const juce::Identifier& type)
    : node (std::make_shared<Node> (type))
{
}

bool ElementTree::hasType (const schema::Element& type) const noexcept
{
    return node != nullptr && node->type == type.getName();
}

bool ElementTree::hasType (const juce::Identifier& type) const noexcept
{
    return node != nullptr && node->type == type;
}

juce::Identifier ElementTree::getType() const noexcept
{
    return node != nullptr ? node->type : juce::Identifier();
}

std::string_view ElementTree::getTypeName() const noexcept
{
    return node != nullptr ? textOf (node->type) : std::string_view();
}

bool ElementTree::isKnown() const
{
    return node != nullptr && schema::isKnownType (node->type);
}

Held ElementTree::operator[] (const schema::Name& name) const noexcept
{
    return Held::ofVar (getValue (name.getName()));
}

Held ElementTree::operator[] (const juce::Identifier& name) const noexcept
{
    return Held::ofVar (getValue (name));
}

Held ElementTree::find (std::string_view text) const
{
    if (node != nullptr)
        for (const auto& [name, value] : node->properties)
            if (textOf (name) == text)
                return Held::ofVar (value);

    return {};
}

bool ElementTree::hasProperty (const schema::Name& name) const noexcept
{
    return hasProperty (name.getName());
}

bool ElementTree::hasProperty (const juce::Identifier& name) const noexcept
{
    return node != nullptr && node->findPlace (name) >= 0;
}

int ElementTree::getNumProperties() const noexcept
{
    return node != nullptr ? (int) node->properties.size() : 0;
}

std::string_view ElementTree::getPropertyNameText (int i) const noexcept
{
    return textOf (node->properties[(size_t) i].first);
}

xml::NameID ElementTree::getPropertyNameID (int i) const noexcept
{
    return schema::findNameID (node->properties[(size_t) i].first);
}

juce::Identifier ElementTree::getPropertyName (int i) const noexcept
{
    return node->properties[(size_t) i].first;
}

Held ElementTree::getProperty (int i) const noexcept
{
    return Held::ofVar (node->properties[(size_t) i].second);
}

ElementTree ElementTree::getParent() const noexcept
{
    if (node == nullptr || node->parent == nullptr)
        return {};

    return ElementTree (node->parentHandle.lock());
}

ElementTree ElementTree::getChildWithName (const schema::Element& type) const noexcept
{
    return getChildWithName (type.getName());
}

ElementTree ElementTree::getChildWithName (const juce::Identifier& type) const noexcept
{
    if (node != nullptr)
        for (const auto& child : node->children)
            if (child->type == type)
                return ElementTree (child);

    return {};
}

int ElementTree::getNumChildren() const noexcept
{
    return node != nullptr ? (int) node->children.size() : 0;
}

const juce::var& ElementTree::getValue (const juce::Identifier& name) const noexcept
{
    const auto* value = getPropertyPointer (name);
    return value != nullptr ? *value : noValue();
}

const juce::var* ElementTree::getPropertyPointer (const juce::Identifier& name) const noexcept
{
    if (node == nullptr)
        return nullptr;

    const auto place = node->findPlace (name);
    return place >= 0 ? &node->properties[(size_t) place].second : nullptr;
}

ElementTree ElementTree::getChild (int index) const noexcept
{
    if (node == nullptr || ! juce::isPositiveAndBelow (index, (int) node->children.size()))
        return {};

    return ElementTree (node->children[(size_t) index]);
}

int ElementTree::indexOf (const ElementTree& child) const noexcept
{
    return node != nullptr && child.node != nullptr ? node->indexOf (child.node.get()) : -1;
}

ElementTree ElementTree::getSibling (int delta) const noexcept
{
    if (node == nullptr || node->parent == nullptr)
        return {};

    const auto& siblings = node->parent->children;
    const auto index = node->parent->indexOf (node.get()) + delta;
    return juce::isPositiveAndBelow (index, (int) siblings.size()) ? ElementTree (siblings[(size_t) index]) : ElementTree();
}

bool ElementTree::isAChildOf (const ElementTree& possibleParent) const noexcept
{
    if (node == nullptr || possibleParent.node == nullptr)
        return false;

    for (const auto* parent = node->parent; parent != nullptr; parent = parent->parent)
        if (parent == possibleParent.node.get())
            return true;

    return false;
}

void ElementTree::setProperty (const juce::Identifier& name, juce::var value)
{
    jassert (node != nullptr);

    if (const auto place = node->findPlace (name); place >= 0)
        node->properties[(size_t) place].second = std::move (value);
    else
    {
        makeRoomForOneMore (node->properties);
        node->properties.emplace_back (name, std::move (value));
    }
}

void ElementTree::removeProperty (const juce::Identifier& name)
{
    if (node == nullptr)
        return;

    if (const auto place = node->findPlace (name); place >= 0)
        node->properties.erase (node->properties.begin() + place);
}

void ElementTree::addChild (const ElementTree& child, int index)
{
    // As JUCE's trees do: nothing for a child of its own already, or for an element it is in; one of another parent's taken
    // out of it first (which a caller does itself).
    if (node == nullptr || child.node == nullptr || child.node->parent == node.get() || child.node == node || isAChildOf (child))
        return;

    jassert (child.node->parent == nullptr);

    if (child.node->parent != nullptr)
        child.getParent().removeChild (child);

    auto& children = node->children;

    if (! juce::isPositiveAndNotGreaterThan (index, (int) children.size()))
        index = (int) children.size();

    makeRoomForOneMore (children);
    children.insert (children.begin() + index, child.node);
    child.node->parent = node.get();
    child.node->parentHandle = node;
}

void ElementTree::removeChild (const ElementTree& child)
{
    if (node != nullptr && child.node != nullptr)
        removeChild (node->indexOf (child.node.get()));
}

void ElementTree::removeChild (int index)
{
    if (node == nullptr || ! juce::isPositiveAndBelow (index, (int) node->children.size()))
        return;

    auto& children = node->children;
    children[(size_t) index]->parent = nullptr;
    children[(size_t) index]->parentHandle.reset();
    children.erase (children.begin() + index);
}

void ElementTree::moveChild (int currentIndex, int newIndex)
{
    if (node == nullptr)
        return;

    auto& children = node->children;
    const auto size = (int) children.size();

    if (currentIndex == newIndex || ! juce::isPositiveAndBelow (currentIndex, size))
        return;

    if (! juce::isPositiveAndBelow (newIndex, size))
        newIndex = size - 1;

    auto moving = children[(size_t) currentIndex];
    children.erase (children.begin() + currentIndex);
    children.insert (children.begin() + newIndex, std::move (moving));
}

void ElementTree::copyPropertiesAndChildrenFrom (const ElementTree& source)
{
    jassert (node != nullptr && source.node != nullptr);

    if (node == nullptr || source.node == nullptr || node == source.node)
        return;

    node->properties = source.node->properties;

    while (! node->children.empty())
        removeChild ((int) node->children.size() - 1);

    for (const auto& child : source.node->children)
        appendChild (ElementTree (child).createCopy());
}

ElementTree ElementTree::createCopy() const
{
    if (node == nullptr)
        return {};

    ElementTree copy (node->type);
    copy.node->properties = node->properties;
    copy.node->children.reserve (node->children.size());

    for (const auto& child : node->children)
        copy.appendChild (ElementTree (child).createCopy());

    return copy;
}

bool ElementTree::isEquivalentTo (const ElementTree& other) const
{
    if (node == other.node)
        return true;

    return isValid() && other.isValid() && isEquivalent (*this, other);
}

//==============================================================================
namespace
{
    std::atomic<std::int64_t> elementsWritten { 0 };
    std::atomic<int> treesMade { 0 };
    thread_local int treesMadeHere = 0;

    // A state's song written into an ElementTree: each element where it goes, each value as the song's writers set it.
    class ElementTreeSink final : public VirtualSink
    {
    public:
        ElementTreeSink() = default;

        // Into an element given: its properties set, its elements appended after those it holds, an int the writer sets as an
        // int (as the element's own are).
        explicit ElementTreeSink (const ElementTree& into)
            : root (into),
              open { into },
              intsAsInts (true)
        {
        }

        ElementTree take() { return std::exchange (root, {}); }
        std::int64_t count = 0;

    private:
        ElementTree root;
        std::vector<ElementTree> open;
        bool intsAsInts = false;

        static juce::Identifier nameOf (std::string_view text)
        {
            // A described name's own Identifier; another's made from its text.
            if (const auto id = schema::getNameTable().find (text); id != xml::unknownName)
                return schema::getIdentifier (id);

            return juce::Identifier (juce::String::fromUTF8 (text.data(), (int) text.size()));
        }

        void beginElement (std::string_view type) override
        {
            ElementTree element (nameOf (type));
            ++count;

            if (open.empty())
            {
                ++treesMade;
                ++treesMadeHere;
                root = element;
            }
            else
            {
                open.back().appendChild (element);
            }

            open.push_back (element);
        }

        void put (std::string_view name, juce::var value) { open.back().setProperty (nameOf (name), std::move (value)); }

        void setSwitch (std::string_view name, bool value) override { put (name, value); }
        void setWhole (std::string_view name, std::int64_t value) override { put (name, (juce::int64) value); }
        void setInt (std::string_view name, int value) override
        {
            if (intsAsInts)
                put (name, value);
            else
                setWhole (name, value);
        }
        void setNumber (std::string_view name, double value) override { put (name, value); }
        void setText (std::string_view name, const juce::String& value) override { put (name, value); }
        void setVar (std::string_view name, const juce::var& value) override { put (name, value); }
        void setHeld (std::string_view name, const Held& value) override { put (name, value.toVar()); }
        void endElement() override { open.pop_back(); }
    };
} // namespace

ElementTree writeElementTree (const SongState& state)
{
    ElementTreeSink sink;
    writeSongInto (sink, state);
    elementsWritten.fetch_add (sink.count, std::memory_order_relaxed);
    return sink.take();
}

ElementTree writeElementTreeOf (const std::function<void (VirtualSink&)>& write)
{
    ElementTreeSink sink;
    write (sink);
    return sink.take();
}

void writeElementTreeInto (const ElementTree& into, const std::function<void (VirtualSink&)>& write)
{
    jassert (into.isValid());
    ElementTreeSink sink (into);
    write (sink);
}

SongState readElementTree (const ElementTree& consistent)
{
    DocumentSink sink;
    copyElement (consistent, sink);
    const auto document = sink.take();
    return readSongElements (NodeView::root (document));
}

std::int64_t countElementsWritten() noexcept
{
    return elementsWritten.load (std::memory_order_relaxed);
}

int countTreesMade() noexcept
{
    return treesMade.load();
}

int countTreesMadeOnThisThread() noexcept
{
    return treesMadeHere;
}
} // namespace phazite
