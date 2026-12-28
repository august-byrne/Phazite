// SPDX-License-Identifier: AGPL-3.0-or-later
// What the lists of a channel's devices share, one device under another: a strip's slots (DeviceSlots.h), the Devices
// view's column and a container's chains in it (DevicesView.h, ContainerEditor.h). Each device's component, kept by the
// device's ID; an effect's name dragged to move it; and where a drop of it goes among its neighbours, and the line that
// shows where meanwhile.
#pragma once

#include "model/mixer/MixerModel.h"
#include "ui/components/KeptComponents.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

namespace phazite::ui
{
// The components of a list of devices, one for each, in the devices' order, kept by their IDs (KeptComponents.h): a device
// that stays keeps its component wherever it moves, one new to the list has one made, and one gone, its component goes.
template <typename Item>
class DeviceItems
{
public:
    // Shows the devices as they are now: show (Item&, const DeviceSlot&) for each kept one, make (const DeviceSlot&) for each
    // new one (a std::unique_ptr<Item>, shown as it is made, which make adds to the list's component). Whether the devices
    // changed (added, removed or moved), which their owner then lays out again.
    template <typename Make, typename Show>
    bool show (const std::vector<DeviceSlot>& devices, Make&& make, Show&& showKept)
    {
        MakingBudget all; // a list of a channel's devices is short: each made at once
        std::vector<Item*> now;
        std::vector<DeviceID> ids;

        for (const auto& device : devices)
        {
            auto made = false;
            auto* item = kept.keepOrMake (device.id, all,
                                          [&]
                                          {
                                              made = true;
                                              return make (device);
                                          });

            if (! made)
                showKept (*item, device);

            now.push_back (item);
            ids.push_back (device.id);
        }

        kept.dropUnasked ([] (const DeviceID&, const Item&) { return false; });
        items = std::move (now);
        const auto changed = ids != order;
        order = std::move (ids);
        return changed;
    }

    // Takes every item away, for a list of another channel or project, whose devices may have the same IDs.
    void clear()
    {
        items.clear();
        order.clear();
        kept.clear();
    }

    const std::vector<DeviceID>& getOrder() const noexcept { return order; }
    int size() const noexcept { return (int) items.size(); }
    bool isEmpty() const noexcept { return items.empty(); }
    Item* operator[] (int index) const { return items[(size_t) index]; }
    Item* getLast() const { return items.back(); }
    Item* find (DeviceID id) const { return kept.find (id); }

    auto begin() const { return items.begin(); }
    auto end() const { return items.end(); }

private:
    KeptComponents<DeviceID, Item> kept;
    std::vector<Item*> items;    // in the devices' order
    std::vector<DeviceID> order; // their IDs
};

//==============================================================================
// What an effect dragged by its name carries, from a mixer slot, a line of the Devices view's column or of a container's
// chain, which a drop among its neighbours moves it to; and how many places a drop moves it, from where it is in an order to
// before the device at an insertion index (the order's size: after the last), 0 for none.
juce::var describeEffectDrag (DeviceID);
std::optional<DeviceID> getDraggedEffect (const juce::var& description);
int getPlacesMoved (const std::vector<DeviceID>& order, DeviceID, int insertionIndex);

// A drag on an effect's name, past a few pixels, carries it (describeEffectDrag()) through the drag container around the
// name, to another place among its neighbours, there or in the other view that shows them (the mixer's strip, the Devices
// view's column): the device the name shows now, unless carried() gives none (a frozen one).
// The click the name hears as the drag ends there is no click: the name's click asks endsDrag() first.
class EffectNameDrag : private juce::MouseListener
{
public:
    EffectNameDrag (juce::Component& name, std::function<std::optional<DeviceID>()> carried);
    ~EffectNameDrag() override;

    // Whether the click the name hears ends a drag of it (and then forgets the drag).
    bool endsDrag() { return std::exchange (dragged, false); }

    static constexpr int threshold = 5; // pixels a press on a name moves before it carries the device

private:
    juce::Component& name;
    const std::function<std::optional<DeviceID>()> carried;
    bool dragged = false; // the name dragged since the mouse went down

    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
};

// Where a drop of an effect at a height goes among the items of a list, one under another (their bounds, top to bottom):
// before the first whose line's middle is below it (an item's line: its top lineHeight pixels, where it shows more under its
// name; all of it with 0), never before first (after an instrument, which stays first); after the last (their count) below
// them all.
int getDropIndex (const std::vector<juce::Rectangle<int>>& items, int y, int lineHeight, int first = 0);

// The height of the line that shows where a drop goes, at that index: in the middle of the gap before that item, or of the
// one after the last; none among no items.
std::optional<int> getDropLineY (const std::vector<juce::Rectangle<int>>& items, int index, int gap);

// The bounds of a list's items, as those functions take them.
template <typename Items>
std::vector<juce::Rectangle<int>> getItemBounds (const Items& items)
{
    std::vector<juce::Rectangle<int>> bounds;

    for (const auto* item : items)
        bounds.push_back (item->getBounds());

    return bounds;
}

// That line across a list, less an inset at each end, in the accent colour.
void drawDropLine (juce::Graphics&, const juce::Component& list, int y, int inset = 0);
} // namespace phazite::ui
