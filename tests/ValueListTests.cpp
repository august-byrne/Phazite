// SPDX-License-Identifier: AGPL-3.0-or-later
// The list the song's values hold their items in (model/base/internal/ValueList.h): through any edits it holds what a
// std::vector through the same edits holds, a list edited stays as it was, and two lists are alike exactly where their items
// are, whatever edits made each. immer's own comparison of the list underneath gets some of these wrong, which is why the
// list has one of its own. Two lists that share most of their items are compared by those they don't. And immer's maps, which
// hold the song's values by their IDs: alike exactly where their entries are, and what differs between two found whole.
#include "TestHelpers.h"
#include "model/base/internal/CurveValues.h"
#include "model/base/internal/Immer.h"
#include "model/base/internal/MapChanges.h"
#include "model/base/internal/SectionsValue.h"
#include "model/base/internal/ValueList.h"

#include <algorithm>
#include <cstdint>
#include <functional>
#include <map>
#include <numeric>
#include <optional>
#include <tuple>
#include <utility>
#include <vector>

namespace
{
using phazite::ValueList;

template <typename T>
ValueList<T> listOf (const std::vector<T>& items)
{
    return ValueList<T> (items.begin(), items.end());
}

// Whether a list holds these items, by each way there is to read it.
template <typename T>
bool holds (const ValueList<T>& list, const std::vector<T>& items)
{
    if (list.size() != items.size() || list.empty() != items.empty())
        return false;

    if (! std::equal (items.begin(), items.end(), list.begin(), list.end()))
        return false;

    size_t place = 0;
    auto alike = true;
    immer::for_each (list,
                     [&] (const T& item)
                     {
                         alike = alike && item == items[place] && list[place] == items[place];
                         ++place;
                     });
    return alike && place == items.size() && (items.empty() || (list.front() == items.front() && list.back() == items.back()));
}

// Random edits of a list and of a vector alike, every edit the list has: of a list kept and of one about to go.
template <typename T>
struct RandomLists
{
    using Items = std::vector<T>;

    RandomLists (int seed, std::function<T (int)> makeItem)
        : random (seed),
          make (std::move (makeItem))
    {
    }

    // An item unlike every other.
    T makeNew() { return make (++made); }

    Items makeItems (int most)
    {
        Items items;

        for (auto left = random.nextInt (most + 1); --left >= 0;)
            items.push_back (makeNew());

        return items;
    }

    // A place among the items, or, with past, one past the last too.
    size_t anyPlace (const Items& items, bool past = false) { return (size_t) random.nextInt ((int) items.size() + (past ? 1 : 0)); }

    // The same items in a list come to by other edits: put in one by one, in an order of their own; or, of a long list, others
    // put in and taken out again.
    ValueList<T> makeOtherwise (const Items& items)
    {
        if (items.size() > 12)
        {
            auto list = listOf (items);

            for (int i = 0; i < 3; ++i)
            {
                const auto place = anyPlace (items, true);
                list = list.insert (place, makeNew()).erase (place);
            }

            return list;
        }

        std::vector<size_t> waiting (items.size()), in;
        std::iota (waiting.begin(), waiting.end(), (size_t) 0);
        ValueList<T> list;

        while (! waiting.empty())
        {
            const auto next = waiting.begin() + random.nextInt ((int) waiting.size());
            const auto place = std::lower_bound (in.begin(), in.end(), *next);
            list = list.insert ((size_t) (place - in.begin()), items[*next]);
            in.insert (place, *next);
            waiting.erase (next);
        }

        return list;
    }

    void edit (ValueList<T>& list, Items& items)
    {
        const auto kept = random.nextBool(); // the list as it is, or one about to go, which is edited in place where it can be
        const auto give = [&list] { return std::move (list); };
        const auto item = makeNew();
        const auto place = items.empty() ? (size_t) 0 : anyPlace (items);

        // As many items go as come, so that a long list stays one.
        switch (items.empty() ? 0 : random.nextInt (7))
        {
            case 0:
                items.push_back (item);
                list = kept ? list.push_back (item) : give().push_back (item);
                break;

            case 1:
            {
                const auto at = anyPlace (items, true);
                items.insert (items.begin() + (std::ptrdiff_t) at, item);
                list = kept ? list.insert (at, item) : give().insert (at, item);
                break;
            }

            case 2:
                items[place] = item;
                list = kept ? list.set (place, item) : give().set (place, item);
                break;

            case 3:
            {
                const auto toItem = [&item] (T) { return item; };
                items[place] = item;
                list = kept ? list.update (place, toItem) : give().update (place, toItem);
                break;
            }

            case 4:
            case 5:
                items.erase (items.begin() + (std::ptrdiff_t) place);
                list = kept ? list.erase (place) : give().erase (place);
                break;

            default:
            {
                auto building = list.transient();

                for (auto left = 1 + random.nextInt (4); --left >= 0;)
                {
                    const auto each = makeNew();
                    const auto at = anyPlace (items);

                    switch (random.nextInt (3))
                    {
                        case 0:
                            items.push_back (each);
                            building.push_back (each);
                            break;

                        case 1:
                            items[at] = each;
                            building.set (at, each);
                            break;

                        default:
                            items[at] = each;
                            building.update (at, [&each] (T) { return each; });
                            break;
                    }
                }

                list = kept ? building.persistent() : std::move (building).persistent();
                break;
            }
        }
    }

    juce::Random random;
    std::function<T (int)> make;
    int made = 0;
};

// Whether two lists of unlike items, or of alike ones, are said to be so, asked either way round.
template <typename T>
bool isSaidRight (const ValueList<T>& a, const ValueList<T>& b, bool alike)
{
    return (a == b) == alike && (b == a) == alike && (a != b) != alike;
}

// Lists of up to so many items, each edited so often, compared after every few edits with the same items in lists made
// otherwise and with items that differ at one place. Answers how many of the comparisons immer's own == gets wrong.
template <typename T>
int checkLists (int seed, int lists, int mostItems, int rounds, std::function<T (int)> make)
{
    RandomLists<T> lots (seed, std::move (make));
    auto wrongItems = 0, wrongBefore = 0, wrongAlike = 0, wrongUnlike = 0, wrongByImmer = 0;

    for (int each = 0; each < lists; ++each)
    {
        auto items = lots.makeItems (mostItems);
        auto list = listOf (items);

        for (int round = 0; round < rounds; ++round)
        {
            // The list as it was, which shares its items with the one edited, or shares none, so that the edits have the list
            // their own to edit in place.
            const auto itemsBefore = items;
            const auto before = lots.random.nextBool() ? list : listOf (items);

            for (auto left = 1 + lots.random.nextInt (4); --left >= 0;)
                lots.edit (list, items);

            wrongItems += ! holds (list, items);
            wrongBefore += ! holds (before, itemsBefore);
            wrongAlike += ! isSaidRight (list, before, items == itemsBefore);

            // The same items made whole, an item at a time, and by other edits.
            const auto whole = listOf (items);
            const auto otherwise = lots.makeOtherwise (items);
            auto building = ValueList<T>().transient();

            for (const auto& item : items)
                building.push_back (item);

            wrongAlike += ! isSaidRight (list, whole, true);
            wrongAlike += ! isSaidRight (list, otherwise, true);
            wrongAlike += ! isSaidRight (list, building.persistent(), true);

            // One item another, at each place of a short list, and at a few of a long one.
            const auto places = juce::jmin (12, (int) items.size());

            for (int i = 0; i < places; ++i)
            {
                const auto place = (int) items.size() <= places ? (size_t) i : lots.anyPlace (items);
                const auto other = lots.makeNew();
                const auto otherWhole = whole.set (place, other);
                wrongUnlike += ! isSaidRight (list, otherWhole, false);
                wrongUnlike += ! isSaidRight (list, list.set (place, other), false);
                wrongUnlike += ! isSaidRight (list, otherwise.set (place, other), false);
                wrongAlike += ! isSaidRight (otherWhole, list.set (place, other), true);
                wrongByImmer += list.impl().equals (otherWhole.impl());
            }
        }
    }

    CHECK (wrongItems == 0);
    CHECK (wrongBefore == 0);
    CHECK (wrongAlike == 0);
    CHECK (wrongUnlike == 0);
    return wrongByImmer;
}

phazite::DeviceID makeID (int number)
{
    return phazite::DeviceID::fromRaw ((std::uint64_t) number);
}

phazite::PointValue makePoint (int number)
{
    return { phazite::BeatPosition::fromBeats (number * 0.25), 0.5f, 0.0f, (std::uint64_t) number };
}

phazite::SectionValue makeSection (int number)
{
    phazite::SectionValue section;
    section.id = phazite::SectionID::fromRaw ((std::uint64_t) number);
    section.name = "Section " + juce::String (number);
    return section;
}

// An item that counts how often two are compared.
struct Counted
{
    int number = 0;

    static inline int compared = 0;

    bool operator== (const Counted& other) const
    {
        ++compared;
        return number == other.number;
    }
};
} // namespace

TEST_CASE ("A list of the song's holds what a vector through the same edits holds, and is alike to another exactly where their "
           "items are, whatever made each")
{
    // As the song holds them: IDs, 32 to a leaf of the list; a curve's points, 8; and sections, 4 as a clip's notes are, which
    // hold text. Short lists, where immer's own comparison is wrong, and long ones, of leaves within leaves.
    SUBCASE ("Short lists")
    {
        const auto wrongByImmer = checkLists<phazite::DeviceID> (20261225, 30, 40, 20, makeID)
                                  + checkLists<phazite::PointValue> (20261226, 60, 12, 20, makePoint)
                                  + checkLists<phazite::SectionValue> (20261227, 60, 10, 20, makeSection);

        // Lists immer's == gets wrong are among them. Should this fail with a newer immer, its == may be right at last:
        // ValueList.h's reason for one of its own.
        CHECK (wrongByImmer > 0);
    }

    SUBCASE ("Long lists")
    {
        checkLists<phazite::DeviceID> (20261228, 3, 3000, 12, makeID);
        checkLists<phazite::PointValue> (20261229, 4, 600, 12, makePoint);
    }
}

TEST_CASE ("Two lists of the song's that share most of their items are compared by those they don't share")
{
    std::vector<Counted> items;

    for (int i = 0; i < 10000; ++i)
        items.push_back ({ i });

    const auto list = listOf (items);
    const auto countCompared = [] (const auto& a, const auto& b, bool alike)
    {
        Counted::compared = 0;
        CHECK ((a == b) == alike);
        return Counted::compared;
    };

    // One list: none. One item set: its leaf's (64 of so small an item). One put in and taken out again: a few leaves', though
    // the leaves after it stand at other places in the tree.
    CHECK (countCompared (list, ValueList<Counted> (list), true) == 0);
    CHECK (countCompared (list, list.set (5000, { -1 }), false) <= 64);
    CHECK (countCompared (list, list.set (5000, { 5000 }), true) <= 64);
    CHECK (countCompared (list, list.insert (5000, { -1 }).erase (5000), true) <= 1000);
    CHECK (countCompared (list, list.push_back ({ -1 }).erase (10000), true) <= 64);

    // Of another length: none.
    CHECK (countCompared (list, list.push_back ({ -1 }), false) == 0);
}

TEST_CASE ("immer's maps are alike exactly where their entries are, and what differs between two is found whole, whatever edits made "
           "each")
{
    // By keys whose hashes are their own, as those of the song's maps by ID are, and among them a few that share a hash, as two
    // of its parameters could.
    struct Hash
    {
        size_t operator() (int key) const { return key < 20 ? (size_t) key % 5 : std::hash<int>() (key); }
    };

    const auto check = [] (int seed, int keys, int rounds)
    {
        using Map = immer::map<int, int, Hash>;
        using Entries = std::map<int, int>;
        juce::Random random (seed);

        const auto make = [&random] (const Entries& entries)
        {
            // In an order of its own, through a map that also held others.
            std::vector<std::pair<int, int>> order (entries.begin(), entries.end());

            for (size_t i = order.size(); i > 1; --i)
                std::swap (order[i - 1], order[(size_t) random.nextInt ((int) i)]);

            Map made;

            for (int other = 1000; other < 1010; ++other)
                made = made.set (other, other);

            auto building = made.transient();

            for (const auto& [key, value] : order)
                building.set (key, value);

            for (int other = 1000; other < 1010; ++other)
                building.erase (other);

            return building.persistent();
        };

        const auto findDifferences = [] (const Entries& before, const Entries& after)
        {
            std::map<int, std::pair<std::optional<int>, std::optional<int>>> differences;

            for (const auto& [key, value] : before)
                if (const auto now = after.find (key); now == after.end())
                    differences[key] = { value, std::nullopt };
                else if (now->second != value)
                    differences[key] = { value, now->second };

            for (const auto& [key, value] : after)
                if (before.find (key) == before.end())
                    differences[key] = { std::nullopt, value };

            return differences;
        };

        auto wrongAlike = 0, wrongChanges = 0, wrongMoves = 0;

        for (int round = 0; round < rounds; ++round)
        {
            Entries entries;
            Map edited;
            auto kept = edited;
            auto keptEntries = entries;

            for (int edit = 0; edit < 40; ++edit)
            {
                const auto key = random.nextInt (keys);

                if (random.nextInt (3) == 0)
                {
                    entries.erase (key);
                    edited = random.nextBool() ? edited.erase (key) : std::move (edited).erase (key);
                }
                else
                {
                    entries[key] = random.nextInt (3);
                    edited = random.nextBool() ? edited.set (key, entries[key]) : std::move (edited).set (key, entries[key]);
                }

                const auto other = make (entries);
                wrongAlike += ! (edited == other) || ! (other == edited);
                wrongAlike += (edited == kept) != (entries == keptEntries) || (kept == edited) != (entries == keptEntries);
                wrongChanges += ! phazite::findMapChanges (edited, other).empty();

                for (const auto& [from, to, fromEntries, toEntries] :
                     { std::tuple (kept, edited, keptEntries, entries), std::tuple (other, kept, entries, keptEntries) })
                {
                    const auto changes = phazite::findMapChanges (from, to);
                    auto expected = findDifferences (fromEntries, toEntries);

                    for (const auto& change : changes)
                        if (const auto found = expected.find (change.key);
                            found != expected.end() && found->second == std::pair (change.before, change.after))
                            expected.erase (found);
                        else
                            ++wrongChanges;

                    wrongChanges += (int) expected.size();
                    wrongMoves += ! (phazite::withMapChanges (from, changes, phazite::ChangeDirection::forward) == to);
                    wrongMoves += ! (phazite::withMapChanges (to, changes, phazite::ChangeDirection::back) == from);
                }

                if (random.nextInt (8) == 0)
                {
                    kept = edited;
                    keptEntries = entries;
                }
            }
        }

        CHECK (wrongAlike == 0);
        CHECK (wrongChanges == 0);
        CHECK (wrongMoves == 0);
    };

    check (20261225, 12, 60);
    check (20261226, 40, 20);
    check (20261227, 200, 5);
}
