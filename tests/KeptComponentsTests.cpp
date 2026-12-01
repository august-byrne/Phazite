// SPDX-License-Identifier: AGPL-3.0-or-later
// The components a view keeps by key for what it shows of a long list (src/ui/components/KeptComponents.h), with items that
// are no components: what is kept, made, spared and dropped, and the budget a pass makes within.
#include "TestHelpers.h"
#include "ui/components/KeptComponents.h"

#include <algorithm>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace
{
struct Item
{
    int key = 0;
    bool inUse = false;
    std::vector<std::string>* events = nullptr; // where it says it is destroyed, if anywhere

    ~Item()
    {
        if (events != nullptr)
            events->push_back ("destroyed " + std::to_string (key));
    }
};

using Kept = phazite::ui::KeptComponents<int, Item>;
using phazite::ui::MakingBudget;

// A view's pass: asks for each key wanted, in order, making what it may, then drops the rest but those in use. Returns what
// each key has now, nullptr for one owed to a later pass; made lists the keys made, in the order they were.
std::map<int, Item*> askFor (Kept& kept, const std::vector<int>& wanted, MakingBudget& budget, std::vector<int>& made)
{
    std::map<int, Item*> found;

    for (const auto key : wanted)
        found[key] = kept.keepOrMake (key, budget,
                                      [&]
                                      {
                                          made.push_back (key);
                                          return std::make_unique<Item> (Item { key });
                                      });

    kept.dropUnasked ([] (int, const Item& item) { return item.inUse; });
    return found;
}

// The keys kept, in order.
std::vector<int> keysOf (const Kept& kept)
{
    std::vector<int> keys;

    for (auto [key, item] : kept)
    {
        CHECK (item.key == key);
        keys.push_back (key);
    }

    std::sort (keys.begin(), keys.end());
    return keys;
}

// A budget that allows so many and no more: none of its time is left once it is made.
MakingBudget allowing (int count)
{
    return MakingBudget (0.0, count);
}
} // namespace

TEST_CASE ("A view's kept components stay the same objects, and those no longer wanted go")
{
    Kept kept;
    MakingBudget unlimited;
    std::vector<int> made;

    const auto first = askFor (kept, { 1, 2, 3 }, unlimited, made);
    CHECK (made == std::vector<int> { 1, 2, 3 });
    CHECK (keysOf (kept) == std::vector<int> { 1, 2, 3 });

    const auto second = askFor (kept, { 2, 3, 4 }, unlimited, made);
    CHECK (made == std::vector<int> { 1, 2, 3, 4 }); // 4 alone is made
    CHECK (second.at (2) == first.at (2));
    CHECK (second.at (3) == first.at (3));
    CHECK (second.at (4)->key == 4);
    CHECK (keysOf (kept) == std::vector<int> { 2, 3, 4 });
    CHECK (kept.find (1) == nullptr);
    CHECK (kept.find (3) == first.at (3));

    kept.erase (3);
    CHECK (keysOf (kept) == std::vector<int> { 2, 4 });
    kept.clear();
    CHECK (keysOf (kept).empty());
}

TEST_CASE ("A view's components in use stay out of view until they are no longer")
{
    Kept kept;
    MakingBudget unlimited;
    std::vector<int> made;
    const auto first = askFor (kept, { 1, 2 }, unlimited, made);

    // The second has the keyboard focus, or the mouse pressed on it, as the view scrolls away from it.
    first.at (2)->inUse = true;
    askFor (kept, { 5 }, unlimited, made);
    CHECK (keysOf (kept) == std::vector<int> { 2, 5 });
    CHECK (kept.find (2) == first.at (2));

    // Let go: it goes at the next pass.
    first.at (2)->inUse = false;
    askFor (kept, { 5 }, unlimited, made);
    CHECK (keysOf (kept) == std::vector<int> { 5 });

    // Whatever drops them regardless (their items left the list) drops those in use too.
    kept.find (5)->inUse = true;
    kept.dropIf ([] (int key, const Item&) { return key == 5; });
    CHECK (keysOf (kept).empty());
}

TEST_CASE ("What hears of a component going hears of it before it is destroyed")
{
    Kept kept;
    MakingBudget unlimited;
    std::vector<std::string> events;

    for (const auto key : { 7, 8 })
        kept.keepOrMake (key, unlimited,
                         [&]
                         {
                             auto item = std::make_unique<Item>();
                             item->key = key;
                             item->events = &events;
                             return item;
                         });

    // The pass that made them ends, keeping them; the next asks for none.
    kept.dropUnasked ([] (int, const Item&) { return false; });
    REQUIRE (keysOf (kept) == std::vector<int> { 7, 8 });
    REQUIRE (events.empty());
    kept.dropUnasked ([] (int, const Item&) { return false; }, [&events] (int key) { events.push_back ("goes " + std::to_string (key)); });
    CHECK (keysOf (kept).empty());
    REQUIRE (events.size() == 4);

    // Each one's going is heard just before it is destroyed, in whatever order they go.
    for (size_t i = 0; i < events.size(); i += 2)
    {
        const auto key = events[i].substr (5);
        CHECK (events[i] == "goes " + key);
        CHECK (events[i + 1] == "destroyed " + key);
    }
}

TEST_CASE ("Those no longer wanted go before a pass asks, but those spared, and a budget can spare those it has no time for")
{
    Kept kept;
    MakingBudget unlimited;

    for (const auto key : { 1, 2, 3, 4 })
        kept.keepOrMake (key, unlimited, [key] { return std::make_unique<Item> (Item { key }); });

    kept.find (2)->inUse = true;
    std::vector<int> askedToSpare;
    kept.dropUnwanted ([] (int key) { return key == 4; },
                       [&askedToSpare] (int key, const Item& item)
                       {
                           askedToSpare.push_back (key);
                           return item.inUse;
                       });
    CHECK (keysOf (kept) == std::vector<int> { 2, 4 });
    std::sort (askedToSpare.begin(), askedToSpare.end());
    CHECK (askedToSpare == std::vector<int> { 1, 2, 3 }); // only those not wanted

    // A budget of one drop: the other stays for a later pass.
    for (const auto key : { 5, 6 })
        kept.keepOrMake (key, unlimited, [key] { return std::make_unique<Item> (Item { key }); });

    kept.find (2)->inUse = false;
    auto budget = allowing (1);
    kept.dropUnwanted ([] (int key) { return key == 4 || key == 5; }, [&budget] (int, const Item&) { return ! budget.allowsOneMore(); });
    CHECK (keysOf (kept).size() == 3); // 4, 5 and one of 2 and 6
    CHECK (budget.leftSome());
}

TEST_CASE ("A pass makes what its budget allows, in the order asked, and the rest come at the passes after")
{
    Kept kept;
    std::vector<int> made;
    const std::vector<int> wanted { 4, 2, 9, 1, 3 };

    auto budget = allowing (2);
    auto found = askFor (kept, wanted, budget, made);
    CHECK (made == std::vector<int> { 4, 2 });
    CHECK (found.at (9) == nullptr);
    CHECK (found.at (1) == nullptr);
    CHECK (found.at (3) == nullptr);
    CHECK (budget.leftSome());

    // Those kept cost nothing: the next two are made.
    budget = allowing (2);
    found = askFor (kept, wanted, budget, made);
    CHECK (made == std::vector<int> { 4, 2, 9, 1 });
    CHECK (found.at (3) == nullptr);
    CHECK (budget.leftSome());

    budget = allowing (2);
    askFor (kept, wanted, budget, made);
    CHECK (made == std::vector<int> { 4, 2, 9, 1, 3 });
    CHECK_FALSE (budget.leftSome());
    CHECK (keysOf (kept) == std::vector<int> { 1, 2, 3, 4, 9 });

    // Nothing more to make: nothing is left.
    budget = allowing (0);
    found = askFor (kept, wanted, budget, made);
    CHECK_FALSE (budget.leftSome());
    CHECK (found.at (3) != nullptr);
}

TEST_CASE ("A budget allows so many always, then as many as fit in its time; one without limits allows all")
{
    auto spent = allowing (3);
    CHECK (spent.allowsOneMore());
    CHECK (spent.allowsOneMore());
    CHECK (spent.allowsOneMore());
    CHECK_FALSE (spent.allowsOneMore());
    CHECK (spent.leftSome());

    // An hour is more than this test takes.
    MakingBudget timed (60.0 * 60.0 * 1000.0, 0);

    for (int i = 0; i < 100; ++i)
        CHECK (timed.allowsOneMore());

    CHECK_FALSE (timed.leftSome());

    MakingBudget unlimited;

    for (int i = 0; i < 100; ++i)
        CHECK (unlimited.allowsOneMore());

    CHECK_FALSE (unlimited.leftSome());
}
