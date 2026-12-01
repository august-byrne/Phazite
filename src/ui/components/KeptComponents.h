// SPDX-License-Identifier: AGPL-3.0-or-later
// The components of what a view shows of a long list (the playlist's tracks, clips and lanes, the mixer's channels), kept by
// key: only those in view have one, a song can have hundreds of tracks and thousands of clips. Each pass asks for those
// wanted now, in the order they are to be added in: one kept is the same object, one missing is made while the pass's
// budget lasts, and the rest are owed to a pass after it. Those no longer wanted go, before the pass asks (dropUnwanted())
// or after it (dropUnasked()), but those spared stay (in use: with the keyboard focus, as while a name is typed, or the mouse
// pressed on one, as while it is dragged as the view scrolls). Where each is and which parent holds it is the view's to say.
#pragma once

#include <juce_core/juce_core.h>

#include <cstdint>
#include <iterator>
#include <memory>
#include <unordered_map>
#include <utility>

namespace phazite::ui
{
// How much a pass may make (or drop, where that is costly too): so many always, as a step of a scroll brings a few into view
// and never waits, then as many more as fit in a part of a frame, so that a jump (a scroll bar's thumb dragged far) never
// stalls one. Without limits, everything (a rebuild).
class MakingBudget
{
public:
    MakingBudget() = default;

    MakingBudget (double milliseconds, int alwaysAllowed)
        : until (juce::Time::getMillisecondCounterHiRes() + milliseconds),
          always (alwaysAllowed),
          limited (true)
    {
    }

    // Whether one more may be made: counted if so, and the pass noted as leaving some for later if not.
    bool allowsOneMore()
    {
        if (! limited || done < always || juce::Time::getMillisecondCounterHiRes() < until)
        {
            ++done;
            return true;
        }

        left = true;
        return false;
    }

    // Whether the budget ran out with some still to make: the view makes them a turn of the message loop later.
    bool leftSome() const noexcept { return left; }

private:
    double until = 0.0;
    int always = 0, done = 0;
    bool limited = false, left = false;
};

template <typename Key, typename Item, typename Hash = std::hash<Key>>
class KeptComponents
{
public:
    // The one for a key wanted in this pass: the one kept if there is one, else one made (make() returns a
    // std::unique_ptr<Item>) if the budget allows; nullptr if it doesn't, owed to a later pass.
    template <typename Make>
    Item* keepOrMake (const Key& key, MakingBudget& budget, Make&& make)
    {
        if (const auto found = items.find (key); found != items.end())
        {
            found->second.askedIn = pass;
            return found->second.item.get();
        }

        if (! budget.allowsOneMore())
            return nullptr;

        auto made = make();
        auto* item = made.get();
        items.emplace (key, Entry { std::move (made), pass });
        return item;
    }

    // Ends the pass: those not asked for in it go, but those spare (key, item) keeps; goes (key) hears of each as it goes.
    template <typename Spare, typename Goes>
    void dropUnasked (Spare&& spare, Goes&& goes)
    {
        std::erase_if (items,
                       [&] (auto& entry)
                       {
                           if (entry.second.askedIn == pass || spare (entry.first, *entry.second.item))
                               return false;

                           goes (entry.first);
                           return true;
                       });
        ++pass;
    }

    template <typename Spare>
    void dropUnasked (Spare&& spare)
    {
        dropUnasked (std::forward<Spare> (spare), [] (const Key&) {});
    }

    // Drops, before a pass asks for what it wants, those isWanted (key) says aren't wanted, but those spare (key, item) keeps:
    // the time this takes counts against the pass's budget, as the time the makes after it take. spare is asked only of those
    // not wanted, and may count a drop against a budget of its own (returning true where it runs out).
    template <typename IsWanted, typename Spare>
    void dropUnwanted (IsWanted&& isWanted, Spare&& spare)
    {
        std::erase_if (items, [&] (auto& entry) { return ! isWanted (entry.first) && ! spare (entry.first, *entry.second.item); });
    }

    // Drops those shouldGo (key, item) says, whether in a pass or not: those of items that left the list, in use or not.
    template <typename ShouldGo>
    void dropIf (ShouldGo&& shouldGo)
    {
        std::erase_if (items, [&] (auto& entry) { return shouldGo (entry.first, *entry.second.item); });
    }

    Item* find (const Key& key) const
    {
        const auto found = items.find (key);
        return found != items.end() ? found->second.item.get() : nullptr;
    }

    void erase (const Key& key) { items.erase (key); }
    void clear() { items.clear(); }

private:
    struct Entry
    {
        std::unique_ptr<Item> item;
        std::uint64_t askedIn = 0; // the pass that asked for it last
    };

    using Map = std::unordered_map<Key, Entry, Hash>;
    Map items;
    std::uint64_t pass = 0;

public:
    // Each kept one as a pair of its key and itself, in no order: for (auto [key, item] : kept).
    class Iterator
    {
    public:
        using iterator_category = std::forward_iterator_tag;
        using value_type = std::pair<const Key&, Item&>;
        using difference_type = std::ptrdiff_t;

        explicit Iterator (typename Map::const_iterator at)
            : it (at)
        {
        }

        value_type operator*() const { return { it->first, *it->second.item }; }

        Iterator& operator++()
        {
            ++it;
            return *this;
        }

        bool operator== (const Iterator& other) const { return it == other.it; }

    private:
        typename Map::const_iterator it;
    };

    Iterator begin() const { return Iterator (items.begin()); }
    Iterator end() const { return Iterator (items.end()); }
};
} // namespace phazite::ui
