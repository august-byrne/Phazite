// SPDX-License-Identifier: AGPL-3.0-or-later
#include "DeviceSlots.h"
#include "StripParts.h"
#include "devices/eq/Equalizer.h"
#include "devices/filter/FilterEffect.h"
#include "model/arrangement/SongSelection.h"
#include "model/automation/AutomationModel.h"
#include "model/mixer/ContainerModel.h"
#include "model/project/ProjectContext.h"
#include "player/devices/PlayedDevice.h"
#include "player/plugins/ReloadedPlugins.h"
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
#include <memory>
#include <span>
#include <utility>
#include <vector>

namespace phazite::ui
{
namespace words = ::phazite::text::ui::mixer;

using namespace strip;

namespace
{
    // An effect's slot's tooltip: what a click shows, the sidechain it (or a device in it) listens to, and what its menu does.
    juce::String describeSlot (const DeviceSlot& device)
    {
        namespace tips = words::deviceSlots::slotTooltips;
        const auto& sidechain = device.sidechain.name;

        if (! device.sidechain.track.isValid())
            return device.opensWindow ? tips::showsWindow : tips::showsWhole;

        if (device.isContainer)
            return device.opensWindow ? tips::showsWindowListensInside (sidechain) : tips::showsWholeListensInside (sidechain);

        return device.opensWindow ? tips::showsWindowListens (sidechain) : tips::showsWholeListens (sidechain);
    }

    // How far a device turns the sound down now, as a line along its slot's foot, as mixers show it at a compressor (roadmap step
    // 2.17): the device's own reading (devices/core/FallingValue.h), at each tick of the displays' ticker, repainted only when it
    // moves. Its length is the square root of the part of its range reached, so that the few decibels most mixes use show.
    struct ReductionLine : public ValueMeter,
                           private DisplayTicker::Display
    {
        explicit ReductionLine (DeviceHandle handle)
            : ValueMeter (words::deviceSlots::gainReduction, 0.0f, reductionMeterRange, Fill::fromTop),
              DisplayTicker::Display (static_cast<juce::Component&> (*this)),
              device (std::move (handle))
        {
            setInterceptsMouseClicks (false, false);
        }

        // Whether the device turns the sound down, and so shows one.
        static bool isShownFor (const DeviceHandle& handle)
        {
            const auto* processor = findProcessor<devices::Processor> (handle);
            return processor != nullptr && processor->getGainReduction() != nullptr;
        }

        void tick() override
        {
            const auto* processor = findProcessor<devices::Processor> (device);
            const auto* reduction = processor != nullptr ? processor->getGainReduction() : nullptr;
            update (reduction != nullptr ? std::round (reduction->get() * 4.0f) / 4.0f : 0.0f); // a quarter of a decibel
        }

        void paint (juce::Graphics& g) override
        {
            const auto& p = getPalette (*this);
            const auto line = getLocalBounds().toFloat();
            g.setColour (p.background);
            g.fillRect (line);
            g.setColour (p.warning);
            g.fillRect (line.withWidth (line.getWidth() * std::sqrt (juce::jlimit (0.0f, 1.0f, getValue() / reductionMeterRange))));
        }

        const DeviceHandle device;
    };

    // What an EQ or a filter lets through, small: its response as it is set, by hand or by its automation where the song is, without
    // what modulates it, which moves many times a second; worked out as one of its values changes and never as it paints. Nothing
    // for any other device.
    class ResponseCurve
    {
    public:
        explicit ResponseCurve (const DeviceHandle& handle)
        {
            const auto* info = handle.getInfo();

            if (info == nullptr || ! handle.isValid())
                return;

            response = info->typeID == devices::Equalizer::typeID      ? &getEqualizerResponse
                       : info->typeID == devices::FilterEffect::typeID ? &devices::FilterEffect::getHeardMagnitude
                                                                       : nullptr;

            if (response != nullptr)
                for (const auto& parameter : info->parameters)
                    parameters.push_back (handle.getParameter (parameter.id));
        }

        bool isShown() const noexcept { return response != nullptr; }

        // Works the curve out again where a value differs from the one it was worked out from. Whether it did.
        bool update()
        {
            auto changed = values.size() != parameters.size();
            values.resize (parameters.size());

            for (size_t i = 0; i < parameters.size(); ++i)
                if (const auto now = parameters[i].getBaseValue(); ! juce::exactlyEqual (std::exchange (values[i], now), now))
                    changed = true;

            if (! isShown() || ! changed)
                return false;

            points.clear();

            // Over the range that is heard, as an EQ's editor draws it, up and down as many decibels as show a usual setting.
            for (int i = 0; i < numPoints; ++i)
            {
                const auto frequency = lowest * std::pow (highest / lowest, (double) i / (numPoints - 1));
                const auto decibels = (float) juce::Decibels::gainToDecibels (response (values, frequency, curveRate), -60.0);
                points.push_back (juce::jlimit (-1.0f, 1.0f, decibels / range));
            }

            return true;
        }

        void paint (juce::Graphics& g, juce::Rectangle<float> area, juce::Colour colour) const
        {
            if (points.empty() || area.getWidth() < 8.0f)
                return;

            juce::Path path;

            for (size_t i = 0; i < points.size(); ++i)
            {
                const juce::Point<float> at (area.getX() + area.getWidth() * (float) i / (float) (points.size() - 1),
                                             area.getCentreY() - points[i] * area.getHeight() / 2.0f);

                if (i == 0)
                    path.startNewSubPath (at);
                else
                    path.lineTo (at);
            }

            g.setColour (colour);
            g.strokePath (path, juce::PathStrokeType (1.5f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        }

    private:
        static constexpr int numPoints = 40;
        static constexpr double lowest = 20.0, highest = 20000.0, curveRate = 48000.0;
        static constexpr float range = 15.0f; // decibels, up and down

        static double getEqualizerResponse (std::span<const float> given, double frequency, double rate)
        {
            return devices::Equalizer::getHeardMagnitude (given, frequency, rate);
        }

        double (*response) (std::span<const float>, double, double) = nullptr;
        std::vector<ParameterHandle> parameters;
        std::vector<float> values, points; // the values it was worked out from, and its height along it, from -1 to 1
    };
} // namespace

//==============================================================================
// A device, on one line (the owner, 2026-10-30: the mixer lists devices, the Devices view controls them): its name, which
// shows it in the Devices view (right-click for more), its on/off switch at the line's right end, and what it does to the
// sound where that can be drawn so small (the owner, 2026-12-22: what a list in the mixer shows that the Devices view can't,
// on every track at once): how far it turns it down, or an EQ's or a filter's curve.
struct DeviceSlots::Slot : public juce::Component
{
    Slot (DeviceSlots& o, const DeviceSlot& device)
        : owner (o),
          shown (device),
          curve (getDeviceHandle (o.context, device.id))
    {
        nameButton.setRightRoom (slotPowerWidth);
        showReduction();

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

        // It moves by a drag on its name, up or down among the channel's effects.
        nameDrag = std::make_unique<EffectNameDrag> (nameButton, [this] { return shown.frozen ? std::nullopt : std::optional (shown.id); });

        // The name's button is the whole slot, the switch on it. It shows its device as it is put in the slots, whose look it is
        // drawn in then (a selected strip's is lifted).
        addAndMakeVisible (nameButton);
        nameButton.addAndMakeVisible (power);
    }

    void parentHierarchyChanged() override { show (shown); }

    // Its name and switch, as they are now.
    void show (const DeviceSlot& device)
    {
        shown = device;
        const auto words = describeSlotName (device);
        nameButton.setButtonText (words.text);
        nameButton.setTitle (words.title);
        nameButton.setTooltip (words.tooltip);

        // One that crashed or didn't load says so in the danger colour, one still loading muted.
        if (words.state == SlotWords::State::ready)
            nameButton.removeColour (juce::TextButton::textColourOffId);
        else
            nameButton.setColour (juce::TextButton::textColourOffId,
                                  words.state == SlotWords::State::loading ? getPalette (*this).textMuted : getPalette (*this).danger);

        // A frozen device's sound is in its track's file: its switch is off until the track is unfrozen.
        power.setToggleState (device.isOn, juce::dontSendNotification);
        power.setEnabled (words.state == SlotWords::State::failed || ! device.frozen);
        nameButton.setAlpha (device.frozen && words.state == SlotWords::State::ready ? FrozenTint::frozenDevice : 1.0f);
        power.setGround (owner.onPanel ? getPalette (*this).surface : getPalette (*this).surfaceRaised); // the plate, lifted or not
        curve.update();
        repaint();
    }

    // Its curve as its device is set now.
    void updateCurve()
    {
        if (curve.update())
            repaint();
    }

    // How far its device turns the sound down, if it does: known once what plays the song plays the device, so a slot made
    // before that (its device just added, the song not yet played) gets its meter as it is shown again later. A device keeps
    // its type, and so the meter it has.
    void showReduction()
    {
        if (reduction != nullptr)
            return;

        if (auto handle = getDeviceHandle (owner.context, shown.id); ReductionLine::isShownFor (handle))
        {
            reduction = std::make_unique<ReductionLine> (std::move (handle));
            nameButton.addAndMakeVisible (*reduction);
            resized();
        }
    }

    // The theme's colours, for a device that crashed or still loads: shown again only as its device changes otherwise.
    void lookAndFeelChanged() override { show (shown); }

    // Over its button: a selected device's wash; along its left edge, the colour of the track its sidechain listens to (a
    // container's, that of one of its devices); and its curve, between its name and its switch.
    void paintOverChildren (juce::Graphics& g) override
    {
        const auto& p = getPalette (*this);

        if (owner.context.getSongSelection().isSelected (shown.id))
        {
            g.setColour (p.accent.withAlpha (selectionWash));
            g.fillRoundedRectangle (getLocalBounds().toFloat(), cornerRadius);
        }

        if (shown.sidechain.track.isValid())
        {
            g.setColour (getTrackHue (shown.sidechain.colour, *this));
            g.fillRect (getLocalBounds().removeFromLeft (sidechainStripeWidth));
        }

        if (curve.isShown() && describeSlotName (shown).state == SlotWords::State::ready)
        {
            const auto name = juce::GlyphArrangement::getStringWidth (juce::Font (juce::FontOptions (TextSize::body)), shown.name);
            curve.paint (g,
                         getLocalBounds()
                             .toFloat()
                             .withTrimmedLeft ((float) Space::m + name)
                             .withTrimmedRight ((float) (slotPowerWidth + Space::xs))
                             .reduced (0.0f, 4.0f),
                         p.accent.withMultipliedAlpha (shown.isOn && ! shown.frozen ? 1.0f : SwitchTint::partOff));
        }
    }

    void resized() override
    {
        // The switch at the right edge, in the same column in every slot whatever else the slot shows; how far the device
        // turns the sound down under its name.
        nameButton.setBounds (getLocalBounds());
        auto area = nameButton.getLocalBounds();
        power.setBounds (area.removeFromRight (slotPowerWidth));

        if (reduction != nullptr)
            reduction->setBounds (
                area.withTrimmedLeft (Space::xs + 2).removeFromBottom (reductionLineHeight + 1).withHeight (reductionLineHeight));
    }

    DeviceSlots& owner;
    DeviceSlot shown;
    ResponseCurve curve; // an EQ's or a filter's
    RowButton nameButton;
    std::unique_ptr<EffectNameDrag> nameDrag; // moved by its name
    PowerSwitch power;
    std::unique_ptr<ReductionLine> reduction; // a device's that turns the sound down
};

//==============================================================================
DeviceSlots::DeviceSlots (ProjectContext& projectContext, CommandBridge& bridge)
    : context (projectContext),
      commands (bridge)
{
    setTitle (words::deviceSlots::effects);
    setButtonIntent (addButton, ButtonIntent::add);
    addButton.setButtonText (words::deviceSlots::addEffect);
    addButton.setTooltip (words::shared::addEffectTip);
    addButton.onClick = [this] { showEffectMenu (context, getEffectsChannel(), addButton); };
    addChildComponent (addButton);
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

    if (! show (getChannelDevices()))
        resized();
}

std::vector<DeviceSlot> DeviceSlots::getChannelDevices() const
{
    return master || track.isValid() ? getEffects (context, getEffectsChannel()) : std::vector<DeviceSlot>();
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

            slot.showReduction();
        });

    addButton.setEnabled (master ? context.hasProject() : track.isValid());

    if (changed)
        resized();

    return changed;
}

void DeviceSlots::updateCurves()
{
    for (auto* slot : slots)
        slot->updateCurve();
}

void DeviceSlots::setOnPanel()
{
    onPanel = true;
}

void DeviceSlots::setAddShown (bool shouldShow)
{
    addButton.setVisible (shouldShow);
}

int DeviceSlots::getPreferredHeight() const
{
    return slots.size() * rowPitch + (slots.size() > 0 ? addGap : 0) + rowHeight;
}

void DeviceSlots::resized()
{
    auto area = getLocalBounds();

    for (auto* slot : slots)
    {
        slot->setBounds (area.removeFromTop (rowHeight));
        area.removeFromTop (rowPitch - rowHeight);
    }

    // A dashed outline right under a slot's edge ran into it: a little more room than between two slots.
    if (slots.size() > 0)
        area.removeFromTop (addGap);

    addButton.setBounds (area.removeFromTop (rowHeight));
}

void DeviceSlots::paintOverChildren (juce::Graphics& g)
{
    // Where a dragged effect would go: a line between the slots.
    if (dropIndex >= 0)
        if (const auto y = getDropLineY (getItemBounds (slots), dropIndex, rowPitch - rowHeight))
            drawDropLine (g, *this, *y);
}

bool DeviceSlots::isInterestedInDragSource (const SourceDetails& details)
{
    const auto effect = getDraggedEffect (details.description);
    return effect.has_value() && slots.find (*effect) != nullptr;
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

    showDeviceMenu (context, commands, device, DevicePlace::effect, track, index, (int) order.size(), false, *this,
                    [safeThis]
                    {
                        if (safeThis != nullptr)
                            safeThis->refresh();
                    });
}

SlotWords describeSlotName (const DeviceSlot& device)
{
    using State = SlotWords::State;

    // A plug-in that crashed says so, and reloads at a click (design section 19).
    if (device.crashed)
        return { words::deviceSlots::crashed::name (device.name), words::deviceSlots::crashed::title (device.name),
                 words::deviceSlots::crashed::tooltip, State::failed };

    // One whose load ended without it for another reason (its helper didn't start, it took too long) says so as a crashed one
    // does, with why, and loads again at a click.
    if (device.didntLoad)
        return { words::deviceSlots::didntLoad::name (device.name), words::deviceSlots::didntLoad::title (device.name),
                 words::deviceSlots::didntLoad::tooltip (device.whyNotLoaded), State::failed };

    // One still loading in the background says so (known bug 166): it plays once it has loaded, silent meanwhile.
    if (device.loading)
        return { words::deviceSlots::loading::name (device.name), words::deviceSlots::loading::title (device.name),
                 words::deviceSlots::loading::tooltip, State::loading };

    return { device.name, device.name, device.frozen ? juce::String (words::shared::frozen) : describeSlot (device), State::ready };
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
