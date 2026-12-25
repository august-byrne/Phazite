// SPDX-License-Identifier: AGPL-3.0-or-later
// A channel's effects, as the mixer's strips show them (docs/design/mixer.md), each in a slot; and what a device's name does
// there and in the Devices view (DevicesView.h): a click shows the device, a right-click its menu, and a drag moves an effect
// among its neighbours.
#pragma once

#include "DeviceLists.h"
#include "StripRows.h"
#include "model/mixer/MixerModel.h"
#include "ui/components/Controls.h"

#include <functional>
#include <optional>
#include <vector>

namespace phazite::ui
{
class CommandBridge;

// A channel's effects, each a slot of one line: its name (click to show it in the Devices view, where its controls are, Ctrl-
// or Shift-click to select it, right-click for more, drag it up or down to move it), what it does to the sound where a slot
// can draw it (how far it turns it down, an EQ's or a filter's curve) and an on/off switch; and, while its strip is in use
// (setAddShown()), a button that adds one.
class DeviceSlots : public juce::Component,
                    public juce::DragAndDropTarget,
                    private juce::ChangeListener
{
public:
    // Menus show the commands for the selected devices (grouping them into a container, saving a preset).
    DeviceSlots (ProjectContext&, CommandBridge&);
    ~DeviceSlots() override;

    // The track whose devices to show (an empty ID for none), or the master's. Each shows them anew, so call it again
    // for one of another project, even one with the same ID.
    void setTrack (TrackID);
    void setMaster();

    // Shows the devices as they are now: new slots if they changed. Call it when the song changes.
    void refresh();

    // The devices it shows, as the song holds them now; and showing those, read so (as refresh() does): new slots for other
    // devices, and otherwise each slot shown again only where its device, or its switch as a click left it, differs. Whether
    // it made new slots, which its owner lays out again.
    std::vector<DeviceSlot> getChannelDevices() const;
    bool show (const std::vector<DeviceSlot>&);

    // Brings the curves the slots draw up to date with their devices' values, which no change of the song tells of: at its
    // owner's ticks. One that is as it was repaints nothing.
    void updateCurves();

    // Whether the button that adds an effect shows after them: its owner then lays the slots out again.
    void setAddShown (bool);

    // That they stand on a panel's surface (the inspector's), not on a strip's plate, which their switches read against.
    void setOnPanel();

    // With the room for the button that adds an effect, whether it shows or not, so that what its owner has under them stays where
    // it is as the button comes and goes.
    int getPreferredHeight() const;
    void resized() override;
    void paintOverChildren (juce::Graphics&) override; // where a dragged effect would go

    // An effect of these slots, dragged by its name: dropped among them, it moves there.
    bool isInterestedInDragSource (const SourceDetails&) override;
    void itemDragMove (const SourceDetails&) override;
    void itemDragExit (const SourceDetails&) override;
    void itemDropped (const SourceDetails&) override;

private:
    struct Slot;

    ProjectContext& context;
    CommandBridge& commands;
    TrackID track;
    bool master = false, onPanel = false;
    DeviceItems<Slot> slots;
    juce::TextButton addButton; // its words in its middle, as every button that adds something has them
    int dropIndex = -1;         // where a dragged effect would go: before that slot, or after the last; -1 for none

    TrackID getEffectsChannel() const noexcept { return master ? TrackID() : track; } // the master's, by an empty ID
    void showAnew();                                                                  // another channel's devices
    void showSlotMenu (const DeviceSlot&);
    void select (const DeviceSlot&, const juce::ModifierKeys&);      // a click with Ctrl or Shift: in or out of the selection
    int dropIndexAt (juce::Point<int>) const;                        // the slot a drop there goes before
    void changeListenerCallback (juce::ChangeBroadcaster*) override; // the selection changed
};

// What a device's name button says, in a slot or on a strip's line of what comes in: its name, or that it crashed, didn't
// load or still loads, as text, for screen readers and as a tooltip.
struct SlotWords
{
    enum class State
    {
        ready,
        loading,
        failed // it crashed or didn't load: a click loads it again (reloadDevice())
    };

    juce::String text, title, tooltip;
    State state = State::ready;
};

SlotWords describeSlotName (const DeviceSlot&);

// Where a device is, for its menu.
enum class DevicePlace
{
    instrument, // a track's
    effect,     // a channel's
    inContainer // one of a container's devices
};

// A device's menu, as its slot and its panel in the Devices view show it, for the selected devices (this one alone,
// unless it is one of them): Reload for a plug-in that crashed or didn't load, a plug-in's window, On, Automate, moving it among its
// neighbours (it is index of count; left and right where they show in a row, up and down in a strip), and in a container
// into another of its chains, grouping effects (or the instrument with them) into a container or ungrouping one, a preset,
// and Remove; Replace, a submenu of what can take its place, and for an instrument (a chain's too) no moves. changed() runs
// after an edit, so that what shows the device shows it at once. It shows at the pointer, as a right-click's menu does
// (getContextMenuOptions()); makeDeviceMenu() is the menu it shows.
void showDeviceMenu (ProjectContext&, CommandBridge&, const DeviceSlot&, DevicePlace, TrackID track, int index, int count, bool inRow,
                     juce::Component& target, std::function<void()> changed);
juce::PopupMenu makeDeviceMenu (ProjectContext&, CommandBridge&, const DeviceSlot&, DevicePlace, TrackID track, int index, int count,
                                bool inRow, juce::Component& target, std::function<void()> changed);

// A plug-in that crashed (DeviceSlot::crashed) or didn't load (DeviceSlot::didntLoad) reloaded, as its slot's click and its
// menu's Reload do; one that doesn't load then says why, over the target.
void reloadDevice (ProjectContext&, DeviceID, juce::Component& target);
} // namespace phazite::ui
