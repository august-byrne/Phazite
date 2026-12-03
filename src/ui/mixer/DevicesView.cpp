// SPDX-License-Identifier: AGPL-3.0-or-later
#include "DevicesView.h"
#include "ContainerEditor.h"
#include "DeviceLists.h"
#include "StripParts.h"
#include "devices/core/Clock.h"
#include "model/arrangement/SongSelection.h"
#include "model/automation/AutomationModel.h"
#include "model/mixer/ContainerModel.h"
#include "model/modulation/ModulationModel.h"
#include "ui/components/ModulatorDrag.h"
#include "ui/components/ParameterText.h"
#include "ui/components/PowerSwitch.h"
#include "ui/devices/DeviceEditors.h"
#include "ui/devices/DeviceMenus.h"
#include "ui/devices/DrumSamplerEditor.h"
#include "ui/devices/SidechainMenus.h"
#include "ui/input/CommandBridge.h"
#include "ui/theme/Icons.h"
#include "ui/theme/LookAndFeel.h"

#include <functional>
#include <limits>
#include <utility>
#include <vector>

namespace phazite::ui
{
using namespace strip;

//==============================================================================
// What shows a device beside the column, or beside its container's macros, and what the view (and a container's frame
// around it) asks of it: one of Phazite's own devices' editor, a plug-in's key knobs, a word in a device's place, a
// container's chains, or that frame, around one of them.
struct DevicesView::Body
{
    virtual ~Body() = default;

    virtual juce::Component& getComponent() = 0;

    // How it takes the room it is given: as tall as it needs at the width there (and as tall as the room, at least), a few
    // lines at most (a word), or at the size it gave itself.
    enum class Fit
    {
        toWidth,
        word,
        ownSize
    };

    virtual Fit getFit() const = 0;
    virtual int getHeightAtWidth (int) const { return 0; } // the least it needs, with Fit::toWidth

    virtual void refresh() {}                       // the song changed: its names and its chains, as they are now
    virtual void updateValues() {}                  // at the view's ticks: its knobs' values
    virtual void showSelection() {}                 // the selection changed: a container's chains show it
    virtual void showChain (DeviceID) {}            // a container's chain's card scrolled into view
    virtual bool isChains() const { return false; } // a container's chains, which take the top beside the container's name

    // What shows the device itself (getShownBody()): all of it, but the device in a container's frame.
    virtual juce::Component& getDeviceShown() { return getComponent(); }
};

namespace
{
    constexpr int columnWidth = 168;            // the channel's name, its devices and its modulators
    constexpr int slotHeight = 24, slotGap = 2; // a device's line in the column
    constexpr int extrasHeight = 26;            // under it while it shows: its Presets and its window's button
    constexpr int mixSize = 20;                 // an effect's mix, a small knob at its line's end
    constexpr int presetsWidth = 60, windowButtonWidth = 24;
    constexpr int keyKnobColumns = 4, maxKeyKnobs = 8;                        // a plug-in's key knobs
    constexpr int labelHeight = 18;                                           // a knob's name under it
    constexpr int nameHeight = 20, kindHeight = 16;                           // the channel's name and kind, atop the column
    constexpr int areaMargin = Space::xs;                                     // around what shows beside the column, as the dock is short
    constexpr int macroWidth = 64, macroKnobSize = 32, macroLabelHeight = 16; // a container's macros, in four rows of two
    constexpr int macroHeight = macroKnobSize + macroLabelHeight, macroGap = 2;
    constexpr int pathHeight = controlHeight + Space::s; // where a container's device is, along its top, with a line under it
    constexpr int separatorWidth = 14;                   // between its steps: "›"
    constexpr int openingChecksPerSecond = 10;           // how often a plug-in's window button looks whether it has opened
    constexpr int noteHeight = 80;                       // a word in a device's place, at most

    //==============================================================================
    // A plug-in's window button: it opens the plug-in's own window, shows while the window is opening that it is (known
    // bug 166: the plug-in still loads, or its helper makes its editor, which nothing waits for), looking ten times a second
    // at the displays' ticks until it has opened (or was dropped), and, clicked again meanwhile, stops waiting (a helper that
    // never makes the editor: the second review).
    class PluginWindowButton final : public IconButton,
                                     private DisplayTicker::Display
    {
    public:
        PluginWindowButton (ProjectContext& c, DeviceID d)
            : IconButton ("Open its window", Icon::detach),
              DisplayTicker::Display (static_cast<juce::Component&> (*this), openingChecksPerSecond),
              context (c),
              id (d)
        {
            setClickingTogglesState (false);
            showOpening (false);
            onClick = [this]
            {
                showDeviceWindow (context, id);
                showOpening (isDeviceWindowOpening (context, id));
            };
        }

    private:
        ProjectContext& context;
        const DeviceID id;

        void showOpening (bool opening)
        {
            // What is happening, and, after a few seconds, that the plug-in takes long (a big editor, or a helper busy loading).
            if (opening && openingSince <= 0.0)
                openingSince = devices::Clock::getMilliseconds();
            else if (! opening)
                openingSince = 0.0;

            const auto slow = opening && devices::Clock::getMilliseconds() - openingSince > slowOpeningMilliseconds;
            setToggleState (opening, juce::dontSendNotification);
            setTooltip (! opening ? "Opens the plug-in's own window, with all its controls"
                        : slow    ? "Still opening. Click to stop waiting."
                                  : "Opening the plug-in's own window: it shows once the plug-in has loaded and made it. Click to "
                                    "stop waiting.");
        }

        double openingSince = 0.0; // as it began to open (devices::Clock::getMilliseconds()), or 0
        static constexpr double slowOpeningMilliseconds = 5000.0;

        void tick() override
        {
            if (openingSince > 0.0) // nothing to look at while it isn't opening
                showOpening (isDeviceWindowOpening (context, id));
        }
    };

    //==============================================================================
    // A plug-in's key knobs, which the model offers, each named (its mix is in its slot), a switch for one it says is on or
    // off: its own controls are in its window.
    // And, for one that can listen to another track, what it listens to (SidechainMenus.h), above them, as Phazite's own
    // devices show theirs in their editors here: also for a plug-in without a window of its own, which has no other place.
    struct KeyKnobs : public juce::Component,
                      public DevicesView::Body
    {
        KeyKnobs (ProjectContext& context, const DeviceSlot& device)
        {
            if (device.hasSidechain)
            {
                key = std::make_unique<SidechainButton> (context, device.id);
                key->show (device.sidechain);
                addAndMakeVisible (*key);

                keyLabel.setText (sidechainLabel, juce::dontSendNotification);
                keyLabel.setFont (juce::FontOptions (TextSize::small));
                keyLabel.setInterceptsMouseClicks (false, false);
                addAndMakeVisible (keyLabel);
            }

            // A switch (a parameter the plug-in says is on or off, or one of two values) as a switch that says the plug-in's
            // word for its value; any other as a knob. Each in a cell of its own, in the plug-in's order.
            for (auto& control : getKeyControls (context, device.id, maxKeyKnobs))
            {
                if (const auto info = control.getInfo(); info.has_value() && info->unit == devices::Unit::toggle)
                {
                    const auto title = control.getName();
                    auto* each = switches.add (new Switch (getParameter (context, control.getRef())));
                    each->button.setTitle (title);
                    each->button.setTooltip (title);
                    each->attachment.setParameter (std::move (control));
                    each->attachment.onSwitched = [this, each] { showWord (*each); };
                    showWord (*each);
                    addAndMakeVisible (each->button);
                    cells.push_back (&each->button);
                }
                else if (auto* knob = addParameterKnob (*this, knobs, attachments, std::move (control)))
                {
                    cells.push_back (knob);
                }
            }

            for (auto* cell : cells)
            {
                auto* name = names.add (new juce::Label ({}, cell->getTitle()));
                name->setJustificationType (juce::Justification::centred);
                name->setFont (juce::FontOptions (TextSize::small));
                name->setInterceptsMouseClicks (false, false);
                addAndMakeVisible (name);
            }

            const auto rows = std::max (1, ((int) cells.size() + keyKnobColumns - 1) / keyKnobColumns);
            setSize (keyKnobColumns * (knobSize + Space::l) + Space::l,
                     getKnobsTop() + rows * (knobSize + labelHeight + Space::s) + Space::l);
        }

        juce::Component& getComponent() override { return *this; }
        Fit getFit() const override { return Fit::ownSize; }

        void updateValues() override
        {
            for (auto* attachment : attachments)
                attachment->update();

            for (auto* each : switches)
            {
                each->attachment.update();
                showWord (*each); // the plug-in's word follows its value, set by the plug-in itself too
            }

            if (key != nullptr)
                key->refresh();
        }

        void resized() override
        {
            if (key != nullptr)
            {
                auto row = juce::Rectangle<int> (Space::l, Space::l, getWidth() - 2 * Space::l, controlHeight);
                keyLabel.setBounds (row.removeFromLeft (getSidechainLabelWidth()));
                key->setBounds (row.withWidth (std::max (SidechainButton::minimumWidth, std::min (row.getWidth(), 3 * knobSize))));
            }

            // A switch as tall as a control and as wide as the name under it, in the middle of a knob's place.
            for (int i = 0; i < (int) cells.size(); ++i)
            {
                const auto x = Space::l + (i % keyKnobColumns) * (knobSize + Space::l);
                const auto y = getKnobsTop() + (i / keyKnobColumns) * (knobSize + labelHeight + Space::s);
                const juce::Rectangle<int> place (x, y, knobSize, knobSize);
                auto* cell = cells[(size_t) i];
                cell->setBounds (
                    dynamic_cast<Knob*> (cell) != nullptr ? place : place.withSizeKeepingCentre (knobSize + 2 * Space::s, controlHeight));
                names[i]->setBounds (x - Space::s, y + knobSize, knobSize + 2 * Space::s, labelHeight);
            }
        }

        // Where the knobs start: under the sidechain's row, when there is one.
        int getKnobsTop() const { return Space::l + (key != nullptr ? controlHeight + Space::m : 0); }

        std::unique_ptr<SidechainButton> key; // a plug-in that has a sidechain
        juce::Label keyLabel;
        juce::OwnedArray<Knob> knobs;
        juce::OwnedArray<ParameterAttachment> attachments;
        // A switch: a button that a click flips, which says the plug-in's own word for the value it has now ("Stereo"), and
        // a handle of the same parameter for that word.
        struct Switch
        {
            explicit Switch (ParameterHandle handle)
                : shown (std::move (handle))
            {
            }

            juce::TextButton button;
            ToggleAttachment attachment { button };
            ParameterHandle shown;
        };

        juce::OwnedArray<Switch> switches;
        std::vector<juce::Component*> cells; // the knobs and switches, in the plug-in's order
        juce::OwnedArray<juce::Label> names;

        // A switch's word for its value now, as the plug-in writes it: once its helper has answered, if it hasn't yet.
        void showWord (Switch& each)
        {
            const auto word = formatParameterText (each.shown, ParameterKind::other, each.shown.getValue(),
                                                   [safeThis = juce::Component::SafePointer<KeyKnobs> (this)]
                                                   {
                                                       if (safeThis != nullptr)
                                                           safeThis->updateValues();
                                                   });

            if (word != each.button.getButtonText())
                each.button.setButtonText (word);
        }
    };

    //==============================================================================
    // A container's macro: its knob, its name (double-click to rename it), and a grip to drag it by onto a knob of the
    // container's devices.
    struct Macro : public juce::Component
    {
        Macro (ProjectContext& c, const ModulatorInfo& info)
            : context (c),
              id (info.id),
              knob (info.name, 0.0),
              grip (info.id, info.name,
                    "Drag onto a knob of this container's devices: the macro then turns it too. The knobs it can turn light up")
        {
            if (const auto parameters = getModulatorParameters (context, id); ! parameters.empty())
                attachment.setParameter (getModulatorParameter (context, id, parameters.front().id));

            knob.setTooltip ("Turns what it modulates in the container: drag its grip onto a knob of the container's devices, or "
                             "right-click a knob > Modulate");
            label.setJustificationType (juce::Justification::centred);
            label.setFont (juce::FontOptions (TextSize::small));
            label.setEditable (false, true, false);
            label.setTooltip ("Double-click to rename it");
            label.onTextChange = [this] { renameMacro (context, id, label.getText()); };
            show (info.name);

            addAndMakeVisible (grip);
            addAndMakeVisible (knob);
            addAndMakeVisible (label);
        }

        void show (const juce::String& macroName)
        {
            if (! label.isBeingEdited())
                label.setText (macroName, juce::dontSendNotification);

            knob.setTitle (macroName);
            grip.chipText = macroName;
        }

        void paintOverChildren (juce::Graphics& g) override
        {
            if (grip.isDragging())
                outlineDragSource (g, *this);
        }

        void resized() override
        {
            auto area = getLocalBounds();
            label.setBounds (area.removeFromBottom (macroLabelHeight));
            grip.setBounds (area.removeFromLeft (ModulatorGrip::width));
            knob.setBounds (area.withSizeKeepingCentre (macroKnobSize, macroKnobSize));
        }

        ProjectContext& context;
        const ModulatorID id;
        Knob knob;
        ParameterAttachment attachment { knob };
        ModulatorGrip grip;
        juce::Label label;
    };

    //==============================================================================
    // A word in place of a device beside the column: why nothing shows, or what to do. In the muted text colour of the
    // palette it shows in (given as it is made, before it is in the window).
    struct WordBody : public juce::Label,
                      public DevicesView::Body
    {
        WordBody (const juce::String& text, const Palette& palette)
            : juce::Label (text, text)
        {
            setJustificationType (juce::Justification::topLeft);
            setFont (juce::FontOptions (TextSize::body));
            setColour (textColourId, palette.textMuted);
            setSize (360, 60);
        }

        juce::Component& getComponent() override { return *this; }
        Fit getFit() const override { return Fit::word; }

        void lookAndFeelChanged() override
        {
            juce::Label::lookAndFeelChanged();
            setColour (textColourId, getPalette (*this).textMuted); // another theme's
        }
    };

    //==============================================================================
    // One of Phazite's own devices' editor (ui/devices/DeviceEditors.h), as tall as it needs at the width beside the column
    // where it narrows (FlexibleHeight), else as it made itself. A drum sampler's Swap tries the browser's sounds on a pad,
    // through swap, where it is set. The editor comes as a plain component: what it can do is found once, here.
    struct EditorBody : public DevicesView::Body
    {
        EditorBody (std::unique_ptr<juce::Component> made, std::function<void (int pad)> swap)
            : editor (std::move (made)),
              flexible (dynamic_cast<const FlexibleHeight*> (editor.get()))
        {
            if (auto* drums = dynamic_cast<DrumSamplerEditor*> (editor.get()); drums != nullptr && swap != nullptr)
                drums->onSwap = std::move (swap);
        }

        juce::Component& getComponent() override { return *editor; }
        Fit getFit() const override { return flexible != nullptr ? Fit::toWidth : Fit::ownSize; }
        int getHeightAtWidth (int width) const override { return flexible != nullptr ? flexible->getMinimumHeightAtWidth (width) : 0; }

        const std::unique_ptr<juce::Component> editor;
        const FlexibleHeight* const flexible;
    };

    //==============================================================================
    // A container's chains (ContainerEditor.h), from the top beside the container's name, as tall as they need at the width
    // beside its macros.
    struct ChainsBody : public DevicesView::Body
    {
        ChainsBody (ProjectContext& context, CommandBridge& commands, DeviceID container)
            : chains (context, commands, container)
        {
        }

        juce::Component& getComponent() override { return chains; }
        Fit getFit() const override { return Fit::toWidth; }
        int getHeightAtWidth (int width) const override { return chains.getMinimumHeightAtWidth (width); }
        void refresh() override { chains.refresh(); }
        void updateValues() override { chains.updateValues(); }
        void showSelection() override { chains.repaint(); }
        void showChain (DeviceID chain) override { chains.showChain (chain); }
        bool isChains() const override { return true; }

        ContainerEditor chains;
    };

    //==============================================================================
    // A step of the path along the top of a container's device: the container's name or its chain's, which leads back to the
    // container's chains. Muted, and lit under the pointer, as VS Code's breadcrumbs are.
    struct Crumb : public juce::Button
    {
        Crumb()
            : juce::Button ({})
        {
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
        }

        void paintButton (juce::Graphics& g, bool isHighlighted, bool isDown) override
        {
            const auto& p = getPalette (*this);
            const auto area = getLocalBounds().toFloat();
            const auto lit = isHighlighted || isDown;

            if (lit)
            {
                g.setColour (p.hover);
                g.fillRoundedRectangle (area, cornerRadius);
            }

            if (hasKeyboardFocus (false))
            {
                g.setColour (p.focus);
                g.drawRoundedRectangle (area.reduced (0.5f), cornerRadius, 1.0f);
            }

            g.setColour (lit ? p.textBright : p.textMuted);
            g.setFont (juce::FontOptions (TextSize::body));
            g.drawText (getButtonText(), getLocalBounds().reduced (Space::xs, 0), juce::Justification::centredLeft, true);
        }
    };
} // namespace

//==============================================================================
// A list of devices in the column, one under another as FL Studio's mixer stacks its slots: a channel's effects, with a
// button after them that adds one. A container is one of them, alone: its chains and their devices are beside the column,
// where it shows (ContainerEditor.h; the owner, 2026-11-09: in the column they made it "very busy and cluttered"). A device's
// name dragged moves it among its neighbours, a line showing where meanwhile.
struct DevicesView::DeviceList : public juce::Component,
                                 public juce::DragAndDropTarget
{
    DeviceList (DevicesView&, TrackID channelTrack);

    void refresh(); // a slot for each device as it is now, kept while its device is here, and each shown again
    void updateValues();
    int getPreferredHeight() const;
    void resized() override;

    bool isInterestedInDragSource (const SourceDetails&) override;
    void itemDragMove (const SourceDetails&) override;
    void itemDragExit (const SourceDetails&) override;
    void itemDropped (const SourceDetails&) override;
    void paintOverChildren (juce::Graphics&) override;
    int dropIndexAt (juce::Point<int>) const; // the slot a drop there goes before

    DevicesView& view;
    const TrackID track;
    DeviceItems<Slot> slots;
    bool refreshed = false; // once: then a device that appears is one just added, and shows
    juce::TextButton addButton { "+ Effect" };
    int dropIndex = -1;
};

//==============================================================================
// A device's line in the column: an effect's switch, its name (click to show it beside the column and select it, right-click
// for its menu, drag to move it) and its mix; while it shows, lit (a container's while it or a device of it shows), with its
// Presets and its window's button under them. What its sidechain listens to is chosen inside it, in its editor or a plug-in's
// window (ui/devices/SidechainMenus.h; the owner, 2026-11-10: a button here "takes up space and looks cluttered"). An
// instrument's has no switch (its track's mutes it) and shows its extras always, as it is alone.
struct DevicesView::Slot : public juce::Component
{
    Slot (DevicesView& v, const DeviceSlot& device, DevicePlace p, TrackID channelTrack)
        : view (v),
          place (p),
          track (channelTrack),
          shown (device)
    {
        setTitle (device.name);
        setRepaintsOnMouseActivity (true);
        power.setTooltip ("Turns the device on or off");
        power.onClick = [this] { setDeviceOn (view.context, shown.id, power.getToggleState()); };

        nameButton.onClickedWith = [this] (const juce::ModifierKeys& mods)
        {
            if (nameDrag != nullptr && nameDrag->endsDrag()) // a drag that moved it, let go over its name
                return;

            if (mods.isPopupMenu())
                view.showMenu (*this);
            else
                view.select (shown, mods);
        };

        // An effect's switch, and a drag on its name moves it (DeviceList::itemDropped()); an instrument has neither (its
        // track's switch mutes it).
        if (place != DevicePlace::instrument)
        {
            addAndMakeVisible (power);
            nameDrag =
                std::make_unique<EffectNameDrag> (nameButton, [this] { return shown.frozen ? std::nullopt : std::optional (shown.id); });
        }

        // Every device's mix, in one place: its line, as FL Studio's mixer slots have it.
        if (device.hasMix)
            addMixKnob (*this, mixKnob, mixAttachment, view.context, device);

        // Its presets, Phazite's and the user's, and Save Preset... (a container's load as new ones, from the browser).
        if (! device.isContainer)
        {
            presetsButton = std::make_unique<juce::TextButton> ("Presets");
            presetsButton->setTitle ("Presets");
            presetsButton->setTooltip ("Phazite's presets for it, by kind of sound, and yours: the one you pick takes the place of its "
                                       "settings. And Save Preset...");
            presetsButton->onClick = [this]
            {
                if (view.onShowPresets != nullptr)
                    view.onShowPresets (shown.id, shown.name, *presetsButton);
            };
            addChildComponent (*presetsButton);
        }

        // A plug-in's own window; or one of Phazite's own in a window of its own when the user wants, which then shows it:
        // beside the column, a word says so meanwhile (app/PluginWindow.h).
        if (device.opensWindow)
            windowButton = std::make_unique<PluginWindowButton> (view.context, device.id);
        else if (device.popsOut)
        {
            windowButton = std::make_unique<IconButton> ("Open in a window", Icon::detach);
            windowButton->setClickingTogglesState (false);
            windowButton->onClick = [this] { view.popOut (shown); };
        }

        if (windowButton != nullptr)
            addChildComponent (*windowButton);

        addAndMakeVisible (nameButton);
        show (device);
    }

    // Shows it as it is now.
    void show (const DeviceSlot& device)
    {
        shown = device;
        setTitle (device.name);
        nameButton.setButtonText (device.name);
        nameButton.setTitle (device.name);
        const auto moves = place == DevicePlace::instrument ? juce::String() : juce::String ("; drag it to move it");
        nameButton.setTooltip (device.frozen        ? "Frozen with its track: unfreeze the track (its snowflake) to change it"
                               : device.opensWindow ? "Click to show its key knobs and open its window; right-click for its menu" + moves
                                                    : "Click to show it; right-click for its menu" + moves);
        power.setToggleState (device.isOn, juce::dontSendNotification);

        if (windowButton != nullptr && device.popsOut)
        {
            windowButton->setToggleState (device.windowOpen, juce::dontSendNotification);
            windowButton->setTooltip (device.windowOpen ? "It is in its own window: click to bring the window to the front"
                                                        : "Shows it in a window of its own, out of the dock");
        }

        // A frozen device's sound is in its track's file: its controls are off until the track is unfrozen.
        for (auto* control : std::initializer_list<juce::Component*> { &power, windowButton.get(), presetsButton.get() })
            if (control != nullptr)
                control->setEnabled (! device.frozen);

        for (auto* knob : mixKnob)
            knob->setEnabled (! device.frozen);

        repaint();
    }

    // Lit while it shows beside the column: a container while it or a device of it shows (DevicesView::isOpen()).
    bool isShownBeside() const { return view.isOpen (shown.id); }
    bool hasExtras() const { return (place == DevicePlace::instrument || isShownBeside()) && ! shown.isContainer; } // a container has none

    int getPreferredHeight() const { return slotHeight + (hasExtras() ? extrasHeight : 0); }

    void updateValues()
    {
        if (mixAttachment != nullptr)
            mixAttachment->update();
    }

    void paint (juce::Graphics& g) override
    {
        // Its line: lit while it shows, a wash under the pointer; while it is selected, washed in the accent as a mixer slot is
        // (DeviceSlots), and outlined in it, as a list's row, so that effects Ctrl- or Shift-clicked to group stand out as much
        // as the one that shows (the owner, 2026-11-08).
        const auto& p = getPalette (*this);
        const auto line = getLocalBounds().removeFromTop (slotHeight + (hasExtras() ? extrasHeight : 0)).toFloat();

        if (isShownBeside())
        {
            g.setColour (p.selectedInactive);
            g.fillRoundedRectangle (line, cornerRadius);
        }
        else if (isMouseOver (true))
        {
            g.setColour (p.hover);
            g.fillRoundedRectangle (line, cornerRadius);
        }

        if (view.context.getSongSelection().isSelected (shown.id))
        {
            g.setColour (p.accent.withAlpha (selectionWash));
            g.fillRoundedRectangle (line, cornerRadius);
            g.setColour (p.accent);
            g.drawRoundedRectangle (line.reduced (0.5f), cornerRadius, 1.0f);
        }
    }

    void paintOverChildren (juce::Graphics& g) override
    {
        // A frozen device shows faint.
        if (shown.frozen)
            g.fillAll (getPalette (*this).surface.withAlpha (1.0f - FrozenTint::frozenDevice));
    }

    void resized() override
    {
        auto area = getLocalBounds();
        auto line = area.removeFromTop (slotHeight).reduced (Space::xs, 2);
        nameButton.setToggleState (isShownBeside(), juce::dontSendNotification);

        if (power.isVisible())
            power.setBounds (line.removeFromLeft (line.getHeight()));

        if (! mixKnob.isEmpty())
        {
            mixKnob.getFirst()->setBounds (line.removeFromRight (mixSize).withSizeKeepingCentre (mixSize, mixSize));
            line.removeFromRight (Space::xs);
        }

        nameButton.setBounds (line);

        // Under it while it shows: its Presets and its window's button, in that order.
        const auto extras = hasExtras();

        for (auto* control : std::initializer_list<juce::Component*> { presetsButton.get(), windowButton.get() })
            if (control != nullptr)
                control->setVisible (extras);

        if (extras)
        {
            auto row = area.removeFromTop (extrasHeight).reduced (Space::xs, 1).withTrimmedBottom (Space::xs);

            if (presetsButton != nullptr)
            {
                presetsButton->setBounds (row.removeFromLeft (presetsWidth));
                row.removeFromLeft (Space::xs);
            }

            if (windowButton != nullptr)
                windowButton->setBounds (row.removeFromLeft (windowButtonWidth));
        }
    }

    DevicesView& view;
    const DevicePlace place;
    const TrackID track;
    DeviceSlot shown;
    PowerSwitch power; // an effect's
    FlatName nameButton;
    std::unique_ptr<EffectNameDrag> nameDrag; // an effect's, moved by its name
    juce::OwnedArray<Knob> mixKnob;
    std::unique_ptr<MixAttachment> mixAttachment;
    std::unique_ptr<juce::TextButton> presetsButton; // a device's, not a container's
    std::unique_ptr<IconButton> windowButton;        // a plug-in's, or one of Phazite's own that pops out
};

//==============================================================================
DevicesView::DeviceList::DeviceList (DevicesView& v, TrackID channelTrack)
    : view (v),
      track (channelTrack)
{
    setTitle ("Effects");
    addButton.onClick = [this] { showEffectMenu (view.context, track, addButton); };
    addButton.setTitle ("Add effect");
    addButton.setTooltip ("Adds an effect, which changes the sound, such as a reverb: built in or a plug-in");
    addAndMakeVisible (addButton);
    refresh();
}

void DevicesView::DeviceList::refresh()
{
    // A device that wasn't here before, once the list has shown its devices, was just added: it shows (one of Phazite's own,
    // or a container: a plug-in's controls are in its window).
    std::optional<DeviceID> added;

    slots.show (
        getEffects (view.context, track),
        [this, &added] (const DeviceSlot& device)
        {
            if (refreshed && ! device.opensWindow)
                added = device.id;

            auto slot = std::make_unique<Slot> (view, device, DevicePlace::effect, track);
            addAndMakeVisible (*slot);
            return slot;
        },
        [] (Slot& slot, const DeviceSlot& device) { slot.show (device); });

    if (added.has_value())
        view.rememberShown (*added, Page::effects);

    refreshed = true;
    addButton.setEnabled (view.context.hasProject());
    resized();
}

void DevicesView::DeviceList::updateValues()
{
    for (auto* slot : slots)
        slot->updateValues();
}

int DevicesView::DeviceList::getPreferredHeight() const
{
    auto height = 0;

    for (auto* slot : slots)
        height += slot->getPreferredHeight() + slotGap;

    return height + controlHeight;
}

void DevicesView::DeviceList::resized()
{
    auto area = getLocalBounds();

    for (auto* slot : slots)
    {
        slot->setBounds (area.removeFromTop (slot->getPreferredHeight()));
        slot->resized(); // as tall as before, perhaps, but showing its extras or not now
        area.removeFromTop (slotGap);
    }

    addButton.setBounds (area.removeFromTop (controlHeight).reduced (0, 2));
}

bool DevicesView::DeviceList::isInterestedInDragSource (const SourceDetails& details)
{
    const auto effect = getDraggedEffect (details.description);
    return effect.has_value() && slots.find (*effect) != nullptr;
}

int DevicesView::DeviceList::dropIndexAt (juce::Point<int> position) const
{
    return getDropIndex (getItemBounds (slots), position.y, slotHeight); // by the middle of each one's line
}

void DevicesView::DeviceList::itemDragMove (const SourceDetails& details)
{
    if (const auto index = dropIndexAt (details.localPosition); index != dropIndex)
    {
        dropIndex = index;
        repaint();
    }
}

void DevicesView::DeviceList::itemDragExit (const SourceDetails&)
{
    dropIndex = -1;
    repaint();
}

void DevicesView::DeviceList::itemDropped (const SourceDetails& details)
{
    const auto index = dropIndexAt (details.localPosition);
    dropIndex = -1;
    repaint();

    if (const auto effect = getDraggedEffect (details.description))
        if (const auto places = getPlacesMoved (slots.getOrder(), *effect, index); places != 0)
        {
            moveEffect (view.context, *effect, places);
            view.songChanged ({ .devices = true }); // at once, before the song's change comes
        }
}

void DevicesView::DeviceList::paintOverChildren (juce::Graphics& g)
{
    // Where a dragged effect would go: a line between the slots.
    if (dropIndex >= 0)
        if (const auto y = getDropLineY (getItemBounds (slots), dropIndex, slotGap))
            drawDropLine (g, *this, *y);
}

//==============================================================================
// The column's devices and modulators, which scroll up and down together when they don't fit: under a heading that folds
// them, the instrument (or a button that chooses one) or the effects; then the modulators and macros.
struct DevicesView::Column : public juce::Component
{
    explicit Column (DevicesView& v)
        : view (v),
          modulators (v.context)
    {
        setTitle ("Devices and modulators");

        for (auto* header : { &devicesHeader, &modulatorsHeader })
        {
            header->setToggleState (true, juce::dontSendNotification);
            header->onClick = [this] { view.resized(); };
            addAndMakeVisible (header);
        }

        modulatorsHeader.setTooltip ("Folds the modulators and macros, or shows them again");

        instrumentButton.onClick = [this]
        {
            if (view.channel.has_value())
                showInstrumentMenu (view.context, *view.channel, instrumentButton);
        };
        addChildComponent (instrumentButton);
        addAndMakeVisible (modulators);
    }

    // For the channel and the page, as they are now.
    void refresh()
    {
        const auto onInstrumentPage = view.page == Page::instrument;
        const auto channelTrack = view.channel.value_or (TrackID());

        // The instrument: its slot, made again for another one.
        const auto instrumentNow =
            view.channel.has_value() && channelTrack.isValid() ? getInstrument (view.context, channelTrack) : std::nullopt;

        if (! instrumentNow.has_value())
            instrument = nullptr;
        else if (instrument == nullptr || instrument->shown.id != instrumentNow->id)
            addAndMakeVisible (*(instrument = std::make_unique<Slot> (view, *instrumentNow, DevicePlace::instrument, channelTrack)));
        else
            instrument->show (*instrumentNow);

        // The effects, kept while the channel shows.
        if (! view.channel.has_value())
            effects = nullptr;
        else if (effects == nullptr || effects->track != channelTrack)
            addAndMakeVisible (*(effects = std::make_unique<DeviceList> (view, channelTrack)));
        else
            effects->refresh();

        view.showInstrumentButton();

        devicesHeader.set (onInstrumentPage ? "Instrument" : "Effects", {},
                           onInstrumentPage || effects == nullptr ? 0 : effects->slots.size());
        devicesHeader.setTitle (onInstrumentPage ? "Instrument" : "Effects");
        devicesHeader.setTooltip (onInstrumentPage ? "Folds the instrument, or shows it again" : "Folds the effects, or shows them again");
        modulatorsHeader.set ("Modulators", {}, (int) getModulators (view.context, getModulatorTrack()).size());
        resized();
    }

    TrackID getModulatorTrack() const
    {
        // The master's modulators are its track's.
        return ! view.channel.has_value() ? TrackID() : view.channel->isValid() ? *view.channel : getMasterTrack (view.context);
    }

    juce::Component* getDevices() const
    {
        if (view.page == Page::instrument)
            return instrument != nullptr          ? static_cast<juce::Component*> (instrument.get())
                   : instrumentButton.isVisible() ? const_cast<juce::TextButton*> (&instrumentButton)
                                                  : nullptr;

        return effects.get();
    }

    int getDevicesHeight() const
    {
        if (view.page == Page::instrument)
            return instrument != nullptr ? instrument->getPreferredHeight() : instrumentButton.isVisible() ? controlHeight : 0;

        return effects != nullptr ? effects->getPreferredHeight() : 0;
    }

    int getPreferredHeight() const
    {
        auto height = devicesHeader.getPreferredHeight();

        if (devicesHeader.getToggleState())
            height += getDevicesHeight();

        height += Space::s + modulatorsHeader.getPreferredHeight();

        if (modulatorsHeader.getToggleState())
            height += modulators.getPreferredHeight();

        return height;
    }

    void updateValues()
    {
        if (instrument != nullptr && view.page == Page::instrument)
            instrument->updateValues();

        if (effects != nullptr && view.page == Page::effects)
            effects->updateValues();

        modulators.updateValues();
    }

    void resized() override
    {
        auto area = getLocalBounds();
        devicesHeader.setBounds (area.removeFromTop (devicesHeader.getPreferredHeight()));
        auto* devices = getDevices();

        for (auto* each : std::initializer_list<juce::Component*> { instrument.get(), effects.get() })
            if (each != nullptr && each != devices)
                each->setVisible (false);

        if (devices != nullptr)
        {
            devices->setVisible (devicesHeader.getToggleState());

            if (devices->isVisible())
            {
                devices->setBounds (area.removeFromTop (getDevicesHeight()));
                devices->resized();
            }
        }

        area.removeFromTop (Space::s);
        modulatorsHeader.setBounds (area.removeFromTop (modulatorsHeader.getPreferredHeight()));
        modulators.setVisible (modulatorsHeader.getToggleState());
        modulators.setBounds (area.removeFromTop (modulators.isVisible() ? modulators.getPreferredHeight() : 0));
    }

    DevicesView& view;
    SectionHeader devicesHeader { "Effects", SectionHeader::Style::group };
    SectionHeader modulatorsHeader { "Modulators", SectionHeader::Style::group };
    std::unique_ptr<Slot> instrument;    // the channel's, on the Instrument page
    std::unique_ptr<DeviceList> effects; // its effects, on the Effects page
    juce::TextButton instrumentButton;
    ModulatorSlots modulators;
};

//==============================================================================
// What shows a container, or a device in one, beside the column. Along its top, where it is: the container's name (double-
// click to rename it); for a device in it, the container's name and its chain's, each a step back to the container's chains,
// then the device's, with its Presets and its window's button at the end, as its line in the column would have them (the
// owner, 2026-11-09: so that "you can also see that you are modifying an effect inside of a container/chain"). Under it, the
// container's eight macros, which a grip drags onto a knob of its devices or its chains, as Ableton's racks show theirs;
// beside them, the container's chains (ContainerEditor.h), or the device of it that shows.
struct DevicesView::ContainerFrame : public juce::Component,
                                     public DevicesView::Body
{
    ContainerFrame (DevicesView& v, DeviceID id, std::optional<DeviceSlot> shownDevice, std::unique_ptr<Body> shownInside)
        : view (v),
          context (v.context),
          container (id),
          device (std::move (shownDevice)),
          inner (std::move (shownInside))
    {
        setTitle (device.has_value() ? "Device in a container" : "Container");
        name.setFont (juce::FontOptions (TextSize::body, juce::Font::bold));
        name.setMinimumHorizontalScale (1.0f);

        if (device.has_value())
            addPath();
        else
        {
            name.setEditable (false, true, false);
            name.setTooltip ("The container's name: double-click to rename it");
            name.onTextChange = [this] { renameContainer (context, container, name.getText()); };
        }

        addAndMakeVisible (name);

        for (const auto& macro : getContainerMacros (context, container))
            addAndMakeVisible (macros.add (new Macro (context, macro)));

        if (inner != nullptr)
            addAndMakeVisible (inner->getComponent());

        refresh();
    }

    juce::Component& getComponent() override { return *this; }
    Fit getFit() const override { return Fit::toWidth; }

    // For a device in it: the way back to the container's chains, and the device's own buttons.
    void addPath()
    {
        // Each step shows the container's chains in the device's place, which takes this frame away: what that needs is
        // copied first. The chain's step shows its chain's card, where the chains are more than the dock shows.
        for (auto* crumb : { &containerCrumb, &chainCrumb })
        {
            crumb->onClick = [this, crumb]
            {
                auto& owner = view;
                const auto id = container;
                const auto chain = crumb == &chainCrumb ? getChainOf (context, device->id) : DeviceID();
                owner.context.getSongSelection().selectOnly (id);
                owner.setOpen (id, true);

                if (owner.body != nullptr)
                    owner.body->showChain (chain);
            };

            addAndMakeVisible (crumb);
        }

        for (auto* separator : { &firstSeparator, &secondSeparator })
        {
            separator->setText (juce::String::fromUTF8 ("\xe2\x80\xba"), juce::dontSendNotification); // ›
            separator->setJustificationType (juce::Justification::centred);
            separator->setInterceptsMouseClicks (false, false);
            separator->setAccessible (false);
            setThemeColour (*separator, juce::Label::textColourId, &Palette::textMuted);
            addAndMakeVisible (separator);
        }

        // Its presets and its window, at the path's end.
        if (! device->isContainer)
        {
            presetsButton = std::make_unique<juce::TextButton> ("Presets");
            presetsButton->setTitle ("Presets");
            presetsButton->setTooltip ("Phazite's presets for it, by kind of sound, and yours: the one you pick takes the place of its "
                                       "settings. And Save Preset...");
            presetsButton->onClick = [this]
            {
                if (view.onShowPresets != nullptr)
                    view.onShowPresets (device->id, device->name, *presetsButton);
            };
            addAndMakeVisible (*presetsButton);
        }

        if (device->opensWindow)
            windowButton = std::make_unique<PluginWindowButton> (context, device->id);
        else if (device->popsOut)
        {
            windowButton = std::make_unique<IconButton> ("Open in a window", Icon::detach);
            windowButton->setClickingTogglesState (false);
            windowButton->setToggleState (device->windowOpen, juce::dontSendNotification);
            windowButton->setTooltip (device->windowOpen ? "It is in its own window: click to bring the window to the front"
                                                         : "Shows it in a window of its own, out of the dock");
            windowButton->onClick = [this]
            {
                // In its window, its editor here gives way to a word, and this frame to another.
                auto& owner = view;
                const auto shown = *device;
                owner.popOut (shown);
            };
        }

        if (windowButton != nullptr)
            addAndMakeVisible (*windowButton);
    }

    void refresh() override
    {
        // Where it is, as the song names it now.
        const auto containerName = getContainerName (context, container);

        if (device.has_value())
        {
            const auto chain = getChain (context, getChainOf (context, device->id));
            containerCrumb.setButtonText (containerName);
            containerCrumb.setTitle ("Back to " + containerName);
            containerCrumb.setTooltip ("The container it is in: click to show its chains");
            chainCrumb.setButtonText (chain.has_value() ? chain->name : juce::String());
            chainCrumb.setTitle (chain.has_value() ? "Back to " + chain->name : juce::String());
            chainCrumb.setTooltip ("The chain it is in"
                                   + (chain.has_value() && chain->part.isNotEmpty() ? " (" + chain->part + ")" : juce::String())
                                   + ": click to show the container's chains");
            name.setText (device->name, juce::dontSendNotification);
            name.setTitle (device->name);
        }
        else if (! name.isBeingEdited())
        {
            name.setText (containerName, juce::dontSendNotification);
        }

        const auto infos = getContainerMacros (context, container);

        for (size_t i = 0; i < infos.size() && (int) i < macros.size(); ++i)
            macros[(int) i]->show (infos[i].name);

        // The container itself: its chains, as they are now.
        if (inner != nullptr)
            inner->refresh();

        resized();
    }

    // A frozen track's: its macros and what shows beside them are off, faint; the way back to the chains isn't.
    void setFrozen (bool frozen)
    {
        auto* innerComponent = inner != nullptr ? &inner->getComponent() : nullptr;

        for (auto* part : std::initializer_list<juce::Component*> { innerComponent, presetsButton.get(), windowButton.get() })
            if (part != nullptr)
                part->setEnabled (! frozen);

        for (auto* macro : macros)
        {
            macro->setEnabled (! frozen);
            macro->setAlpha (frozen ? FrozenTint::frozenDevice : 1.0f);
        }

        if (innerComponent != nullptr)
            innerComponent->setAlpha (frozen ? FrozenTint::frozenDevice : 1.0f);
    }

    void updateValues() override
    {
        for (auto* macro : macros)
            macro->attachment.update();

        if (inner != nullptr)
            inner->updateValues();
    }

    void showSelection() override
    {
        if (inner != nullptr)
            inner->showSelection();
    }

    void showChain (DeviceID chain) override
    {
        if (inner != nullptr)
            inner->showChain (chain);
    }

    // The device of it beside the macros; the frame itself, with the container's chains or a word in the device's place.
    juce::Component& getDeviceShown() override
    {
        return inner != nullptr && ! showsWord() && ! showsChains() ? inner->getComponent() : *this;
    }

    int getHeightAtWidth (int width) const override { return getNeededHeight (width); }

    bool showsWord() const { return inner != nullptr && inner->getFit() == Fit::word; }

    // The container itself: its chains, whose own top line is beside its name, over its macros.
    bool showsChains() const { return inner != nullptr && inner->isChains(); }

    // The macros in two columns beside a device of it or its chains, in four beside a word.
    int getMacroColumns() const { return showsWord() ? 4 : 2; }
    int getMacrosWidth() const { return 2 * Space::s + getMacroColumns() * macroWidth; }

    int getMacrosHeight() const
    {
        const auto rows = (macros.size() + getMacroColumns() - 1) / getMacroColumns();
        return 2 * Space::s + rows * (macroHeight + macroGap) - macroGap;
    }

    void paint (juce::Graphics& g) override
    {
        // A line under where it is; under it, the macros' panel behind them.
        const auto& p = getPalette (*this);
        g.setColour (p.border);
        g.fillRect (0, controlHeight + Space::s / 2, getWidth(), 1);

        auto area = getLocalBounds();
        area.removeFromTop (pathHeight);
        g.setColour (p.surfaceRaised);
        g.fillRoundedRectangle (area.removeFromLeft (getMacrosWidth()).toFloat().reduced (1.0f), cardCornerRadius);
    }

    void resized() override
    {
        // Along the top, where it is; for the container itself, its name over its macros alone, its chains' own top line
        // beside it.
        auto area = getLocalBounds();
        auto top = area.removeFromTop (controlHeight);
        auto path = (showsChains() ? top.withWidth (getMacrosWidth()) : top).reduced (Space::s, 0);
        area.removeFromTop (pathHeight - controlHeight);

        // Where it is: the container's name, or the way back to it, its chain, and the device's name, with the device's
        // Presets and window's button at the end.
        if (device.has_value())
        {
            if (windowButton != nullptr)
            {
                windowButton->setBounds (
                    path.removeFromRight (windowButtonWidth).withSizeKeepingCentre (windowButtonWidth, windowButtonWidth));
                path.removeFromRight (Space::xs);
            }

            if (presetsButton != nullptr)
            {
                presetsButton->setBounds (path.removeFromRight (presetsWidth).reduced (0, 2));
                path.removeFromRight (Space::xs);
            }

            const auto crumbWidth = [&path] (const juce::Button& crumb)
            {
                const auto wanted = juce::GlyphArrangement::getStringWidth (juce::FontOptions (TextSize::body), crumb.getButtonText());
                return std::min (juce::roundToInt (wanted) + 2 * Space::xs + 1, path.getWidth() / 3);
            };

            containerCrumb.setBounds (path.removeFromLeft (crumbWidth (containerCrumb)).reduced (0, 2));
            firstSeparator.setBounds (path.removeFromLeft (separatorWidth));
            chainCrumb.setBounds (path.removeFromLeft (crumbWidth (chainCrumb)).reduced (0, 2));
            secondSeparator.setBounds (path.removeFromLeft (separatorWidth));
        }

        name.setBounds (path);

        // The macros, then beside them the chains or the device.
        auto left = area.removeFromLeft (getMacrosWidth()).reduced (Space::s);
        const auto columns = getMacroColumns();

        for (int i = 0; i < macros.size(); ++i)
            macros[i]->setBounds (left.getX() + (i % columns) * macroWidth, left.getY() + (i / columns) * (macroHeight + macroGap),
                                  macroWidth, macroHeight);

        // The device beside them, as tall as it needs at its width, as one shows beside the column alone; the chains from the
        // top, as tall as all of it.
        if (inner == nullptr)
            return;

        area.removeFromLeft (Space::s);

        if (showsChains())
            area = area.withTop (0);

        auto& shown = inner->getComponent();

        switch (inner->getFit())
        {
            case Fit::toWidth:
                shown.setBounds (area.withHeight (std::max (area.getHeight(), inner->getHeightAtWidth (area.getWidth()))));
                break;
            case Fit::word:
                shown.setBounds (area.reduced (Space::s).withHeight (std::min (area.getHeight(), noteHeight)));
                break;
            case Fit::ownSize:
                shown.setTopLeftPosition (area.getTopLeft());
                break;
        }
    }

    // As tall as where it is with the macros under it, and the device under it needs at the width it has (the chains, from
    // the top).
    int getNeededHeight (int width) const
    {
        auto needed = pathHeight + getMacrosHeight();
        const auto innerTop = showsChains() ? 0 : pathHeight;

        if (inner == nullptr)
            return needed;

        switch (inner->getFit())
        {
            case Fit::toWidth:
                return std::max (needed, innerTop + inner->getHeightAtWidth (width - getMacrosWidth() - Space::s));
            case Fit::ownSize:
                return std::max (needed, innerTop + inner->getComponent().getHeight());
            case Fit::word:
                break;
        }

        return needed;
    }

    DevicesView& view;
    ProjectContext& context;
    const DeviceID container;
    const std::optional<DeviceSlot> device; // the device of it that shows; none for the container itself
    juce::Label name;                       // the container's, or the device's
    Crumb containerCrumb, chainCrumb;
    juce::Label firstSeparator, secondSeparator;
    std::unique_ptr<juce::TextButton> presetsButton;
    std::unique_ptr<IconButton> windowButton;
    juce::OwnedArray<Macro> macros;
    std::unique_ptr<Body> inner;
};

//==============================================================================
DevicesView::DevicesView (CommandBridge& bridge, ProjectContext& projectContext)
    : DisplayTicker::Display (static_cast<juce::Component&> (*this), 15.0),
      commands (bridge),
      context (projectContext)
{
    setOpaque (true); // it fills itself, so what is behind it needn't repaint with it
    setTitle ("Devices");
    setWantsKeyboardFocus (true); // F6 and Shift+F6 give it the keys (and a screen reader its name), and Tab its controls
    nameLabel.setFont (juce::FontOptions (TextSize::body, juce::Font::bold));
    nameLabel.setMinimumHorizontalScale (1.0f); // a long name ends in "...", whole in its tooltip
    kindLabel.setFont (juce::FontOptions (TextSize::small));
    kindLabel.setMinimumHorizontalScale (1.0f);

    column = std::make_unique<Column> (*this);
    columnView.setTitle ("Devices and modulators in the column"); // what screen readers say as the keys go to them, to scroll them
    columnView.setViewedComponent (column.get(), false);
    columnView.setScrollBarsShown (true, false);
    bodyView.setTitle ("Controls");
    bodyView.setScrollBarsShown (true, false);

    for (auto* c : std::initializer_list<juce::Component*> { &nameLabel, &kindLabel, &columnView, &bodyView })
        addAndMakeVisible (c);

    hint.setFont (juce::FontOptions (TextSize::body));
    hint.setJustificationType (juce::Justification::topLeft);
    addChildComponent (hint);
    lookAndFeelChanged();

    context.addListener (this);
    context.getSongSelection().addChangeListener (this);
    followSelection();
}

DevicesView::~DevicesView()
{
    cancelPendingUpdate();
    context.getSongSelection().removeChangeListener (this);
    context.removeListener (this);
    bodyView.setViewedComponent (nullptr, false);
    body = nullptr;
    columnView.setViewedComponent (nullptr, false);
    column = nullptr;
}

void DevicesView::lookAndFeelChanged()
{
    const auto& p = getPalette (*this);
    kindLabel.setColour (juce::Label::textColourId, p.textMuted);
    hint.setColour (juce::Label::textColourId, p.textMuted);

    if (column != nullptr)
        showInstrumentButton(); // its tint, while the track asks for an instrument
}

juce::Component* DevicesView::findPanel (DeviceID id) const
{
    // On the Instrument page, the instrument; on the Effects page, an effect. A container's devices are in its chains, beside
    // the column where it shows.
    if (page == Page::instrument)
        return column->instrument != nullptr && column->instrument->shown.id == id ? column->instrument.get() : nullptr;

    return column->effects != nullptr ? column->effects->slots.find (id) : nullptr;
}

std::optional<DeviceSlot> DevicesView::findDeviceSlot (DeviceID id) const
{
    if (! id.isValid())
        return {};

    // In the column, its slot's; in a container there, the container's chains'.
    if (auto* slot = static_cast<Slot*> (findPanel (id)))
        return slot->shown;

    if (const auto container = getContainerOf (context, id); container.isValid() && findPanel (container) != nullptr)
        for (const auto& device : getContainerDevices (context, container))
            if (device.id == id)
                return device;

    return {};
}

juce::Component* DevicesView::getShownBody() const
{
    // A device of a container, beside the container's macros; or the container itself, its macros and its chains.
    return body != nullptr ? &body->getDeviceShown() : nullptr;
}

DevicesView::Page DevicesView::getPageOf (DeviceID id) const
{
    // A track's instrument, and the devices of its instrument container.
    if (const auto deviceChannel = getDeviceChannel (context, id); deviceChannel.has_value() && deviceChannel->isValid())
        if (const auto instrument = getInstrument (context, *deviceChannel);
            instrument.has_value() && (instrument->id == id || getContainerOf (context, id) == instrument->id))
            return Page::instrument;

    return Page::effects;
}

DeviceID DevicesView::getShownDevice() const
{
    if (! channel.has_value())
        return {};

    // The instrument; or a device of its instrument container, remembered, while it is still there.
    if (page == Page::instrument)
    {
        if (column->instrument == nullptr)
            return {};

        if (const auto found = shownInstrumentParts.find (*channel);
            found != shownInstrumentParts.end() && found->second.isValid() && findDeviceSlot (found->second).has_value())
            return found->second;

        return column->instrument->shown.id;
    }

    // The effect remembered, or a device of a container among them, while it is still there; else the first that isn't a
    // plug-in (a plug-in shows when chosen).
    if (column->effects == nullptr)
        return {};

    if (const auto found = shownEffects.find (*channel); found != shownEffects.end())
        return found->second.isValid() && findDeviceSlot (found->second).has_value() ? found->second : DeviceID();

    for (auto* slot : column->effects->slots)
        if (! slot->shown.opensWindow)
            return slot->shown.id;

    return {};
}

void DevicesView::showPage (Page newPage)
{
    if (newPage == page)
        return;

    page = newPage;
    refresh();
}

bool DevicesView::isOpen (DeviceID id) const
{
    if (! id.isValid())
        return false;

    // The container of the device that shows is open too, its macros beside it.
    const auto shown = getShownDevice();
    return shown == id || (shown.isValid() && getContainerOf (context, shown) == id);
}

void DevicesView::rememberShown (DeviceID id, Page onPage)
{
    if (channel.has_value())
        (onPage == Page::instrument ? shownInstrumentParts : shownEffects)[*channel] = id;
}

void DevicesView::setOpen (DeviceID id, bool open)
{
    if (! channel.has_value())
        return;

    // In its window, it opens there: one editor at a time.
    if (open && isDeviceWindowOpen (context, id))
    {
        showDeviceWindow (context, id);
        return;
    }

    if (open)
        rememberShown (id, page);
    else if (isOpen (id))
        rememberShown ({}, page);

    refresh();
}

void DevicesView::showDevice (DeviceID id)
{
    if (const auto deviceChannel = getDeviceChannel (context, id))
        setChannel (deviceChannel);

    // On its page, beside the column; and its slot in view in the column, or its container's (as it shows, while it can't be
    // seen).
    showPage (getPageOf (id));
    setOpen (id, true);

    if (stale)
        slotToReveal = id;
    else
        revealSlot (id);
}

void DevicesView::revealSlot (DeviceID id)
{
    auto* slot = findPanel (id);

    if (slot == nullptr)
        slot = findPanel (getContainerOf (context, id));

    if (slot != nullptr)
    {
        const auto bounds = column->getLocalArea (slot, slot->getLocalBounds());
        auto y = columnView.getViewPositionY();

        if (bounds.getBottom() > y + columnView.getViewHeight())
            y = bounds.getBottom() - columnView.getViewHeight();

        if (bounds.getY() < y)
            y = bounds.getY();

        columnView.setViewPosition (0, std::max (0, y));
    }
}

void DevicesView::select (const DeviceSlot& device, const juce::ModifierKeys& mods)
{
    auto& selection = context.getSongSelection();

    if (mods.isCommandDown() || mods.isShiftDown())
    {
        if (mods.isCommandDown() && selection.isSelected (device.id))
            selection.remove (device.id);
        else
            selection.add (device.id);

        return;
    }

    selection.selectOnly (device.id);

    // It shows beside the column (an instrument, or a device of an instrument container, on the Instrument page); a plug-in's
    // window, or one of Phazite's own devices' that shows it now, comes to the front.
    setOpen (device.id, true);

    if (device.opensWindow || device.windowOpen)
        showDeviceWindow (context, device.id);
}

void DevicesView::popOut (const DeviceSlot& device)
{
    // Out into its window, or the window to the front; beside the column, a word says so meanwhile.
    showDeviceWindow (context, device.id);
    songChanged ({ .devices = true });
}

void DevicesView::showMenu (Slot& slot)
{
    // Its place among its neighbours, for the menu's moves: an effect's in the column's list, an instrument alone.
    auto index = 0, count = 1;

    if (slot.place == DevicePlace::effect && column->effects != nullptr)
    {
        const auto& order = column->effects->slots.getOrder();
        index = (int) (std::find (order.begin(), order.end(), slot.shown.id) - order.begin());
        count = (int) order.size();
    }

    const juce::Component::SafePointer<DevicesView> safeThis (this);
    showDeviceMenu (context, commands, slot.shown, slot.place, slot.track, index, count, false, slot.nameButton,
                    [safeThis]
                    {
                        if (safeThis != nullptr)
                            safeThis->songChanged ({ .devices = true });
                    });
}

void DevicesView::showInstrumentButton()
{
    // On the Instrument page, a track without one has a button that chooses one, which asks for one while its notes make no
    // sound.
    auto& button = column->instrumentButton;
    const auto trackChannel = channel.has_value() && channel->isValid() ? phazite::getChannel (context, *channel) : std::nullopt;
    const auto needsButton = page == Page::instrument && trackChannel.has_value() && canHoldInstrument (context, *channel)
                             && ! getInstrument (context, *channel).has_value();
    const auto needs = trackChannel.has_value() && trackChannel->needsInstrument;
    const auto& p = getPalette (*this);
    button.setVisible (needsButton);
    button.setButtonText (needs ? "Choose instrument" : "+ Instrument");
    button.setTooltip (needs ? "This track has notes, but no instrument to play them, so they make no sound. Choose one: a synth or a "
                               "sampler"
                             : "Adds an instrument, which plays the track's notes: a synth or a sampler, built in or a plug-in");
    button.setColour (juce::TextButton::buttonColourId, needs ? p.surfaceRaised.interpolatedWith (p.warning, attentionTint)
                                                              : juce::Colours::transparentBlack); // clear, as other buttons
}

void DevicesView::followSelection()
{
    if (! context.hasProject())
    {
        setChannel ({});
        return;
    }

    // The channel of the device selected, else the selected track's (or live MIDI's: getInspectedChannel()).
    if (const auto devices = context.getSongSelection().getDevices(); ! devices.empty())
    {
        if (const auto deviceChannel = getDeviceChannel (context, devices.front()))
        {
            setChannel (deviceChannel);
            return;
        }
    }

    setChannel (getInspectedChannel (context));
}

void DevicesView::setChannel (std::optional<TrackID> newChannel)
{
    if (newChannel == channel && (column->effects != nullptr) == newChannel.has_value())
        return;

    channel = newChannel;
    column->instrument = nullptr;
    column->effects = nullptr;

    // The master's modulators are its track's: their few chips made at once, which closes the editor of one of the channel
    // before that shows over the window.
    column->modulators.setTrack (column->getModulatorTrack());
    showChannelName();
    columnToTop = true;
    slotToReveal = {};
    refresh();
}

void DevicesView::refresh()
{
    if (! isInSight (*this))
    {
        stale = true;

        // What shows a device that has gone goes at once, as it did while it showed.
        if (body != nullptr
            && (! getDeviceChannel (context, bodyDevice).has_value()
                || (bodyContainer.isValid() && ! getDeviceChannel (context, bodyContainer).has_value())))
        {
            bodyView.setViewedComponent (nullptr, false);
            body = nullptr;
            bodyDevice = {};
            bodyContainer = {};
        }

        return;
    }

    stale = false;
    column->refresh();
    showBody();
    resized();
    repaint();

    if (std::exchange (columnToTop, false))
        columnView.setViewPosition (0, 0);

    if (const auto id = std::exchange (slotToReveal, {}); id.isValid())
        revealSlot (id);
}

void DevicesView::showWhereStale()
{
    if (stale && isInSight (*this))
        triggerAsyncUpdate();
}

void DevicesView::handleAsyncUpdate()
{
    if (stale && isInSight (*this))
        refresh();
}

void DevicesView::showBody()
{
    const auto id = getShownDevice();
    const auto device = findDeviceSlot (id);
    const auto inWindow = device.has_value() && device->windowOpen;
    const auto frozen = device.has_value() && device->frozen;
    const auto container = device.has_value() ? (device->isContainer ? device->id : getContainerOf (context, device->id)) : DeviceID();

    // The same device as it was, in the same container (ungrouped, it is in none): only its container's names and chains,
    // which may have changed.
    if (body != nullptr && id == bodyDevice && container == bodyContainer && inWindow == bodyInWindow && frozen == bodyFrozen)
    {
        body->refresh();
        layOutBody();
        return;
    }

    bodyView.setViewedComponent (nullptr, false);
    body = nullptr;
    bodyDevice = id;
    bodyContainer = container;
    bodyInWindow = inWindow;
    bodyFrozen = frozen;

    if (device.has_value())
    {
        // What shows it: one of Phazite's own devices' editor (in its window, a word that says so), a plug-in's key knobs;
        // with its container's macros beside it, and where it is along their top, if it is in one; a container alone, its
        // chains beside its macros.
        std::unique_ptr<Body> shown;

        if (device->isContainer)
        {
            // A device's name clicked in a chain shows it here, as a click in the column does; an edit there shows at once.
            auto chains = std::make_unique<ChainsBody> (context, commands, device->id);
            chains->chains.onDeviceClicked = [this] (const DeviceSlot& clicked, const juce::ModifierKeys& mods) { select (clicked, mods); };
            chains->chains.onChanged = [this] { songChanged ({ .devices = true }); };
            shown = std::move (chains);
        }
        else if (device->windowOpen)
        {
            shown = std::make_unique<WordBody> ("It shows in a window of its own: its button brings the window to the front.",
                                                getPalette (*this));
        }
        else if (! device->opensWindow)
        {
            // A drum sampler's Swap tries the browser's sounds on a pad (onSwap: the app's browser).
            const auto swap = onSwap == nullptr ? std::function<void (int)>() : [this, sampler = device->id] (int pad)
            {
                if (onSwap != nullptr)
                    onSwap (sampler, pad);
            };

            if (auto editor = createDeviceEditor (context, device->id))
                shown = std::make_unique<EditorBody> (std::move (editor), swap);
        }

        if (shown == nullptr)
            shown = std::make_unique<KeyKnobs> (context, *device);

        // A frozen device's controls are off until its track is unfrozen; in a container, the way back to its chains isn't.
        if (container.isValid())
        {
            auto frame =
                std::make_unique<ContainerFrame> (*this, container, device->isContainer ? std::nullopt : device, std::move (shown));
            frame->setFrozen (frozen);
            body = std::move (frame);
        }
        else
        {
            body = std::move (shown);
            body->getComponent().setEnabled (! frozen);
            body->getComponent().setAlpha (frozen ? FrozenTint::frozenDevice : 1.0f);
        }
    }

    bodyView.setViewedComponent (body != nullptr ? &body->getComponent() : nullptr, false);

    // Nothing to show: why, or what to do.
    const auto trackChannel = channel.has_value() && channel->isValid() ? phazite::getChannel (context, *channel) : std::nullopt;
    const auto why =
        body != nullptr || ! channel.has_value() ? juce::String()
        : page == Page::effects
            ? juce::String ("Effects change the track's sound, as a reverb or a compressor does: add one with + Effect, at the left. A "
                            "click on one shows it here.")
        : ! channel->isValid() ? juce::String ("The master has no instrument: every track's sound comes to it. Its effects are in the "
                                               "Effects tab.")
        : canHoldInstrument (context, *channel)
            ? juce::String ("An instrument plays the track's notes: a synth or a sampler, built in or a plug-in. Choose one at the left.")
        : trackChannel.has_value() && trackChannel->kind == ChannelKind::returnTrack
            ? juce::String ("A return has no instrument: its sound comes from the tracks that send to it. Its effects are in the "
                            "Effects tab.")
            : juce::String ("A folder has no instrument: its sound comes from its tracks. Its effects are in the Effects tab.");
    hint.setText (why, juce::dontSendNotification);
    hint.setVisible (why.isNotEmpty());
    layOutBody();
}

void DevicesView::layOutBody()
{
    if (body == nullptr)
        return;

    // As wide as the room beside the column and as tall, or as tall as its least at that width (its editor in pages where it is
    // narrower), scrolled up and down only where the dock is shorter than that.
    const auto width = bodyView.getWidth(), height = bodyView.getHeight();
    const auto thickness = bodyView.getScrollBarThickness();
    auto& shown = body->getComponent();

    switch (body->getFit())
    {
        case Body::Fit::toWidth:
        {
            const auto w = width - (body->getHeightAtWidth (width) > height ? thickness : 0);
            shown.setSize (w, std::max (height, body->getHeightAtWidth (w)));
            break;
        }
        case Body::Fit::word:
            shown.setSize (width, std::min (height, noteHeight));
            break;
        case Body::Fit::ownSize:
            break;
    }
}

void DevicesView::showChannelName()
{
    if (! channel.has_value())
    {
        nameLabel.setText ({}, juce::dontSendNotification);
        kindLabel.setText ("No project open", juce::dontSendNotification);
        return;
    }

    if (! channel->isValid())
    {
        nameLabel.setText ("Master", juce::dontSendNotification);
        nameLabel.setTooltip ("Master");
        kindLabel.setText ("Where every track's sound goes", juce::dontSendNotification);
        return;
    }

    const auto shown = phazite::getChannel (context, *channel);
    nameLabel.setText (shown.has_value() ? shown->name : juce::String(), juce::dontSendNotification);
    nameLabel.setTooltip (nameLabel.getText()); // whole, where it ends in "..."

    kindLabel.setText (shown.has_value() ? describeKind (shown->kind) : juce::String(), juce::dontSendNotification);
    repaint();
}

bool DevicesView::windowsChanged() const
{
    // A device's window closed since it showed (they open only from popOut()): one in the column, or the one in a container
    // whose word shows beside the macros meanwhile.
    const auto closed = [this] (const DeviceSlot& device) { return device.windowOpen && ! isDeviceWindowOpen (context, device.id); };

    if (bodyInWindow && ! isDeviceWindowOpen (context, bodyDevice))
        return true;

    if (column->instrument != nullptr && closed (column->instrument->shown))
        return true;

    if (column->effects != nullptr)
        for (auto* slot : column->effects->slots)
            if (closed (slot->shown))
                return true;

    return false;
}

void DevicesView::paint (juce::Graphics& g)
{
    const auto& p = getPalette (*this);
    g.fillAll (p.surface);

    // The channel's color, along the column, as a track's header has it; and the line between the column and the rest.
    if (channel.has_value() && channel->isValid())
        if (const auto shown = phazite::getChannel (context, *channel))
        {
            g.setColour (shown->colour);
            g.fillRect (0, 0, colourBarHeight, getHeight());
        }

    g.setColour (p.border);
    g.fillRect (columnWidth - 1, 0, 1, getHeight());
}

void DevicesView::dragOperationStarted (const juce::DragAndDropTarget::SourceDetails& details)
{
    Knob::showModulatorTargets (readModulatorDrag (details.description));
}

void DevicesView::dragOperationEnded (const juce::DragAndDropTarget::SourceDetails&)
{
    Knob::showModulatorTargets ({});
}

void DevicesView::resized()
{
    // The column: the channel's name and kind, then its devices and modulators, scrolled only when they are more than it holds.
    auto area = getLocalBounds();
    auto side = area.removeFromLeft (columnWidth).reduced (Space::s);
    side.removeFromLeft (colourBarHeight);
    nameLabel.setBounds (side.removeFromTop (nameHeight));
    kindLabel.setBounds (side.removeFromTop (kindHeight));
    side.removeFromTop (Space::xs);
    columnView.setBounds (side);
    const auto scrolls = column->getPreferredHeight() > side.getHeight();
    column->setSize (side.getWidth() - (scrolls ? columnView.getScrollBarThickness() : 0), column->getPreferredHeight());
    column->resized();

    // Beside it, the device that shows, or a word in its place: its editor has its own edge at its sides.
    area.reduce (0, areaMargin);
    bodyView.setBounds (area);
    hint.setBounds (area.reduced (Space::s));
    layOutBody();
}

void DevicesView::projectChanged()
{
    shownEffects.clear(); // another project's devices can have the same IDs
    shownInstrumentParts.clear();
    channel.reset();
    bodyView.setViewedComponent (nullptr, false);
    body = nullptr;
    bodyDevice = {};
    bodyContainer = {};
    column->instrument = nullptr;
    column->effects = nullptr;
    followSelection();
}

void DevicesView::songChanged (const SongChanges& changes)
{
    if (changes.tracks)
    {
        // The channel shown may be gone: follow the selection, which no longer has it.
        if (channel.has_value() && channel->isValid() && ! phazite::getChannel (context, *channel).has_value())
        {
            channel.reset();
            followSelection();
            return;
        }

        showChannelName();
    }

    if (changes.devices || changes.clips || changes.modulation)
    {
        if (changes.modulation || changes.devices)
            column->modulators.refresh(); // and the editor of one that is gone (removed, or its adding undone) closes with its chip

        refresh();
    }
}

void DevicesView::changeListenerCallback (juce::ChangeBroadcaster*)
{
    followSelection();

    // The slots show which devices are selected, and a container's chains which of theirs are.
    for (auto* list : std::initializer_list<juce::Component*> { column->instrument.get(), column->effects.get() })
        if (list != nullptr)
            list->repaint();

    if (body != nullptr)
        body->showSelection();
}

void DevicesView::tick()
{
    column->updateValues();

    if (body != nullptr)
        body->updateValues();

    // A device's window closed (by its own close button, say): its slot shows it, and its editor beside the column.
    if (windowsChanged())
        refresh();
}
} // namespace phazite::ui
