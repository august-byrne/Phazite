// SPDX-License-Identifier: AGPL-3.0-or-later
#include "TreeState.h"

#include <algorithm>

namespace phazite::ui
{
namespace
{
    // Where a row of that name is among rows in the order of their names, or would go.
    template <typename Rows>
    auto findPlace (Rows& rows, const juce::String& name)
    {
        return std::lower_bound (rows.begin(), rows.end(), name,
                                 [] (const OpenRow& row, const juce::String& wanted) { return row.name < wanted; });
    }

    template <typename Rows>
    auto* findRow (Rows& rows, const juce::String& name)
    {
        const auto found = findPlace (rows, name);
        return found != rows.end() && found->name == name ? &*found : nullptr;
    }

    // The rows open within a row, or none where it isn't open.
    template <typename Rows>
    Rows* findWithin (Rows& firstLevel, const RowPath& path)
    {
        auto* level = &firstLevel;

        for (const auto& name : path)
        {
            auto* row = findRow (*level, name);

            if (row == nullptr)
                return nullptr;

            level = &row->within;
        }

        return level;
    }

    void writeRows (juce::XmlElement& into, const std::vector<OpenRow>& rows)
    {
        for (const auto& row : rows)
        {
            auto* element = into.createNewChildElement ("OPEN");
            element->setAttribute ("id", row.name);
            writeRows (*element, row.within);
        }
    }

    std::vector<OpenRow> readRows (const juce::XmlElement& element)
    {
        std::vector<OpenRow> rows;

        // not user text: the settings' element name for an open row, saved
        for (const auto* child : element.getChildWithTagNameIterator ("OPEN"))
        {
            const auto name = child->getStringAttribute ("id");

            if (const auto place = findPlace (rows, name); place == rows.end() || place->name != name) // named twice: once
                rows.insert (place, OpenRow { name, readRows (*child) });
        }

        return rows;
    }
} // namespace

// Written out, not defaulted: a row holds rows, and Clang 18 crashes working out a defaulted comparison's exception
// specification through the vector of its own type.
bool OpenRow::operator== (const OpenRow& other) const
{
    return name == other.name && within == other.within;
}

bool OpenRows::operator== (const OpenRows&) const = default;
bool TreeState::operator== (const TreeState&) const = default;

const OpenRow* findOpenRow (const std::vector<OpenRow>& rows, const juce::String& name)
{
    return findRow (rows, name);
}

void OpenRows::setOpen (const RowPath& path, bool shouldBeOpen)
{
    if (path.isEmpty())
        return;

    if (! shouldBeOpen)
    {
        auto parent = path;
        parent.remove (parent.size() - 1);

        if (auto* level = findWithin (firstLevel, parent))
            if (const auto place = findPlace (*level, path[path.size() - 1]); place != level->end() && place->name == path[path.size() - 1])
                level->erase (place);

        return;
    }

    auto* level = &firstLevel;

    for (const auto& name : path)
    {
        auto place = findPlace (*level, name);

        if (place == level->end() || place->name != name)
            place = level->insert (place, OpenRow { name, {} });

        level = &place->within;
    }
}

std::vector<OpenRow> OpenRows::getOpenWithin (const RowPath& path) const
{
    const auto* level = findWithin (firstLevel, path);
    return level != nullptr ? *level : std::vector<OpenRow>();
}

void OpenRows::keepOpenOf (const RowPath& folder, const juce::StringArray& names)
{
    if (auto* within = findWithin (firstLevel, folder))
        within->erase (
            std::remove_if (within->begin(), within->end(), [&names] (const OpenRow& row) { return ! names.contains (row.name); }),
            within->end());
}

std::unique_ptr<juce::XmlElement> writeOpenRows (const OpenRows& open)
{
    // not user text: the settings' element name for an open row, saved
    auto root = std::make_unique<juce::XmlElement> ("OPEN");
    root->setAttribute ("id", "root");
    writeRows (*root, open.firstLevel);
    return root;
}

OpenRows readOpenRows (const juce::XmlElement& element)
{
    return element.hasTagName ("OPEN") ? OpenRows { readRows (element) } : OpenRows();
}
} // namespace phazite::ui
