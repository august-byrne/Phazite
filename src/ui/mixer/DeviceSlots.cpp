// SPDX-License-Identifier: AGPL-3.0-or-later
#include "DeviceSlots.h"
#include "StripParts.h"
#include "model/arrangement/SongSelection.h"
#include "model/automation/AutomationModel.h"
#include "model/mixer/ContainerModel.h"
#include "model/project/ProjectContext.h"
#include "ui/components/PowerSwitch.h"
#include "ui/devices/DeviceMenus.h"
#include "ui/input/CommandUI.h"
#include "ui/theme/ButtonRole.h"
#include "ui/theme/LookAndFeel.h"
#include "ui/theme/Popups.h"
#include "ui/theme/TrackHue.h"

#include <PhaziteText/ui-components.h>
#include <PhaziteText/ui-mixer.h>

#include <algorithm>
#include <cmath>

namespace phazite::ui
{
namespace words = ::phazite::text::ui::mixer;

using namespace strip;

namespace
{
    // A device's slot's tooltip: what a click shows, the sidechain it (or a device in it) listens to, and what its menu does.
    juce::String describeSlot (const DeviceSlot& device, bool effect)
    {
        namespace tips = words::deviceSlots::slotTooltips;
        const auto& sidechain = device.sidechain.name;

        if (! device.sidechain.track.isValid())
        {
            if (device.opensWindow)
                return effect ? tips::showsWindowEffect : tips::showsWindowInstrument;

            return effect ? tips::showsWholeEffect : tips::showsWholeInstrument;
        }

        if (device.isContainer)
        {
            if (device.opensWindow)
                return effect ? tips::showsWindowEffectListensInside (sidechain) : tips::showsWindowInstrumentListensInside (sidechain);

            return effect ? tips::showsWholeEffectListensInside (sidechain) : tips::showsWholeInstrumentListensInside (sidechain);
        }

        if (device.opensWindow)
            return effect ? tips::showsWindowEffectListens (sidechain) : tips::showsWindowInstrumentListens (sidechain);

        return effect ? tips::showsWholeEffectListens (sidechain) : tips::showsWholeInstrumentListens (sidechain);
    }

    // How far a device turns the sound down now, hanging from the top between its slot's name and switch, as mixers show it beside
    // a compressor (roadmap step 2.17): the device's own reading (devices/core/FallingValue.h), at each tick of the displays'
    // ticker, repainted only when it moves.
    struct ReductionMeter : public ValueMeter,
                            private DisplayTicker::Display
    {
        explicit ReductionMeter (DeviceHandle handle)
            : ValueMeter (words::deviceSlots::gainReduction, 0.0f, reductionMeterRange, Fill::fromTop),
              DisplayTicker::Display (static_cast<juce::Component&> (*this)),
              device (std::move (handle))
        {
        }

        // Whether the device turns the sound down, and so shows one.
        static bool isShownFor (const DeviceHandle& handle)
        {
            const auto* processor = handle.getProcessor<devices::Processor>();
            return processor != nullptr && processor->getGainReduction() != nullptr;
        }

        void tick() override
        {
            const auto* processor = device.getProcessor<devices::Processor>();
            const auto* reduction = processor != nullptr ? processor->getGainReduction() : nullptr;
            update (reduction != nullptr ? std::round (reduction->get() * 4.0f) / 4.0f : 0.0f); // a quarter of a decibel
        }

        const DeviceHandle device;
    };
} // namespace

//==============================================================================
// A device, on one line (the owner, 2026-10-30: the mixer lists devices, the Devices view controls them): an on/off
// switch, its name, which shows it in the Devices view (right-click for more), and how far it turns the sound down if it
// does.
struct DeviceSlots::Slot : public juce::Component
{
    Slot (DeviceSlots& o, const DeviceSlot& device)
        : owner (o),
          shown (device)
    {
        showReductionMeter();

        nameButton.onClickedWith = [this] (const juce::ModifierKeys& mods)
        {
            if (nameDrag != nullptr && nameDrag->endsDrag()) // a drag that moved it, let go over its name
                return;

            if (mods.isPopupMenu())
                owner.showSlotMenu (shown);
            else if (mods.isCommandDown() || mods.isShiftDown())
                owner.select (shown, mods);
            else if (shown.crashed || shown.didntLoad)
                reloadDevice (owner.context, shown.id, *this);
            else
                showDevice (owner.context, owner.commands, shown);
        };

        power.setTooltip (words::shared::turnsTheDeviceOn);
        power.onClick = [this] { setDeviceOn (owner.context, shown.id, power.getToggleState()); };

        // An effect moves by a drag on its name, up or down among the channel's effects.
        if (owner.kind == Kind::effects)
            nameDrag =
                std::make_unique<EffectNameDrag> (nameButton, [this] { return shown.frozen ? std::nullopt : std::optional (shown.id); });

        addAndMakeVisible (nameButton);

        // An instrument has no switch: its track's switch mutes it (the owner, 2026-11-01).
        if (owner.kind == Kind::effects)
            addAndMakeVisible (power);

        show (device);
    }

    // Its name and switch, as they are now.
    void show (const DeviceSlot& device)
    {
        shown = device;

        // A plug-in that crashed says so, and reloads at a click (design section 19).
        if (device.crashed)
        {
            nameButton.setButtonText (words::deviceSlots::crashed::name (device.name));
            nameButton.setTitle (words::deviceSlots::crashed::title (device.name));
            nameButton.setTooltip (words::deviceSlots::crashed::tooltip);
            nameButton.setColour (juce::TextButton::textColourOffId, getPalette (*this).danger);
            power.setToggleState (device.isOn, juce::dontSendNotification);
            power.setEnabled (true);
            nameButton.setAlpha (1.0f);
            repaint();
            return;
        }

        // One whose load ended without it for another reason (its helper didn't start, it took too long) says so as a crashed
        // one does, with why, and loads again at a click.
        if (device.didntLoad)
        {
            nameButton.setButtonText (words::deviceSlots::didntLoad::name (device.name));
            nameButton.setTitle (words::deviceSlots::didntLoad::title (device.name));
            nameButton.setTooltip (words::deviceSlots::didntLoad::tooltip (device.whyNotLoaded));
            nameButton.setColour (juce::TextButton::textColourOffId, getPalette (*this).danger);
            power.setToggleState (device.isOn, juce::dontSendNotification);
            power.setEnabled (true);
            nameButton.setAlpha (1.0f);
            repaint();
            return;
        }

        // One still loading in the background says so (known bug 166): it plays once it has loaded, silent meanwhile.
        if (device.loading)
        {
            nameButton.setButtonText (words::deviceSlots::loading::name (device.name));
            nameButton.setTitle (words::deviceSlots::loading::title (device.name));
            nameButton.setTooltip (words::deviceSlots::loading::tooltip);
            nameButton.setColour (juce::TextButton::textColourOffId, getPalette (*this).textMuted);
            power.setToggleState (device.isOn, juce::dontSendNotification);
            power.setEnabled (! device.frozen);
            nameButton.setAlpha (1.0f);
            repaint();
            return;
        }

        nameButton.removeColour (juce::TextButton::textColourOffId);
        nameButton.setButtonText (device.name);
        nameButton.setTitle (device.name);

        nameButton.setTooltip (device.frozen ? juce::String (words::shared::frozen) : describeSlot (device, owner.kind == Kind::effects));
        power.setToggleState (device.isOn, juce::dontSendNotification);

        // A frozen device's sound is in its track's file: its switch is off until the track is unfrozen.
        power.setEnabled (! device.frozen);
        nameButton.setAlpha (device.frozen ? FrozenTint::frozenDevice : 1.0f);
        repaint();
    }

    // How far its device turns the sound down, if it does: known once what plays the song plays the device, so a slot made
    // before that (its device just added, the song not yet played) gets its meter as it is shown again later. A device keeps
    // its type, and so the meter it has.
    void showReductionMeter()
    {
        if (reductionMeter != nullptr)
            return;

        if (auto handle = getDeviceHandle (owner.context, shown.id); ReductionMeter::isShownFor (handle))
        {
            reductionMeter = std::make_unique<ReductionMeter> (std::move (handle));
            addAndMakeVisible (*reductionMeter);
            resized();
        }
    }

    // The theme's colours, for a device that crashed or still loads: shown again only as its device changes otherwise.
    void lookAndFeelChanged() override { show (shown); }

    // A selected device, behind its controls; and along its left edge, the colour of the track its sidechain listens to (a
    // container's, that of one of its devices).
    void paint (juce::Graphics& g) override
    {
        if (owner.context.getSongSelection().isSelected (shown.id))
        {
            g.setColour (getPalette (*this).accent.withAlpha (selectionWash));
            g.fillRoundedRectangle (getLocalBounds().toFloat(), cornerRadius);
        }

        if (shown.sidechain.track.isValid())
        {
            g.setColour (getTrackHue (shown.sidechain.colour, *this));
            g.fillRect (getLocalBounds().removeFromLeft (strip::sidechainStripeWidth));
        }
    }

    void resized() override
    {
        // The switch at the right edge, in the same column in every slot whatever else the slot shows; how far the device
        // turns the sound down between it and the name.
        auto area = getLocalBounds();

        if (power.isVisible())
            power.setBounds (area.removeFromRight (slotPowerWidth));

        if (reductionMeter != nullptr)
            reductionMeter->setBounds (area.removeFromRight (reductionMeterWidth).reduced (0, 2));

        nameButton.setBounds (area.withTrimmedRight (2));
    }

    DeviceSlots& owner;
    DeviceSlot shown;
    MenuButton nameButton;
    std::unique_ptr<EffectNameDrag> nameDrag;       // an effect's, moved by its name
    PowerSwitch power;                              // an effect's
    std::unique_ptr<ReductionMeter> reductionMeter; // a device's that turns the sound down
};

//==============================================================================
DeviceSlots::DeviceSlots (Kind k, ProjectContext& projectContext, CommandBridge& bridge)
    : kind (k),
      context (projectContext),
      commands (bridge)
{
    setTitle (kind == Kind::instrument ? words::deviceSlots::instrument : words::deviceSlots::effects);
    setButtonIntent (addButton, ButtonIntent::add);
    addButton.onClick = [this] { showAddMenu(); };
    addAndMakeVisible (addButton);
    updateAddButton();
    context.getSongSelection().addChangeListener (this);
}

DeviceSlots::~DeviceSlots()
{
    context.getSongSelection().removeChangeListener (this);
}

void DeviceSlots::setTrack (TrackID newTrack)
{
    track = newTrack;
    master = false;
    showAnew();
}

void DeviceSlots::setMaster()
{
    track = {};
    master = true;
    showAnew();
}

void DeviceSlots::showAnew()
{
    // Another channel's devices, or another project's, whose IDs may be the same: every slot made again.
    slots.clear();
    shownNeed = -1;

    if (! show (getChannelDevices()))
        resized();
}

std::vector<DeviceSlot> DeviceSlots::getChannelDevices() const
{
    if (! master && ! track.isValid())
        return {};

    if (kind == Kind::effects)
        return getEffects (context, getEffectsChannel());

    if (const auto instrument = getInstrument (context, track))
        return { *instrument };

    return {};
}

void DeviceSlots::refresh()
{
    show (getChannelDevices());
}

bool DeviceSlots::show (const std::vector<DeviceSlot>& devices)
{
    // A slot for each device (added, removed or moved here or elsewhere, or by undo), kept while its device is here. A kept
    // slot shows its device again where it differs, or where its switch turned itself as it was clicked, before the song
    // told of it.
    const auto changed = slots.show (
        devices,
        [this] (const DeviceSlot& device)
        {
            auto slot = std::make_unique<Slot> (*this, device);
            addAndMakeVisible (*slot);
            return slot;
        },
        [] (Slot& slot, const DeviceSlot& device)
        {
            if (slot.shown != device || slot.power.getToggleState() != device.isOn)
                slot.show (device);

            slot.showReductionMeter();
        });

    if (changed)
        shownNeed = -1;

    updateAddButton();

    if (changed)
        resized();

    return changed;
}

void DeviceSlots::refreshNeed()
{
    if (kind == Kind::instrument && slots.isEmpty())
        updateAddButton();
}

void DeviceSlots::updateAddButton()
{
    if (kind == Kind::effects)
    {
        addButton.setButtonText (words::deviceSlots::addEffect);
        addButton.setTooltip (words::shared::addEffectTip);
        addButton.setEnabled (master ? context.hasProject() : track.isValid());
        return;
    }

    // A track has one instrument: the button shows while it has none, and asks for one, tinted, while the track has
    // notes that make no sound without it.
    const auto channel = getChannel (context, track);
    addButton.setVisible (slots.isEmpty());
    addButton.setEnabled (canHoldInstrument (context, track));

    if (const auto need = channel.has_value() && channel->needsInstrument ? 1 : 0; need != shownNeed)
    {
        shownNeed = need;
        const auto& p = getPalette (*this);
        addButton.setButtonText (need == 1 ? words::deviceSlots::chooseInstrument : words::deviceSlots::addInstrument);
        addButton.setTooltip (need == 1 ? words::shared::needsInstrumentTip : words::shared::addInstrumentTip);
        addButton.setColour (juce::TextButton::buttonColourId, need == 1 ? p.surfaceRaised.interpolatedWith (p.warning, attentionTint)
                                                                         : juce::Colours::transparentBlack); // clear, as other buttons
    }
}

void DeviceSlots::lookAndFeelChanged()
{
    shownNeed = -1; // the theme's colors
    updateAddButton();
}

int DeviceSlots::getPreferredHeight() const
{
    return (addButton.isVisible() ? buttonHeight : 0) + slots.size() * (slotNameHeight + Space::xs);
}

void DeviceSlots::resized()
{
    auto area = getLocalBounds();

    for (auto* slot : slots)
    {
        slot->setBounds (area.removeFromTop (slotNameHeight));
        area.removeFromTop (Space::xs);
    }

    addButton.setBounds (area.removeFromTop (buttonHeight));
}

void DeviceSlots::paintOverChildren (juce::Graphics& g)
{
    // Where a dragged effect would go: a line between the slots.
    if (dropIndex >= 0)
        if (const auto y = getDropLineY (getItemBounds (slots), dropIndex, Space::xs))
            drawDropLine (g, *this, *y);
}

bool DeviceSlots::isInterestedInDragSource (const SourceDetails& details)
{
    const auto effect = getDraggedEffect (details.description);
    return kind == Kind::effects && effect.has_value() && slots.find (*effect) != nullptr;
}

int DeviceSlots::dropIndexAt (juce::Point<int> position) const
{
    return getDropIndex (getItemBounds (slots), position.y, 0); // by each slot's middle
}

void DeviceSlots::itemDragMove (const SourceDetails& details)
{
    if (const auto index = dropIndexAt (details.localPosition); index != dropIndex)
    {
        dropIndex = index;
        repaint();
    }
}

void DeviceSlots::itemDragExit (const SourceDetails&)
{
    dropIndex = -1;
    repaint();
}

void DeviceSlots::itemDropped (const SourceDetails& details)
{
    const auto index = dropIndexAt (details.localPosition);
    dropIndex = -1;
    repaint();

    if (const auto effect = getDraggedEffect (details.description))
        if (const auto places = getPlacesMoved (slots.getOrder(), *effect, index); places != 0)
        {
            moveEffect (context, *effect, places);
            refresh(); // at once, before the song's change comes
        }
}

void DeviceSlots::showAddMenu()
{
    if (kind == Kind::instrument)
        showInstrumentMenu (context, track, addButton);
    else if (master || track.isValid())
        showEffectMenu (context, getEffectsChannel(), addButton);
}

void DeviceSlots::select (const DeviceSlot& device, const juce::ModifierKeys& mods)
{
    auto& selection = context.getSongSelection();

    if (mods.isCommandDown() && selection.isSelected (device.id))
        selection.remove (device.id);
    else
        selection.add (device.id);
}

void DeviceSlots::changeListenerCallback (juce::ChangeBroadcaster*)
{
    for (auto* slot : slots)
        slot->repaint();
}

void DeviceSlots::showSlotMenu (const DeviceSlot& device)
{
    const auto& order = slots.getOrder();
    const auto index = (int) (std::find (order.begin(), order.end(), device.id) - order.begin());
    const juce::Component::SafePointer<DeviceSlots> safeThis (this);

    showDeviceMenu (context, commands, device, kind == Kind::instrument ? DevicePlace::instrument : DevicePlace::effect, track, index,
                    (int) order.size(), false, *this,
                    [safeThis]
                    {
                        if (safeThis != nullptr)
                            safeThis->refresh();
                    });
}

//==============================================================================
void reloadDevice (ProjectContext& context, DeviceID device, juce::Component& target)
{
    // In the background (known bug 166): what shows the device shows it loading, then loaded, as the plug-in host tells
    // (ProjectContext's devices); one that didn't load says why, once it is done, over what asked while that is there.
    phazite::reloadDevice (context, device,
                           [&context, device, safeTarget = juce::Component::SafePointer<juce::Component> (&target),
                            project = context.getProjectNumber()] (std::optional<juce::String> problem)
                           {
                               // Nothing for another project, whose devices can have the same IDs.
                               if (safeTarget == nullptr || context.getProjectNumber() != project)
                                   return;

                               if (problem.has_value())
                                   juce::AlertWindow::showAsync (juce::MessageBoxOptions()
                                                                     .withIconType (juce::MessageBoxIconType::WarningIcon)
                                                                     .withTitle (words::deviceSlots::reload::didntReload)
                                                                     .withMessage (*problem)
                                                                     .withButton (::phazite::text::ui::components::buttons::ok, 0)
                                                                     .withAssociatedComponent (safeTarget.getComponent()),
                                                                 nullptr);

                               // One that crashed again before anything changed since it was reloaded opens from what the project holds, rather
                               // than from the settings it may have crashed for.
                               else if (phazite::wasReloadedFromProject (context, device))
                                   juce::AlertWindow::showAsync (juce::MessageBoxOptions()
                                                                     .withIconType (juce::MessageBoxIconType::InfoIcon)
                                                                     .withTitle (words::deviceSlots::reload::fromProject)
                                                                     .withMessage (words::deviceSlots::reload::fromProjectMessage)
                                                                     .withButton (::phazite::text::ui::components::buttons::ok, 0)
                                                                     .withAssociatedComponent (safeTarget.getComponent()),
                                                                 nullptr);
                           });
}

void showDeviceMenu (ProjectContext& context, CommandBridge& commands, const DeviceSlot& device, DevicePlace place, TrackID track,
                     int index, int count, bool inRow, juce::Component& target, std::function<void()> changed)
{
    // The menu acts on the selected devices: this one alone, unless it is one of them.
    if (! context.getSongSelection().isSelected (device.id))
        context.getSongSelection().selectOnly (device.id);

    makeDeviceMenu (context, commands, device, place, track, index, count, inRow, target, std::move (changed))
        .showMenuAsync (getContextMenuOptions (target));
}

juce::PopupMenu makeDeviceMenu (ProjectContext& context, CommandBridge& commands, const DeviceSlot& device, DevicePlace place,
                                TrackID track, int index, int count, bool inRow, juce::Component& target, std::function<void()> changed)
{
    const auto id = device.id;
    const juce::Component::SafePointer<juce::Component> safeTarget (&target);

    // Each a model function that is an undo step of its own; what shows the device shows what it did at once.
    const auto act = [changed] (std::function<void()> action)
    {
        return [changed, action]
        {
            action();

            if (changed != nullptr)
                changed();
        };
    };

    auto& projectContext = context;
    juce::PopupMenu menu;

    if (device.crashed || device.didntLoad)
    {
        menu.addItem (words::deviceSlots::menu::reload,
                      [&projectContext, id, safeTarget]
                      {
                          if (safeTarget != nullptr)
                              reloadDevice (projectContext, id, *safeTarget);
                      });
        menu.addSeparator();
    }

    if (device.opensWindow)
        menu.addItem (words::deviceSlots::menu::openWindow, [&projectContext, id] { showDeviceWindow (projectContext, id); });

    if (place != DevicePlace::instrument) // which stays on: its track's switch mutes it
        menu.addItem (words::deviceSlots::menu::on, true, device.isOn,
                      act ([&projectContext, id, on = device.isOn] { setDeviceOn (projectContext, id, ! on); }));

    // Its parameters, each of which shows its automation lane under the track in the playlist (those with automation
    // ticked), those of a group (a drum pad's) in a submenu of their own. A plug-in's own window can't offer this: Automate
    // Last Touched does, for the knob moved last.
    juce::PopupMenu automate, groupPart;
    juce::String group;
    auto groupAutomated = false;

    const auto addGroup = [&automate, &groupPart, &group, &groupAutomated]
    {
        if (groupPart.getNumItems() > 0)
            automate.addSubMenu (group, groupPart, true, nullptr, groupAutomated);

        groupPart = {};
        groupAutomated = false;
    };

    for (const auto& automated : getAutomationTargets (projectContext, id))
    {
        if (automated.group != group)
        {
            addGroup();
            group = automated.group;
        }

        auto item = juce::PopupMenu::Item (automated.name)
                        .setTicked (automated.automated)
                        .setAction ([&projectContext, parameter = automated.parameter] { showAutomationLane (projectContext, parameter); });

        if (group.isEmpty())
        {
            automate.addItem (std::move (item));
        }
        else
        {
            groupAutomated = groupAutomated || automated.automated;
            groupPart.addItem (std::move (item));
        }
    }

    addGroup();
    menu.addSubMenu (words::deviceSlots::menu::automate, automate, automate.getNumItems() > 0);

    menu.addSeparator();

    // Replace opens what can take the device's place as a submenu, as Automate does.
    if (place == DevicePlace::instrument)
    {
        menu.addSubMenu (words::deviceSlots::menu::replace, makeInstrumentMenu (projectContext, track, target));
    }
    else if (device.isInstrument)
    {
        // An instrument container's chain's instrument, replaced in its chain; it stays first, before the chain's effects.
        menu.addSubMenu (words::deviceSlots::menu::replace,
                         makeChainInstrumentMenu (projectContext, getChainOf (projectContext, id), target));
    }
    else
    {
        // An effect is replaced in its place by another (a container holds devices of its own, which stay its own).
        if (! device.isContainer)
            menu.addSubMenu (words::deviceSlots::menu::replace, makeReplaceEffectMenu (projectContext, id, target));

        // Effects move among the channel's effects, or the container's devices; the Devices view shows them in a row.
        menu.addItem (inRow ? words::deviceSlots::menu::moveLeft : words::deviceSlots::menu::moveUp, index > 0, false,
                      act ([&projectContext, id] { moveEffect (projectContext, id, -1); }));
        menu.addItem (inRow ? words::deviceSlots::menu::moveRight : words::deviceSlots::menu::moveDown, index < count - 1, false,
                      act ([&projectContext, id] { moveEffect (projectContext, id, 1); }));

        // Into another chain of its container, after its devices.
        if (place == DevicePlace::inContainer)
        {
            juce::PopupMenu chains;
            const auto own = getChainOf (projectContext, id);

            for (const auto& chain : getChains (projectContext, getContainerOf (projectContext, id)))
                if (chain.id != own)
                    chains.addItem (chain.name, act ([&projectContext, id, to = chain.id]
                                                     { moveEffectToChainWithPluginStates (projectContext, id, to, -1); }));

            menu.addSubMenu (words::deviceSlots::menu::moveToChain, chains, chains.getNumItems() > 0);
        }
    }

    // The selected devices' commands: a container of the effects (or of the instrument with them), or its devices back;
    // and a preset of this one.
    menu.addSeparator();

    if (place != DevicePlace::inContainer)
        addCommandItem (menu, commands, device.isContainer ? "device.ungroup" : "device.group");

    addCommandItem (menu, commands, "device.savePreset");
    menu.addSeparator();
    menu.addItem (words::deviceSlots::menu::remove, act ([&projectContext, id] { removeDeviceWithPluginStates (projectContext, id); }));
    return menu;
}
} // namespace phazite::ui
