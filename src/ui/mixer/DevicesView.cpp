// SPDX-License-Identifier: AGPL-3.0-or-later
#include "DevicesView.h"
#include "ContainerEditor.h"
#include "DeviceLists.h"
#include "StripParts.h"
#include "devices/core/Clock.h"
#include "model/arrangement/SongSelection.h"
#include "model/automation/AutomationModel.h"
#include "model/devices/DeviceHandle.h"
#include "model/mixer/ContainerModel.h"
#include "model/mixer/MixerModel.h"
#include "model/modulation/ModulationModel.h"
#include "ui/components/ModulatorDrag.h"
#include "ui/components/ParameterText.h"
#include "ui/components/PowerSwitch.h"
#include "ui/components/ToolRow.h"
#include "ui/devices/DeviceEditorBase.h"
#include "ui/devices/DeviceEditors.h"
#include "ui/devices/DeviceMenus.h"
#include "ui/devices/DrumSamplerEditor.h"
#include "ui/devices/SidechainMenus.h"
#include "ui/input/CommandBridge.h"
#include "ui/input/LibraryDrag.h"
#include "ui/theme/ButtonRole.h"
#include "ui/theme/Icons.h"
#include "ui/theme/LookAndFeel.h"
#include "ui/theme/Materials.h"
#include "ui/theme/TrackHue.h"

#include <PhaziteText/ui-mixer.h>

#include <algorithm>
#include <functional>
#include <limits>
#include <utility>
#include <vector>

namespace phazite::ui
{
namespace words = ::phazite::text::ui::mixer;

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

    // Whether it has the controls the device has now, or is to be made again: a plug-in's come as it has loaded, and may be
    // others once it is reloaded, in another version of it.
    virtual bool hasControlsOf (const DeviceSlot&) const { return true; }

    virtual void refresh() {}                       // the song changed: its names and its chains, as they are now
    virtual void updateValues() {}                  // at the view's ticks: its knobs' values
    virtual void showSelection() {}                 // the selection changed: a container's chains show it
    virtual void showChain (DeviceID) {}            // a container's chain's card scrolled into view
    virtual bool isChains() const { return false; } // a container's chains, which take the top beside the container's name

    // What shows the device itself (getShownBody()): all of it, but the device in a container's frame.
    virtual juce::Component& getDeviceShown() { return getComponent(); }

    // One of Phazite's own devices' editor, where it shows one (alone, or in a container's frame), whose header its area's tab
    // row shows (getHeaderRow()).
    virtual DeviceEditorBase* getEditor() { return nullptr; }
};

namespace
{
    constexpr int columnWidth = 168;            // the channel's devices and its modulators, at least
    constexpr int slotHeight = 24, slotGap = 2; // a device's line in the column
    constexpr int extrasHeight = 26;            // under it while it shows: its Presets and its window's button
    constexpr int mixSize = 20;                 // an effect's mix, a small knob at its line's end
    constexpr int presetsWidth = 60, windowButtonWidth = 24;
    constexpr int keyKnobColumns = 4, maxKeyKnobs = 8;                        // a plug-in's key knobs
    constexpr int labelHeight = 18;                                           // a knob's name under it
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
            : IconButton (words::devicesView::texts::openItsWindow, Icon::detach),
              DisplayTicker::Display (static_cast<juce::Component&> (*this), openingChecksPerSecond),
              context (c),
              id (d)
        {
            setButtonIntent (*this, ButtonIntent::toggle); // lit while its window opens, as every option is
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
            setTooltip (! opening ? words::devicesView::tooltips::opensThePlugIns
                        : slow    ? words::devicesView::tooltips::stillOpeningClickTo
                                  : words::devicesView::tooltips::openingThePlugIns);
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
        KeyKnobs (ProjectContext& projectContext, const DeviceSlot& device)
            : context (projectContext),
              controls (describe (getKeyControls (projectContext, device.id, maxKeyKnobs)))
        {
            if (device.hasSidechain)
            {
                key = std::make_unique<SidechainButton> (context, device.id);
                key->show (device.sidechain);
                addAndMakeVisible (*key);

                keyLabel.setText (getSidechainLabel(), juce::dontSendNotification);
                keyLabel.setFont (juce::FontOptions (TextSize::small));
                keyLabel.setInterceptsMouseClicks (false, false);
                addAndMakeVisible (keyLabel);
            }

            // A switch (a parameter the plug-in says is on or off, or one of two values) as a switch that says the plug-in's
            // word for its value; any other as a knob. Each in a cell of its own, in the plug-in's order.
            for (auto& control : getKeyControls (context, device.id, maxKeyKnobs))
            {
                if (isSwitch (control))
                {
                    const auto title = control.getName();
                    auto* each = switches.add (new Switch (getParameter (context, control.getRef())));
                    setButtonIntent (each->button, ButtonIntent::toggle);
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

        bool hasControlsOf (const DeviceSlot& device) const override
        {
            return device.hasSidechain == (key != nullptr) && describe (getKeyControls (context, device.id, maxKeyKnobs)) == controls;
        }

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

        // What its knobs and switches were made of: each parameter, its name, and whether it is a switch.
        struct Control
        {
            ParameterRef parameter;
            juce::String name;
            bool isSwitch = false;

            bool operator== (const Control&) const = default;
        };

        static bool isSwitch (const ParameterHandle& control)
        {
            const auto info = control.getInfo();
            return info.has_value() && info->unit == devices::Unit::toggle;
        }

        static std::vector<Control> describe (const std::vector<ParameterHandle>& handles)
        {
            std::vector<Control> described;

            for (const auto& handle : handles)
                described.push_back ({ handle.getRef(), handle.getName(), isSwitch (handle) });

            return described;
        }

        ProjectContext& context;
        const std::vector<Control> controls;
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
              grip (info.id, info.name, words::devicesView::texts::dragOntoAKnob)
        {
            if (const auto parameters = getModulatorParameters (context, id); ! parameters.empty())
                attachment.setParameter (getModulatorParameter (context, id, parameters.front().id));

            knob.setTooltip (words::devicesView::tooltips::turnsWhatItModulates);
            label.setJustificationType (juce::Justification::centred);
            label.setFont (juce::FontOptions (TextSize::small));
            label.setEditable (false, true, false);
            label.setTooltip (words::devicesView::tooltips::doubleClickToRename);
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
    // where it narrows (FlexibleHeight), else as it made itself; its header in its area's tab row (moveHeaderToRow()), its
    // parts taking that height. A drum sampler's Swap tries the browser's sounds on a pad, through swap, where it is set. The
    // editor comes as a plain component: what it can do is found once, here.
    struct EditorBody : public DevicesView::Body
    {
        EditorBody (std::unique_ptr<juce::Component> made, std::function<void (int pad)> swap)
            : editor (std::move (made)),
              flexible (dynamic_cast<const FlexibleHeight*> (editor.get())),
              base (dynamic_cast<DeviceEditorBase*> (editor.get()))
        {
            if (auto* drums = dynamic_cast<DrumSamplerEditor*> (editor.get()); drums != nullptr && swap != nullptr)
                drums->onSwap = std::move (swap);

            if (base != nullptr)
                base->moveHeaderToRow();
        }

        juce::Component& getComponent() override { return *editor; }
        Fit getFit() const override { return flexible != nullptr ? Fit::toWidth : Fit::ownSize; }
        int getHeightAtWidth (int width) const override { return flexible != nullptr ? flexible->getMinimumHeightAtWidth (width) : 0; }
        DeviceEditorBase* getEditor() override { return base; }

        const std::unique_ptr<juce::Component> editor;
        const FlexibleHeight* const flexible;
        DeviceEditorBase* const base;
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
            setButtonIntent (*this, ButtonIntent::pick); // it shows its level of the container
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
    juce::TextButton addButton { words::devicesView::texts::effect };
    int dropIndex = -1;
};

//==============================================================================
// A device's line in the column: its name (click to show it beside the column and select it, right-click for its menu, drag
// to move an effect), its mix and, last, an effect's switch, at the line's right end as on every element; while it shows, lit
// (a container's while it or a device of it shows), with its Presets and its window's button under them. What its sidechain
// listens to is chosen inside it, in its editor or a plug-in's window (ui/devices/SidechainMenus.h; the owner, 2026-11-10: a
// button here "takes up space and looks cluttered"). An instrument's has no switch (its track's mutes it): the instrument's
// icon is where an effect's switch is, so that the mixes stand in one column, as the names do, and the first line reads as
// what plays the notes.
struct DevicesView::Slot : public juce::Component,
                           public juce::DragAndDropTarget,
                           public DropReadout
{
    Slot (DevicesView& v, const DeviceSlot& device, DevicePlace p, TrackID channelTrack)
        : view (v),
          place (p),
          track (channelTrack),
          shown (device)
    {
        setTitle (device.name);
        setRepaintsOnMouseActivity (true);
        power.setTooltip (words::shared::turnsTheDeviceOn);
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

        // The keyboard's focus and screen readers go through its line in the order it shows: the name, the mix, the switch.
        // (They go by the children's tops, then from the left, and the switch, as tall as the line to be as large to click, has
        // its top above the name's and the mix's, which stay inside the line's outline and keep their focus rings off it.)
        nameButton.setExplicitFocusOrder (1);

        for (auto* knob : mixKnob)
            knob->setExplicitFocusOrder (2);

        power.setExplicitFocusOrder (3);

        // Its presets, Phazite's and the user's, and Save Preset... (a container's load as new ones, from the browser).
        if (! device.isContainer)
        {
            presetsButton = std::make_unique<juce::TextButton> (words::devicesView::texts::presets);
            setButtonIntent (*presetsButton, ButtonIntent::open);
            presetsButton->setTitle (words::devicesView::titles::presets);
            presetsButton->setTooltip (words::devicesView::tooltips::phazitesPresetsForIt);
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
            windowButton = std::make_unique<IconButton> (words::devicesView::texts::openInAWindow, Icon::detach);
            setButtonIntent (*windowButton, ButtonIntent::toggle); // lit while its window is open, as every option is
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
        namespace tips = words::devicesView::nameTooltips;
        const auto instrument = place == DevicePlace::instrument;
        const juce::String tip (device.frozen        ? words::shared::frozen
                                : device.opensWindow ? (instrument ? words::shared::window : tips::windowMoves)
                                                     : (instrument ? words::shared::plain : tips::plainMoves));
        nameButton.setTooltip (device.sidechain.track.isValid() ? tip + "\n" + tips::listensTo (device.sidechain.name) : tip);
        power.setToggleState (device.isOn, juce::dontSendNotification);

        if (windowButton != nullptr && device.popsOut)
        {
            windowButton->setToggleState (device.windowOpen, juce::dontSendNotification);
            windowButton->setTooltip (device.windowOpen ? words::devicesView::tooltips::itIsInIts
                                                        : words::devicesView::tooltips::showsItInA);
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
    bool hasExtras() const { return isShownBeside() && ! shown.isContainer; } // a container has none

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

        // The colour of the track its sidechain listens to, along its left edge, as in a mixer strip's list (DeviceSlots).
        if (shown.sidechain.track.isValid())
        {
            g.setColour (getTrackHue (shown.sidechain.colour, *this));
            g.fillRect (line.withWidth ((float) sidechainStripeWidth));
        }

        // An SFZ instrument held over a Sampler's line: dropped, the Sampler plays it.
        if (instrumentOver)
        {
            g.setColour (p.accent);
            g.drawRoundedRectangle (line.reduced (1.0f), cornerRadius, 2.0f);
        }

        if (! kindIconArea.isEmpty())
            kindIcon.draw (g, kindIconArea.toFloat(), isShownBeside() ? p.textBright : p.textMuted);
    }

    void paintOverChildren (juce::Graphics& g) override
    {
        // A frozen device shows faint.
        if (shown.frozen)
            g.fillAll (getPalette (*this).surface.withAlpha (1.0f - FrozenTint::frozenDevice));
    }

    // An SFZ instrument from the browser, onto a line whose device takes it (the model's answer, takesInstrumentOn(): a
    // Sampler's, a frozen track's too, which then plays live again): that Sampler plays it, as one undo step
    // (DeviceHandle::setInstrument()). Held over a line, the hint bar says what a drop there does, or why it does nothing
    // (getDropReadout(), describeInstrumentDrop()). Every other drag goes on to the list, which this isn't interested in.
    bool takesInstrument() const { return takesInstrumentOn (view.context, shown.id); }

    bool isInterestedInDragSource (const SourceDetails& details) override { return getDraggedInstrument (details.description).has_value(); }

    void itemDragEnter (const SourceDetails&) override
    {
        const auto takes = takesInstrument();
        instrumentOver = takes;
        readout = describeInstrumentDrop ({ .kind = InstrumentDropPlace::Kind::deviceLine, .takes = takes, .frozen = shown.frozen });
        repaint();
    }

    void itemDragExit (const SourceDetails&) override
    {
        instrumentOver = false;
        readout.clear();
        repaint();
    }

    void itemDropped (const SourceDetails& details) override
    {
        const auto takes = takesInstrument();
        itemDragExit (details);

        if (const auto file = getDraggedInstrument (details.description);
            takes && file.has_value() && getDeviceHandle (view.context, shown.id).setInstrument (*file))
            markPlaced (details.description);
    }

    juce::String getDropReadout() const override { return readout; }

    void resized() override
    {
        auto area = getLocalBounds();
        auto line = area.removeFromTop (slotHeight).reduced (Space::xs, 2);
        nameButton.setToggleState (isShownBeside(), juce::dontSendNotification);

        // The switch last, as large to click as the slot is tall, its key in the middle (PowerSwitch.h: getSwitchKey()); an
        // instrument's icon in its place.
        const auto end = line.removeFromRight (slotHeight);

        if (power.isVisible())
            power.setBounds (end.withSizeKeepingCentre (slotHeight, slotHeight));
        else
            kindIconArea = end.withSizeKeepingCentre (line.getHeight(), line.getHeight()).reduced (Space::xs / 2);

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
    PowerSwitch power;                        // an effect's
    TintedIcon kindIcon { Icon::instrument }; // an instrument's, in the switch's place
    juce::Rectangle<int> kindIconArea;
    FlatName nameButton;
    std::unique_ptr<EffectNameDrag> nameDrag; // an effect's, moved by its name
    juce::OwnedArray<Knob> mixKnob;
    std::unique_ptr<MixAttachment> mixAttachment;
    std::unique_ptr<juce::TextButton> presetsButton; // a device's, not a container's
    std::unique_ptr<IconButton> windowButton;        // a plug-in's, or one of Phazite's own that pops out
    bool instrumentOver = false;                     // an SFZ instrument dragged over a Sampler's line
    juce::String readout;                            // what a drop of the instrument held over it does, or why it does nothing
};

//==============================================================================
DevicesView::DeviceList::DeviceList (DevicesView& v, TrackID channelTrack)
    : view (v),
      track (channelTrack)
{
    setTitle (words::devicesView::titles::effects);
    setButtonIntent (addButton, ButtonIntent::add);
    addButton.onClick = [this] { showEffectMenu (view.context, track, addButton); };
    addButton.setTitle (words::devicesView::titles::addEffect);
    addButton.setTooltip (words::shared::addEffectTip);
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
        view.rememberShown (*added);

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
// The column's devices and modulators, which scroll up and down together when they don't fit: the channel's chain from the
// top, a track's instrument (or a button that chooses one), then its effects with the button that adds one; then, under a
// line with their name, the modulators and macros (the owner, 2026-12-04: a line, not headings that fold; the column
// scrolls).
struct DevicesView::Column : public juce::Component
{
    explicit Column (DevicesView& v)
        : view (v),
          modulators (v.context)
    {
        setTitle (words::devicesView::titles::devicesAndModulators);

        setButtonIntent (instrumentButton, ButtonIntent::add);
        instrumentButton.onClick = [this]
        {
            if (view.channel.has_value())
                showInstrumentMenu (view.context, *view.channel, instrumentButton);
        };
        addChildComponent (instrumentButton);
        addAndMakeVisible (modulatorsHeading);
        addAndMakeVisible (modulators);
    }

    // For the channel, as it is now.
    void refresh()
    {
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
        resized();
    }

    TrackID getModulatorTrack() const
    {
        // The master's modulators are its track's.
        return ! view.channel.has_value() ? TrackID() : view.channel->isValid() ? *view.channel : getMasterTrack (view.context);
    }

    // The instrument's line, or the button that chooses one, with the gap under it; nothing on a channel that holds none.
    int getInstrumentHeight() const
    {
        return instrument != nullptr          ? instrument->getPreferredHeight() + slotGap
               : instrumentButton.isVisible() ? controlHeight + slotGap
                                              : 0;
    }

    int getPreferredHeight() const
    {
        return getInstrumentHeight() + (effects != nullptr ? effects->getPreferredHeight() : 0) + Space::s + headingHeight
               + modulators.getPreferredHeight();
    }

    void updateValues()
    {
        if (instrument != nullptr)
            instrument->updateValues();

        if (effects != nullptr)
            effects->updateValues();

        modulators.updateValues();
    }

    void paint (juce::Graphics& g) override
    {
        // The line that sets the modulators apart from the devices, over their name.
        g.setColour (getPalette (*this).border);
        g.fillRect (0, dividerY, getWidth(), 1);
    }

    void resized() override
    {
        auto area = getLocalBounds();

        if (instrument != nullptr)
        {
            instrument->setBounds (area.removeFromTop (instrument->getPreferredHeight()));
            instrument->resized(); // as tall as before, perhaps, but showing its extras or not now
            area.removeFromTop (slotGap);
        }
        else if (instrumentButton.isVisible())
        {
            instrumentButton.setBounds (area.removeFromTop (controlHeight).reduced (0, 2));
            area.removeFromTop (slotGap);
        }

        if (effects != nullptr)
        {
            effects->setBounds (area.removeFromTop (effects->getPreferredHeight()));
            effects->resized();
        }

        area.removeFromTop (Space::s / 2);

        if (const auto y = area.getY(); y != dividerY)
        {
            dividerY = y;
            repaint();
        }

        area.removeFromTop (Space::s / 2);
        modulatorsHeading.setBounds (area.removeFromTop (headingHeight).withTrimmedLeft (Space::xs));
        modulators.setBounds (area.removeFromTop (modulators.getPreferredHeight()));
    }

    DevicesView& view;
    std::unique_ptr<Slot> instrument;    // a track's
    std::unique_ptr<DeviceList> effects; // the channel's effects, under it
    juce::TextButton instrumentButton;   // in the instrument's place, on a track without one
    StripHeading modulatorsHeading { words::devicesView::texts::modulators };
    ModulatorSlots modulators;
    int dividerY = 0; // where the line over the modulators is, as laid out last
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
        setTitle (device.has_value() ? words::devicesView::titles::deviceInAContainer : words::devicesView::titles::container);
        name.setFont (juce::FontOptions (TextSize::body, juce::Font::bold));
        name.setMinimumHorizontalScale (1.0f);

        if (device.has_value())
            addPath();
        else
        {
            name.setEditable (false, true, false);
            name.setTooltip (words::devicesView::tooltips::theContainersNameDouble);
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
            separator->setText (words::devicesView::crumbs::separator, juce::dontSendNotification); // ›
            separator->setJustificationType (juce::Justification::centred);
            separator->setInterceptsMouseClicks (false, false);
            separator->setAccessible (false);
            setThemeColour (*separator, juce::Label::textColourId, &Palette::textMuted);
            addAndMakeVisible (separator);
        }

        // Its presets and its window, at the path's end.
        if (! device->isContainer)
        {
            presetsButton = std::make_unique<juce::TextButton> (words::devicesView::texts::presets);
            presetsButton->setTitle (words::devicesView::titles::presets);
            presetsButton->setTooltip (words::devicesView::tooltips::phazitesPresetsForIt);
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
            windowButton = std::make_unique<IconButton> (words::devicesView::texts::openInAWindow, Icon::detach);
            setButtonIntent (*windowButton, ButtonIntent::toggle); // lit while its window is open, as every option is
            windowButton->setClickingTogglesState (false);
            windowButton->setToggleState (device->windowOpen, juce::dontSendNotification);
            windowButton->setTooltip (device->windowOpen ? words::devicesView::tooltips::itIsInIts
                                                         : words::devicesView::tooltips::showsItInA);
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
            containerCrumb.setTitle (words::devicesView::crumbs::backTo (containerName));
            containerCrumb.setTooltip (words::devicesView::crumbs::containerTooltip);
            chainCrumb.setButtonText (chain.has_value() ? chain->name : juce::String());
            chainCrumb.setTitle (chain.has_value() ? juce::String (words::devicesView::crumbs::backTo (chain->name)) : juce::String());
            chainCrumb.setTooltip (chain.has_value() && chain->part.isNotEmpty()
                                       ? juce::String (words::devicesView::crumbs::chainOfPartTooltip (chain->part))
                                       : juce::String (words::devicesView::crumbs::chainTooltip));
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

    DeviceEditorBase* getEditor() override { return inner != nullptr ? inner->getEditor() : nullptr; }

    bool hasControlsOf (const DeviceSlot& shown) const override { return inner == nullptr || inner->hasControlsOf (shown); }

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

        view.tellIfHeaderMoved();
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
    setTitle (words::devicesView::titles::devices);
    setWantsKeyboardFocus (true); // F6 gives it the keys (and a screen reader its name), and Tab its controls

    column = std::make_unique<Column> (*this);
    columnView.onScrolled = [this] { placeMark(); };
    columnView.setTitle (
        words::devicesView::titles::devicesAndModulatorsInColumn); // what screen readers say as the keys go to them, to scroll them
    columnView.setViewedComponent (column.get(), false);
    columnView.setScrollBarsShown (true, false);
    bodyView.setTitle (words::devicesView::titles::controls);
    bodyView.setScrollBarsShown (true, false);

    for (auto* c : std::initializer_list<juce::Component*> { &columnView, &bodyView })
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
    columnView.onScrolled = nullptr;
    context.getSongSelection().removeChangeListener (this);
    context.removeListener (this);
    bodyView.setViewedComponent (nullptr, false);
    body = nullptr;
    columnView.setViewedComponent (nullptr, false);
    column = nullptr;
}

void DevicesView::lookAndFeelChanged()
{
    hint.setColour (juce::Label::textColourId, getPalette (*this).textMuted);

    if (column != nullptr)
        showInstrumentButton(); // its tint, while the track asks for an instrument
}

juce::Component* DevicesView::findPanel (DeviceID id) const
{
    // The instrument's line, or an effect's. A container's devices are in its chains, beside the column where it shows.
    if (column->instrument != nullptr && column->instrument->shown.id == id)
        return column->instrument.get();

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

ToolRow* DevicesView::getHeaderRow() const
{
    auto* editor = body != nullptr ? body->getEditor() : nullptr;
    return editor != nullptr ? editor->getHeaderRow() : nullptr;
}

std::optional<int> DevicesView::getHeaderLeft() const
{
    // The editor's content's left edge, inside its margin: in a container's frame, right of the macros.
    auto* editor = body != nullptr ? body->getEditor() : nullptr;

    if (editor == nullptr || editor->getHeaderRow() == nullptr)
        return {};

    return getLocalArea (editor, editor->getLocalBounds()).getX() + DeviceEditorBase::margin;
}

void DevicesView::setLeastColumnWidth (int width)
{
    if (std::exchange (leastColumnWidth, width) != width)
    {
        resized();
        repaint();
    }
}

int DevicesView::getColumnWidth() const noexcept
{
    return std::max (columnWidth, leastColumnWidth);
}

juce::Rectangle<int> DevicesView::getColumnLine() const
{
    return { getColumnWidth() - 1, 0, 1, getHeight() };
}

void DevicesView::ColumnView::visibleAreaChanged (const juce::Rectangle<int>&)
{
    if (onScrolled != nullptr)
        onScrolled();
}

void DevicesView::placeMark()
{
    // On the column's line, on its left, as long as the lit line's card (its Presets under it included) where the column's
    // scroll shows it.
    juce::Rectangle<int> placed;
    std::vector<Slot*> lines;

    if (column != nullptr && column->instrument != nullptr)
        lines.push_back (column->instrument.get());

    if (column != nullptr && column->effects != nullptr)
        for (auto* slot : column->effects->slots)
            lines.push_back (slot);

    for (auto* slot : lines)
    {
        if (! slot->isShownBeside())
            continue;

        const auto line = getLocalArea (slot, juce::Rectangle<int> (0, 0, slot->getWidth(), slot->getPreferredHeight()))
                              .getIntersection (columnView.getBounds());
        const auto thickness = juce::roundToInt (TabTint::line);

        if (! line.isEmpty())
            placed = { getColumnLine().getX() - thickness, line.getY(), thickness, line.getHeight() };

        break;
    }

    if (placed != mark)
    {
        repaint (mark);
        mark = placed;
        repaint (mark);
    }
}

DeviceID DevicesView::getShownDevice() const
{
    if (! channel.has_value())
        return {};

    // The device remembered for the channel (one in the column, or in a container there), while it is still there; none,
    // where the one that showed was closed.
    if (const auto found = shownDevices.find (*channel); found != shownDevices.end())
    {
        if (! found->second.isValid())
            return {};

        if (findDeviceSlot (found->second).has_value())
            return found->second;
    }

    // Until one was chosen, or once the one chosen is gone: a track's instrument, which its notes play; else the first
    // effect that isn't a plug-in (a plug-in shows when chosen, as that opens its window).
    if (column->instrument != nullptr)
        return column->instrument->shown.id;

    if (column->effects != nullptr)
        for (auto* slot : column->effects->slots)
            if (! slot->shown.opensWindow)
                return slot->shown.id;

    return {};
}

bool DevicesView::isOpen (DeviceID id) const
{
    if (! id.isValid())
        return false;

    // The container of the device that shows is open too, its macros beside it.
    const auto shown = getShownDevice();
    return shown == id || (shown.isValid() && getContainerOf (context, shown) == id);
}

void DevicesView::rememberShown (DeviceID id)
{
    if (channel.has_value())
        shownDevices[*channel] = id;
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
        rememberShown (id);
    else if (isOpen (id))
        rememberShown ({});

    refresh();
}

void DevicesView::showDevice (DeviceID id)
{
    if (const auto deviceChannel = getDeviceChannel (context, id))
        setChannel (deviceChannel);

    // Beside the column; and its slot in view in the column, or its container's (as it shows, while it can't be seen).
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

    // It shows beside the column; a plug-in's window, or one of Phazite's own devices' that shows it now, comes to the front.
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
    // A track without an instrument has a button that chooses one, where its line would be, which asks for one while its
    // notes make no sound.
    auto& button = column->instrumentButton;
    const auto trackChannel = channel.has_value() && channel->isValid() ? phazite::getChannel (context, *channel) : std::nullopt;
    const auto needsButton =
        trackChannel.has_value() && canHoldInstrument (context, *channel) && ! getInstrument (context, *channel).has_value();
    const auto needs = trackChannel.has_value() && trackChannel->needsInstrument;
    const auto& p = getPalette (*this);
    button.setVisible (needsButton);
    button.setButtonText (needs ? words::devicesView::buttons::chooseInstrument : words::devicesView::buttons::instrument);
    button.setTooltip (needs ? words::shared::needsInstrumentTip : words::shared::addInstrumentTip);
    button.setColour (juce::TextButton::buttonColourId, needs ? p.surfaceRaised.interpolatedWith (p.warning, attentionTint)
                                                              : juce::Colours::transparentBlack); // clear, as other buttons
}

void DevicesView::followSelection()
{
    // The lower panel's track, the clip editor's too: a selected device's channel, the track of the clip the clip editor edits,
    // a selected track, or the one the panel kept; none without a project.
    followed = getShownChannel (context);
    setChannel (followed);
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
    describeChannel();
    columnToTop = true;
    slotToReveal = {};
    refresh();

    if (onChannelChanged != nullptr)
        onChannelChanged();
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

            tellHeaderChanged();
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

    // The same device as it was, in the same container (ungrouped, it is in none), with the controls it had: only its
    // container's names and chains, which may have changed.
    if (body != nullptr && id == bodyDevice && container == bodyContainer && inWindow == bodyInWindow && frozen == bodyFrozen
        && (! device.has_value() || body->hasControlsOf (*device)))
    {
        body->refresh();
        layOutBody();
        return;
    }

    // A control of the device's header with the keys, in its area's tab row, goes with it: this view has them then, as it has
    // those of a control in the editor, which is inside it.
    if (auto* row = getHeaderRow(); row != nullptr && row->hasKeyboardFocus (true))
        grabKeyboardFocus();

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
            shown = std::make_unique<WordBody> (words::devicesView::texts::itShowsInA, getPalette (*this));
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

        // Its header, in its area's tab row, off and faint with it.
        if (auto* row = getHeaderRow())
        {
            row->setEnabled (! frozen);
            row->setAlpha (frozen ? FrozenTint::frozenDevice : 1.0f);
        }
    }

    bodyView.setViewedComponent (body != nullptr ? &body->getComponent() : nullptr, false);

    // Nothing to show: what to do. A track without an instrument is told of that first: nothing plays its notes.
    const auto lacksInstrument =
        channel.has_value() && channel->isValid() && column->instrument == nullptr && canHoldInstrument (context, *channel);
    const auto why = body != nullptr || ! channel.has_value() ? juce::String()
                     : lacksInstrument                        ? juce::String (words::devicesView::texts::anInstrumentPlaysThe)
                                                              : juce::String (words::devicesView::texts::effectsChangeTheSound);
    hint.setText (why, juce::dontSendNotification);
    hint.setVisible (why.isNotEmpty());
    layOutBody();

    tellHeaderChanged();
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

    tellIfHeaderMoved();
}

void DevicesView::tellHeaderChanged()
{
    toldHeaderLeft = getHeaderLeft();

    if (onHeaderChanged != nullptr)
        onHeaderChanged();
}

void DevicesView::tellIfHeaderMoved()
{
    // The editor moved across (a container's macros narrowed or widened beside it): its header in the tab row moves with it.
    if (getHeaderLeft() != toldHeaderLeft)
        tellHeaderChanged();
}

void DevicesView::describeChannel()
{
    // The view shows no name of the channel (the tracks light it): a screen reader hears whose devices these are here.
    const auto shown = channel.has_value() && channel->isValid() ? phazite::getChannel (context, *channel) : std::nullopt;
    setDescription (! channel.has_value()  ? juce::String()
                    : ! channel->isValid() ? juce::String (words::devicesView::mastersDevices)
                    : shown.has_value()    ? juce::String (words::devicesView::devicesOf (shown->name))
                                           : juce::String());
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
    // Its ground and its column, plates (ui/theme/Materials.h).
    const auto& p = getPalette (*this);
    const auto look = getLook (*this);
    drawPlate (g, look, p, { .kind = PlateKind::ground, .area = getLocalBounds().toFloat(), .fill = p.surface });

    // The column, with the line between it and the rest, which runs on up through its area's tab row (ui/shell/Panels.h);
    // whose devices these are, that row names. On the line, the mark beside the shown device's line, facing the editor, as a
    // list of tabs down a column marks the one in front.
    drawPlate (g, look, p,
               { .kind = PlateKind::column,
                 .area = juce::Rectangle<int> (0, 0, getColumnWidth(), getHeight()).toFloat(),
                 .divider = getColumnLine() });

    if (! mark.isEmpty())
    {
        g.setColour (p.text);
        g.fillRoundedRectangle (mark.toFloat(), TabTint::line / 2.0f);
    }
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
    // The column: the channel's devices and modulators, scrolled only when they are more than it holds.
    auto area = getLocalBounds();
    auto side = area.removeFromLeft (getColumnWidth()).reduced (Space::s);
    columnView.setBounds (side);
    const auto scrolls = column->getPreferredHeight() > side.getHeight();
    column->setSize (side.getWidth() - (scrolls ? columnView.getScrollBarThickness() : 0), column->getPreferredHeight());
    column->resized();

    // Beside it, the device that shows, or a word in its place: its editor has its own edge at its sides.
    area.reduce (0, areaMargin);
    bodyView.setBounds (area);
    hint.setBounds (area.reduced (Space::s));
    layOutBody();
    placeMark();
}

void DevicesView::projectChanged()
{
    shownDevices.clear(); // another project's devices can have the same IDs
    channel.reset();
    followed.reset();
    bodyView.setViewedComponent (nullptr, false);
    body = nullptr;
    bodyDevice = {};
    bodyContainer = {};
    column->instrument = nullptr;
    column->effects = nullptr;
    followSelection();

    tellHeaderChanged();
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

        describeChannel();
    }

    // The lower panel's track may be another now with the selection as it was: a selected clip or device moved to another
    // track, the clip editor's clip moved, the track chosen gone. (A device shown by showDevice() stays until it is.)
    if (changes.tracks || changes.clips || changes.devices)
        if (getShownChannel (context) != followed)
            followSelection();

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
