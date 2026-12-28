// SPDX-License-Identifier: AGPL-3.0-or-later
#include "DeviceLists.h"
#include "ui/theme/LookAndFeel.h"

#include <algorithm>

namespace phazite::ui
{
juce::var describeEffectDrag (DeviceID device)
{
    return "phazite-effect:" + juce::String ((juce::int64) device.getRaw()); // not user text: a drag's description
}

std::optional<DeviceID> getDraggedEffect (const juce::var& description)
{
    const auto text = description.toString();

    if (! text.startsWith ("phazite-effect:"))
        return {};

    const auto raw = text.fromFirstOccurrenceOf (":", false, false).getLargeIntValue();
    return raw > 0 ? std::optional (DeviceID::fromRaw ((std::uint64_t) raw)) : std::nullopt;
}

int getPlacesMoved (const std::vector<DeviceID>& order, DeviceID device, int insertionIndex)
{
    const auto from = (int) (std::find (order.begin(), order.end(), device) - order.begin());

    if (from == (int) order.size())
        return 0;

    // Before a device after it: the device leaves its place first, so it lands one before.
    const auto to = juce::jlimit (0, (int) order.size() - 1, insertionIndex > from ? insertionIndex - 1 : insertionIndex);
    return to - from;
}

//==============================================================================
EffectNameDrag::EffectNameDrag (juce::Component& nameToDrag, std::function<std::optional<DeviceID>()> carriedNow)
    : name (nameToDrag),
      carried (std::move (carriedNow))
{
    name.addMouseListener (this, false);
}

EffectNameDrag::~EffectNameDrag()
{
    name.removeMouseListener (this);
}

void EffectNameDrag::mouseDrag (const juce::MouseEvent& e)
{
    if (dragged || ! e.mods.isLeftButtonDown() || e.getDistanceFromDragStart() < threshold)
        return;

    const auto device = carried();

    if (! device.has_value())
        return;

    if (auto* container = juce::DragAndDropContainer::findParentDragContainerFor (&name))
    {
        dragged = true;
        container->startDragging (describeEffectDrag (*device), &name, juce::ScaledImage(), true); // out of its view too
    }
}

void EffectNameDrag::mouseUp (const juce::MouseEvent& e)
{
    // Let go away from the name, the name hears no click to forget it.
    if (! name.getLocalBounds().contains (e.getPosition()))
        dragged = false;
}

//==============================================================================
int getDropIndex (const std::vector<juce::Rectangle<int>>& items, int y, int lineHeight, int first)
{
    for (size_t i = 0; i < items.size(); ++i)
    {
        const auto& item = items[i];

        if (y < item.getY() + (lineHeight > 0 ? lineHeight : item.getHeight()) / 2)
            return std::max ((int) i, first);
    }

    return (int) items.size();
}

std::optional<int> getDropLineY (const std::vector<juce::Rectangle<int>>& items, int index, int gap)
{
    if (items.empty())
        return {};

    return juce::isPositiveAndBelow (index, (int) items.size()) ? items[(size_t) index].getY() - gap / 2
                                                                : items.back().getBottom() + gap / 2;
}

void drawDropLine (juce::Graphics& g, const juce::Component& list, int y, int inset)
{
    g.setColour (getPalette (list).accent);
    g.fillRect (inset, y - 1, list.getWidth() - 2 * inset, 2);
}
} // namespace phazite::ui
