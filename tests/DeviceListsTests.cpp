// SPDX-License-Identifier: AGPL-3.0-or-later
// What the lists of a channel's devices share (src/ui/mixer/DeviceLists.h), by value: a component for each device, kept by
// its ID; where a dragged effect lands among the items, and where the line that shows it goes. Their mouse drags are in
// DevicesViewTests.cpp, on the column, a strip and a container's chains.
#include "TestHelpers.h"
#include "ui/mixer/DeviceLists.h"

#include <cstdint>
#include <memory>
#include <vector>

namespace
{
phazite::DeviceSlot makeDevice (std::uint64_t id, const char* name)
{
    return { .id = phazite::DeviceID::fromRaw (id), .name = name };
}

// A list's item, which counts the times it is shown again.
struct Item : public juce::Component
{
    explicit Item (const phazite::DeviceSlot& device)
        : shown (device)
    {
    }

    phazite::DeviceSlot shown;
    int shownAgain = 0;
};

struct List
{
    phazite::ui::DeviceItems<Item> items;
    int made = 0;

    bool show (const std::vector<phazite::DeviceSlot>& devices)
    {
        return items.show (
            devices,
            [this] (const phazite::DeviceSlot& device)
            {
                ++made;
                return std::make_unique<Item> (device);
            },
            [] (Item& item, const phazite::DeviceSlot& device)
            {
                item.shown = device;
                ++item.shownAgain;
            });
    }

    juce::StringArray getNames() const
    {
        juce::StringArray names;

        for (const auto* item : items)
            names.add (item->shown.name);

        return names;
    }
};
} // namespace

TEST_CASE ("A list of devices keeps each device's item wherever it moves, makes one for a device added and drops a device's gone")
{
    const auto eq = makeDevice (1, "EQ"), compressor = makeDevice (2, "Compressor"), reverb = makeDevice (3, "Reverb");
    List list;

    CHECK (list.show ({ eq, compressor }));
    CHECK (list.made == 2);
    CHECK (list.getNames().joinIntoString (",") == "EQ,Compressor");
    auto* eqItem = list.items.find (eq.id);
    REQUIRE (eqItem != nullptr);

    // The same devices: nothing made, nothing changed, each shown again.
    CHECK_FALSE (list.show ({ eq, compressor }));
    CHECK (list.made == 2);
    CHECK (eqItem->shownAgain == 1);

    // Moved, and one added: the EQ's item is the same, and only the reverb's is made.
    CHECK (list.show ({ compressor, reverb, eq }));
    CHECK (list.made == 3);
    CHECK (list.items.find (eq.id) == eqItem);
    CHECK (list.items[2] == eqItem);
    CHECK (list.getNames().joinIntoString (",") == "Compressor,Reverb,EQ");
    const std::vector movedOrder { compressor.id, reverb.id, eq.id };
    CHECK (list.items.getOrder() == movedOrder);

    // Removed: its item goes.
    CHECK (list.show ({ compressor, eq }));
    CHECK (list.items.find (reverb.id) == nullptr);
    CHECK (list.items.size() == 2);
    CHECK (list.items.getLast() == eqItem);

    // Another channel's: every item made again, even for the same IDs.
    list.items.clear();
    CHECK (list.items.isEmpty());
    CHECK (list.show ({ compressor, eq }));
    CHECK (list.made == 5);
}

TEST_CASE ("A dragged effect lands before the item whose line's middle is below the pointer, never before an instrument that stays first")
{
    using phazite::ui::getDropIndex;

    // Three lines of 24 pixels, 2 apart; the first taller, showing more under its name.
    const std::vector<juce::Rectangle<int>> items { { 0, 0, 100, 50 }, { 0, 52, 100, 24 }, { 0, 78, 100, 24 } };

    // By the middle of each one's line (its top 24 pixels).
    CHECK (getDropIndex (items, 0, 24) == 0);
    CHECK (getDropIndex (items, 11, 24) == 0);
    CHECK (getDropIndex (items, 12, 24) == 1);
    CHECK (getDropIndex (items, 63, 24) == 1);
    CHECK (getDropIndex (items, 64, 24) == 2);
    CHECK (getDropIndex (items, 90, 24) == 3); // after the last
    CHECK (getDropIndex (items, 500, 24) == 3);

    // By the middle of the whole of each.
    CHECK (getDropIndex (items, 20, 0) == 0);
    CHECK (getDropIndex (items, 25, 0) == 1);

    // After the chain's instrument, at least.
    CHECK (getDropIndex (items, 0, 24, 1) == 1);
    CHECK (getDropIndex (items, 90, 24, 1) == 3);

    CHECK (getDropIndex ({}, 10, 24) == 0);
}

TEST_CASE ("The line that shows where a dragged effect lands is in the middle of the gap before that item, or after the last")
{
    using phazite::ui::getDropLineY;

    const std::vector<juce::Rectangle<int>> items { { 0, 0, 100, 24 }, { 0, 28, 100, 24 } };
    CHECK (getDropLineY (items, 0, 4) == -2);
    CHECK (getDropLineY (items, 1, 4) == 26);
    CHECK (getDropLineY (items, 2, 4) == 54); // after the last
    CHECK_FALSE (getDropLineY ({}, 0, 4).has_value());
}

TEST_CASE ("An effect dragged by its name carries its ID, and a drop moves it as many places as it lands from where it is")
{
    using phazite::ui::getPlacesMoved;

    const auto id = phazite::DeviceID::fromRaw (42);
    CHECK (phazite::ui::getDraggedEffect (phazite::ui::describeEffectDrag (id)) == id);
    CHECK_FALSE (phazite::ui::getDraggedEffect ("a sound.wav").has_value());

    const std::vector order { phazite::DeviceID::fromRaw (1), phazite::DeviceID::fromRaw (2), phazite::DeviceID::fromRaw (3) };
    CHECK (getPlacesMoved (order, order[0], 3) == 2);  // after the last
    CHECK (getPlacesMoved (order, order[2], 0) == -2); // before the first
    CHECK (getPlacesMoved (order, order[1], 2) == 0);  // before the one after it: where it is
    CHECK (getPlacesMoved (order, order[1], 1) == 0);
    CHECK (getPlacesMoved (order, id, 0) == 0); // not among them
}
