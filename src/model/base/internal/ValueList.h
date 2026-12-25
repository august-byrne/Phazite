// SPDX-License-Identifier: AGPL-3.0-or-later
// A list as the song's values hold one: a clip's notes, a curve's points, the IDs of a track's devices. It is a value as they
// are: an edit answers another list, which shares with this one what the edit left alone, so that a copy costs nothing and an
// edit of a long list costs little. It is the immer library's flex_vector (Immer.h), which is named here alone
// (tools/check-architecture.sh: immer-lists), for the sake of its ==.
//
// immer's own == is wrong for some lists (rrbtree::equals(), external/immer/immer/detail/rbts/rrbtree.hpp, at 160f0d70). A
// list keeps its last items in a leaf of their own, its tail, and those before them in a tree. A list made whole of so few
// items that one leaf holds them (8 of a curve's points, 4 notes, 32 IDs) has them all in its tail; one that came to the same
// items by edits may have its first in the tree. Asked whether that edited list is the whole one, immer compares its tail
// alone: two lists that differ only before it are alike. So a change of a curve's first points could be none to the versions
// (tests/RandomSongTests.cpp found it). The == here compares every item the two don't share.
#pragma once

#include "model/base/internal/Immer.h"

#include <algorithm>
#include <initializer_list>
#include <iterator>
#include <utility>

namespace phazite
{
template <typename T>
class ValueListBuilder;

template <typename T>
class ValueList
{
    using Items = immer::flex_vector<T>;

public:
    using value_type = T;
    using size_type = typename Items::size_type;
    using difference_type = typename Items::difference_type;
    using reference = const T&;
    using const_reference = const T&;
    using iterator = typename Items::iterator;
    using const_iterator = iterator;

    ValueList() = default;

    ValueList (std::initializer_list<T> list)
        : items (list)
    {
    }

    template <std::input_iterator Iterator, std::sentinel_for<Iterator> End>
    ValueList (Iterator first, End last)
        : items (first, last)
    {
    }

    bool empty() const { return items.empty(); }
    size_type size() const { return items.size(); }

    const T& operator[] (size_type index) const { return items[index]; }
    const T& front() const { return items.front(); }
    const T& back() const { return items.back(); }

    iterator begin() const { return items.begin(); }
    iterator end() const { return items.end(); }

    // Each the list with one edit. One of a list about to go is made in place where nothing else shares its items.
    ValueList push_back (T item) const& { return items.push_back (std::move (item)); }
    ValueList push_back (T item) && { return std::move (items).push_back (std::move (item)); }

    ValueList set (size_type index, T item) const& { return items.set (index, std::move (item)); }
    ValueList set (size_type index, T item) && { return std::move (items).set (index, std::move (item)); }

    // The item as edit (item) answers it.
    template <typename Edit>
    ValueList update (size_type index, Edit&& edit) const&
    {
        return items.update (index, std::forward<Edit> (edit));
    }

    template <typename Edit>
    ValueList update (size_type index, Edit&& edit) &&
    {
        return std::move (items).update (index, std::forward<Edit> (edit));
    }

    ValueList insert (size_type index, T item) const& { return items.insert (index, std::move (item)); }
    ValueList insert (size_type index, T item) && { return std::move (items).insert (index, std::move (item)); }

    ValueList erase (size_type index) const& { return items.erase (index); }
    ValueList erase (size_type index) && { return std::move (items).erase (index); }

    // Many edits at once, made in place; its persistent() is the list they come to.
    ValueListBuilder<T> transient() const { return items.transient(); }

    // What two lists share whole: alike identities are one list's, though alike lists may have two.
    auto identity() const { return items.identity(); }

    // For immer's algorithms (immer::for_each()), which walk a list a leaf at a time.
    const auto& impl() const { return items.impl(); }

    // Whether the two hold alike items in the same order: at once where they are one list, else leaf by leaf, each item of a
    // leaf they don't share.
    friend bool operator== (const ValueList& a, const ValueList& b)
    {
        if (a.size() != b.size())
            return false;

        if (a.empty() || a.identity() == b.identity())
            return true;

        return immer::for_each_chunk_p (a,
                                        [other = b.begin()] (const T* first, const T* last) mutable
                                        {
                                            const auto count = last - first;

                                            if (count == 0)
                                                return true;

                                            const auto isShared = &*other == first && &other[count - 1] == last - 1;
                                            const auto areAlike = isShared || std::equal (first, last, other);
                                            other += count;
                                            return areAlike;
                                        });
    }

private:
    friend class ValueListBuilder<T>;

    ValueList (Items list)
        : items (std::move (list))
    {
    }

    Items items;
};

// A list as it is made or edited in place, an item at a time (ValueList::transient()).
template <typename T>
class ValueListBuilder
{
    using Items = immer::flex_vector_transient<T>;

public:
    using size_type = typename Items::size_type;

    bool empty() const { return items.empty(); }
    size_type size() const { return items.size(); }
    const T& operator[] (size_type index) const { return items[index]; }

    void push_back (T item) { items.push_back (std::move (item)); }
    void set (size_type index, T item) { items.set (index, std::move (item)); }

    template <typename Edit>
    void update (size_type index, Edit&& edit)
    {
        items.update (index, std::forward<Edit> (edit));
    }

    ValueList<T> persistent() & { return items.persistent(); }
    ValueList<T> persistent() && { return std::move (items).persistent(); }

private:
    friend class ValueList<T>;

    ValueListBuilder (Items list)
        : items (std::move (list))
    {
    }

    Items items;
};
} // namespace phazite
