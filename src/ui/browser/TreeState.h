// SPDX-License-Identifier: AGPL-3.0-or-later
// What the browser's tree shows of its rows, as values (Browser.h). A row is named by its path: the names of the rows from
// the tree's first level down to it, each the name a row keeps as the rows are made again (juce::TreeViewItem::
// getUniqueName(): a place's key, an item's key, services/BrowserModel.h), so that what was read before the places are
// listed again, a search, the filters or a swap names the same rows after them. OpenRows is which rows are open, as each of
// the tree's roots keeps it while its rows open and close; TreeState is the tree's state whole, as it is saved and restored
// (before a swap and after it): its open rows, the row selected and how far it is scrolled. No window code: the browser
// reads them from its tree, and brings its tree to them.
#pragma once

#include <juce_core/juce_core.h>

#include <memory>
#include <vector>

namespace phazite::ui
{
// The names of the rows from the tree's first level down to a row; none for the tree's hidden root.
using RowPath = juce::StringArray;

// A row open, by its name, and the rows open within it, in the order of their names.
struct OpenRow
{
    juce::String name;
    std::vector<OpenRow> within;

    bool operator== (const OpenRow&) const;
};

// The row of that name among open rows, or none.
const OpenRow* findOpenRow (const std::vector<OpenRow>&, const juce::String& name);

// The rows of a tree that are open, by their paths.
struct OpenRows
{
    std::vector<OpenRow> firstLevel; // the first level's rows open, in the order of their names, each with those within it

    bool operator== (const OpenRows&) const;

    // Opens a row, and every row it is in; or closes it, which forgets what is open within it (its rows are made anew as
    // it opens again). The hidden root is always open.
    void setOpen (const RowPath&, bool shouldBeOpen);

    // The rows open within a row (within the hidden root, the first level's), or none while it is closed.
    std::vector<OpenRow> getOpenWithin (const RowPath&) const;

    // A folder's rows as they are now, by their names: what was open of a row it no longer holds is forgotten.
    void keepOpenOf (const RowPath& folder, const juce::StringArray& names);
};

// The tree's state whole: its rows open, the row selected (the tree selects one at a time, which is the row with the keys
// too), and how far it is scrolled.
struct TreeState
{
    OpenRows open;
    RowPath selected; // or none
    int scroll = 0;   // in pixels

    bool operator== (const TreeState&) const;
};

// The open rows as the browser keeps them between sessions (Settings::browserOpenness), as JUCE's
// TreeViewItem::getOpennessState() writes them: an OPEN element for the hidden root (its name, "root"), with one for each
// row open in it, by its name, and so on within those. And read back from one: a row it doesn't name as open is closed.
std::unique_ptr<juce::XmlElement> writeOpenRows (const OpenRows&);
OpenRows readOpenRows (const juce::XmlElement&);
} // namespace phazite::ui
