// SPDX-License-Identifier: AGPL-3.0-or-later
#include "internal/ElementView.h"
#include "internal/Schema.h"

#include <vector>

namespace phazite
{
namespace schema
{
    bool isKnownType (xml::NameID type) noexcept
    {
        // By the names' numbers, made once.
        static const auto known = []
        {
            std::vector<bool> made;

            for (const auto* element : getElements())
            {
                const auto id = element->getNameID();

                if (made.size() <= id)
                    made.resize ((size_t) id + 1);

                made[id] = true;
            }

            return made;
        }();

        return type < known.size() && known[type];
    }
} // namespace schema

namespace
{
    std::string_view textOf (const juce::Identifier& name) noexcept
    {
        const auto* text = name.getCharPointer().getAddress();
        return text != nullptr ? std::string_view (text, std::strlen (text)) : std::string_view();
    }
} // namespace

//==============================================================================
bool NodeView::hasType (const juce::Identifier& type) const noexcept
{
    if (! isValid())
        return false;

    const auto id = schema::findNameID (type);
    return id != xml::unknownName ? node().type == id : (node().type == xml::unknownName && node().typeName == textOf (type));
}

juce::Identifier NodeView::getType() const
{
    if (! isValid())
        return {};

    if (node().type != xml::unknownName)
        return schema::getIdentifier (node().type);

    return juce::Identifier (juce::String::fromUTF8 (node().typeName.data(), (int) node().typeName.size()));
}

Held NodeView::operator[] (const juce::Identifier& name) const
{
    const auto id = schema::findNameID (name);
    return get (id, id == xml::unknownName ? textOf (name) : std::string_view());
}

Held NodeView::find (std::string_view text) const noexcept
{
    const auto id = schema::getNameTable().find (text);
    return get (id, id == xml::unknownName ? text : std::string_view());
}

bool NodeView::hasProperty (const juce::Identifier& name) const
{
    const auto id = schema::findNameID (name);
    return findPlace (id, id == xml::unknownName ? textOf (name) : std::string_view()) >= 0;
}

juce::Identifier NodeView::getPropertyName (int i) const
{
    const auto& attribute = attributes()[i];

    if (attribute.name != xml::unknownName)
        return schema::getIdentifier (attribute.name);

    return juce::Identifier (juce::String::fromUTF8 (attribute.nameText.data(), (int) attribute.nameText.size()));
}

int NodeView::findPlace (xml::NameID name, std::string_view text) const noexcept
{
    if (! isValid())
        return -1;

    const auto* each = attributes();
    const auto count = (int) node().numAttributes;

    if (name != xml::unknownName)
    {
        for (int i = 0; i < count; ++i)
            if (each[i].name == name)
                return i;

        return -1;
    }

    for (int i = 0; i < count; ++i)
        if (each[i].name == xml::unknownName && each[i].nameText == text)
            return i;

    return -1;
}

NodeView NodeView::getChildWithName (const schema::Element& type) const noexcept
{
    for (const auto child : *this)
        if (child.hasType (type))
            return child;

    return {};
}

int NodeView::getNumChildren() const noexcept
{
    auto count = 0;

    for (auto i = begin(); i != end(); ++i)
        ++count;

    return count;
}

//==============================================================================
bool TreeView::isKnown() const
{
    return schema::isKnownType (tree.getType());
}

Held TreeView::find (std::string_view text) const
{
    if (text.empty())
        return {};

    return Held::ofVar (tree[juce::Identifier (juce::String::fromUTF8 (text.data(), (int) text.size()))]);
}

//==============================================================================
Held toDocumentValue (xml::Document& document, const juce::var& value)
{
    if (value.isVoid())
        return {};

    if (value.isBool())
        return Held ((bool) value);

    if (value.isInt())
        return Held ((int) value);

    if (value.isInt64())
        return Held ((std::int64_t) (juce::int64) value);

    if (value.isDouble())
        return Held ((double) value);

    return Held::ofText (document.keep (value.toString().toStdString()), false);
}

Held NodeRef::toHeld (const juce::var& value)
{
    return toDocumentValue (*own, value);
}

void NodeRef::setProperty (const schema::Name& name, const juce::var& value)
{
    setProperty (name, toHeld (value));
}

void NodeRef::setProperty (const juce::Identifier& name, const juce::var& value)
{
    const auto id = schema::findNameID (name);
    own->setAttribute (index, id, id == xml::unknownName ? own->keep (name.toString().toStdString()) : textOf (name), toHeld (value));
}

void NodeRef::setText (const schema::Name& name, const juce::String& text)
{
    setProperty (name, Held::ofText (own->keep (text.toStdString()), false));
}

void NodeRef::setPropertyAt (int place, const juce::var& value)
{
    const auto& attribute = attributes()[place];
    own->setAttribute (index, attribute.name, attribute.nameText, toHeld (value));
}

void NodeRef::removeProperty (const schema::Name& name)
{
    if (const auto place = findPlace (name.getNameID(), {}); place >= 0)
        removePropertyAt (place);
}

void NodeRef::removeProperty (const juce::Identifier& name)
{
    const auto id = schema::findNameID (name);

    if (const auto place = findPlace (id, id == xml::unknownName ? textOf (name) : std::string_view()); place >= 0)
        removePropertyAt (place);
}
} // namespace phazite
