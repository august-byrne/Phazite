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
#include "ui/theme/LookAndFeel.h"
#include "ui/theme/Popups.h"

#include <cmath>

namespace phazite::ui
{
using namespace strip;

namespace
{
    // How far a device turns the sound down now, hanging from the top between its slot's name and switch, as mixers show it beside
    // a compressor (roadmap step 2.17): the device's own reading (devices/core/FallingValue.h), at each tick of the displays'
    // ticker, repainted only when it moves.
    struct ReductionMeter : public ValueMeter,
                            private DisplayTicker::Display
    {
        explicit ReductionMeter (DeviceHandle handle)
            : ValueMeter ("Gain reduction", 0.0f, reductionMeterRange, Fill::fromTop),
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
        if (auto handle = getDeviceHandle (owner.context, device.id); ReductionMeter::isShownFor (handle))
        {
            reductionMeter = std::make_unique<ReductionMeter> (std::move (handle));
            addAndMakeVisible (*reductionMeter);
        }

        nameButton.onClickedWith = [this] (const juce::ModifierKeys& mods)
        {
            if (std::exchange (dragged, false)) // a drag that moved it, let go over its name
                return;

            if (mods.isPopupMenu())
                owner.showSlotMenu (shown);
            else if (mods.isCommandDown() || mods.isShiftDown())
                owner.select (shown, mods);
            else if (shown.crashed)
                reloadDevice (owner.context, shown.id, *this);
            else
                showDevice (owner.context, owner.commands, shown);
        };

        power.setTooltip ("Turns the device on or off");
        power.onClick = [this] { setDeviceOn (owner.context, shown.id, power.getToggleState()); };

        // An effect moves by a drag on its name, up or down among the channel's effects.
        if (owner.kind == Kind::effects)
            nameButton.addMouseListener (this, false);

        addAndMakeVisible (nameButton);

        // An instrument has no switch: its track's switch mutes it (the owner, 2026-11-01).
        if (owner.kind == Kind::effects)
            addAndMakeVisible (power);

        show (device);
    }

    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (e.eventComponent != &nameButton || dragged || ! e.mods.isLeftButtonDown() || shown.frozen
            || e.getDistanceFromDragStart() < dragThreshold)
            return;

        if (auto* container = juce::DragAndDropContainer::findParentDragContainerFor (this))
        {
            dragged = true;
            container->startDragging (describeEffectDrag (shown.id), &nameButton);
        }
    }

    void mouseUp (const juce::MouseEvent& e) override
    {
        // Let go away from its name, the button hears no click to forget.
        if (e.eventComponent == &nameButton && ! nameButton.getLocalBounds().contains (e.getPosition()))
            dragged = false;
    }

    // Its name and switch, as they are now.
    void show (const DeviceSlot& device)
    {
        shown = device;

        // A plug-in that crashed says so, and reloads at a click (design section 19).
        if (device.crashed)
        {
            nameButton.setButtonText (device.name + " - Crashed");
            nameButton.setTitle (device.name + ", crashed");
            nameButton.setTooltip ("Crashed (or stopped answering, and was ended): it plays nothing, and an effect lets its sound "
                                   "through. Click to reload it as it was; right-click for its other actions");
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
            nameButton.setButtonText (device.name + " - Loading");
            nameButton.setTitle (device.name + ", loading");
            nameButton.setTooltip ("Loading: it plays once it has loaded, and is silent meanwhile. Click to open its window once "
                                   "it has; right-click for its other actions");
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

        const auto what = device.opensWindow ? juce::String ("it in the Devices view, and its own window")
                                             : juce::String ("it whole in the Devices view, under the mixer");
        const auto more =
            owner.kind == Kind::instrument ? juce::String ("replace or remove it") : juce::String ("move, group or remove it");
        const auto listens =
            device.sidechain.track.isValid() ? ". Listens to " + device.sidechain.name + " (its sidechain)" : juce::String();
        const auto moves = owner.kind == Kind::effects ? juce::String ("; drag it up or down to move it") : juce::String();
        nameButton.setTooltip (device.frozen ? "Frozen with its track: unfreeze the track (its snowflake) to change it"
                                             : "Shows " + what + listens + ". Ctrl-click to select it with others; right-click to "
                                                   + (owner.kind == Kind::effects ? "turn it off, " : "") + more + moves);
        power.setToggleState (device.isOn, juce::dontSendNotification);

        // A frozen device's sound is in its track's file: its switch is off until the track is unfrozen.
        power.setEnabled (! device.frozen);
        nameButton.setAlpha (device.frozen ? FrozenTint::frozenDevice : 1.0f);
        repaint();
    }

    // The theme's colours, for a device that crashed or still loads: shown again only as its device changes otherwise.
    void lookAndFeelChanged() override { show (shown); }

    // A selected device, behind its controls; and along its left edge, the colour of the track its sidechain listens to.
    void paint (juce::Graphics& g) override
    {
        if (owner.context.getSongSelection().isSelected (shown.id))
        {
            g.setColour (getPalette (*this).accent.withAlpha (selectionWash));
            g.fillRoundedRectangle (getLocalBounds().toFloat(), cornerRadius);
        }

        if (shown.sidechain.track.isValid())
        {
            g.setColour (shown.sidechain.colour);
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

    static constexpr int dragThreshold = 5; // pixels a press on its name moves before it carries the device

    DeviceSlots& owner;
    DeviceSlot shown;
    bool dragged = false; // its name dragged since the mouse went down: the click that ends it isn't one
    MenuButton nameButton;
    PowerSwitch power;                              // an effect's
    std::unique_ptr<ReductionMeter> reductionMeter; // a device's that turns the sound down
};

//==============================================================================
DeviceSlots::DeviceSlots (Kind k, ProjectContext& projectContext, CommandBridge& bridge)
    : kind (k),
      context (projectContext),
      commands (bridge)
{
    setTitle (kind == Kind::instrument ? "Instrument" : "Effects");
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
    rebuild (getChannelDevices());
}

void DeviceSlots::setMaster()
{
    track = {};
    master = true;
    rebuild (getChannelDevices());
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
    // The devices changed (added, removed or moved here or elsewhere, or by undo): new slots.
    if (getIDs (devices) != shownDevices)
    {
        rebuild (devices);
        return true;
    }

    // A slot's switch turns itself as it is clicked, before the song tells of it.
    for (size_t i = 0; i < devices.size(); ++i)
        if (auto* slot = slots[(int) i]; slot->shown != devices[i] || slot->power.getToggleState() != devices[i].isOn)
            slot->show (devices[i]);

    updateAddButton();
    return false;
}

void DeviceSlots::refreshNeed()
{
    if (kind == Kind::instrument && slots.isEmpty())
        updateAddButton();
}

void DeviceSlots::rebuild (const std::vector<DeviceSlot>& devices)
{
    slots.clear();
    shownDevices = getIDs (devices);

    for (const auto& device : devices)
        addAndMakeVisible (slots.add (new Slot (*this, device)));

    shownNeed = -1;
    updateAddButton();
    resized();
}

void DeviceSlots::updateAddButton()
{
    if (kind == Kind::effects)
    {
        addButton.setButtonText ("+ Effect");
        addButton.setTooltip ("Adds an effect, which changes the sound, such as a reverb: built in or a plug-in");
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
        addButton.setButtonText (need == 1 ? "Choose instrument" : "+ Instrument");
        addButton.setTooltip (need == 1 ? "This track has notes, but no instrument to play them, so they make no sound. Choose "
                                          "one: a synth or a sampler"
                                        : "Adds an instrument, which plays the track's notes: a synth or a sampler, built in or a plug-in");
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
    if (dropIndex < 0 || slots.isEmpty())
        return;

    const auto y = dropIndex < slots.size() ? slots[dropIndex]->getY() - Space::xs / 2 : slots.getLast()->getBottom() + Space::xs / 2;
    g.setColour (getPalette (*this).accent);
    g.fillRect (0, y - 1, getWidth(), 2);
}

bool DeviceSlots::isInterestedInDragSource (const SourceDetails& details)
{
    const auto effect = getDraggedEffect (details.description);
    return kind == Kind::effects && effect.has_value()
           && std::find (shownDevices.begin(), shownDevices.end(), *effect) != shownDevices.end();
}

int DeviceSlots::getDropIndex (juce::Point<int> position) const
{
    for (int i = 0; i < slots.size(); ++i)
        if (position.y < slots[i]->getBounds().getCentreY())
            return i;

    return slots.size();
}

void DeviceSlots::itemDragMove (const SourceDetails& details)
{
    if (const auto index = getDropIndex (details.localPosition); index != dropIndex)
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
    const auto index = getDropIndex (details.localPosition);
    dropIndex = -1;
    repaint();

    if (const auto effect = getDraggedEffect (details.description))
        if (const auto places = getPlacesMoved (shownDevices, *effect, index); places != 0)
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
    const auto index = (int) (std::find (shownDevices.begin(), shownDevices.end(), device.id) - shownDevices.begin());
    const juce::Component::SafePointer<DeviceSlots> safeThis (this);

    showDeviceMenu (context, commands, device, kind == Kind::instrument ? DevicePlace::instrument : DevicePlace::effect, track, index,
                    (int) shownDevices.size(), false, *this,
                    [safeThis]
                    {
                        if (safeThis != nullptr)
                            safeThis->refresh();
                    });
}

//==============================================================================
juce::var describeEffectDrag (DeviceID device)
{
    return "phazite-effect:" + juce::String ((juce::int64) device.getRaw());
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
                                                                     .withTitle ("The plug-in didn't reload")
                                                                     .withMessage (*problem)
                                                                     .withButton ("OK", 0)
                                                                     .withAssociatedComponent (safeTarget.getComponent()),
                                                                 nullptr);

                               // One that crashed again before anything changed since it was reloaded opens from what the project holds, rather
                               // than from the settings it may have crashed for.
                               else if (phazite::wasReloadedFromProject (context, device))
                                   juce::AlertWindow::showAsync (
                                       juce::MessageBoxOptions()
                                           .withIconType (juce::MessageBoxIconType::InfoIcon)
                                           .withTitle ("The plug-in reloaded from the project")
                                           .withMessage ("It crashed again a moment after it was reloaded, so it opened with the "
                                                         "settings the project holds, not with its own last ones, which the "
                                                         "next Reload tries again.")
                                           .withButton ("OK", 0)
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

    if (device.crashed)
    {
        menu.addItem ("Reload",
                      [&projectContext, id, safeTarget]
                      {
                          if (safeTarget != nullptr)
                              reloadDevice (projectContext, id, *safeTarget);
                      });
        menu.addSeparator();
    }

    if (device.opensWindow)
        menu.addItem ("Open Window", [&projectContext, id] { showDeviceWindow (projectContext, id); });

    if (place != DevicePlace::instrument) // which stays on: its track's switch mutes it
        menu.addItem ("On", true, device.isOn, act ([&projectContext, id, on = device.isOn] { setDeviceOn (projectContext, id, ! on); }));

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
    menu.addSubMenu ("Automate", automate, automate.getNumItems() > 0);

    menu.addSeparator();

    // Replace opens what can take the device's place as a submenu, as Automate does.
    if (place == DevicePlace::instrument)
    {
        menu.addSubMenu ("Replace", makeInstrumentMenu (projectContext, track, target));
    }
    else if (device.isInstrument)
    {
        // An instrument container's chain's instrument, replaced in its chain; it stays first, before the chain's effects.
        menu.addSubMenu ("Replace", makeChainInstrumentMenu (projectContext, getChainOf (projectContext, id), target));
    }
    else
    {
        // An effect is replaced in its place by another (a container holds devices of its own, which stay its own).
        if (! device.isContainer)
            menu.addSubMenu ("Replace", makeReplaceEffectMenu (projectContext, id, target));

        // Effects move among the channel's effects, or the container's devices; the Devices view shows them in a row.
        menu.addItem (inRow ? "Move Left" : "Move Up", index > 0, false,
                      act ([&projectContext, id] { moveEffect (projectContext, id, -1); }));
        menu.addItem (inRow ? "Move Right" : "Move Down", index < count - 1, false,
                      act ([&projectContext, id] { moveEffect (projectContext, id, 1); }));

        // Into another chain of its container, after its devices.
        if (place == DevicePlace::inContainer)
        {
            juce::PopupMenu chains;
            const auto own = getChainOf (projectContext, id);

            for (const auto& chain : getChains (projectContext, getContainerOf (projectContext, id)))
                if (chain.id != own)
                    chains.addItem (chain.name,
                                    act ([&projectContext, id, to = chain.id] { moveEffectToChain (projectContext, id, to, -1); }));

            menu.addSubMenu ("Move to Chain", chains, chains.getNumItems() > 0);
        }
    }

    // The selected devices' commands: a container of the effects (or of the instrument with them), or its devices back;
    // and a preset of this one.
    menu.addSeparator();

    if (place != DevicePlace::inContainer)
        addCommandItem (menu, commands, device.isContainer ? "device.ungroup" : "device.group");

    addCommandItem (menu, commands, "device.savePreset");
    menu.addSeparator();
    menu.addItem ("Remove", act ([&projectContext, id] { removeDevice (projectContext, id); }));
    return menu;
}
} // namespace phazite::ui
