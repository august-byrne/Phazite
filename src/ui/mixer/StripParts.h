// SPDX-License-Identifier: AGPL-3.0-or-later
// What the mixer's strips share (ChannelStrip.h, MasterStrip.h, DeviceSlots.h), and with the inspector and the Devices view:
// where a strip's parts go and their sizes, its plate, its mark and its outline, a heading over a group of controls, a button
// that tells a right-click from a click, the menus of where a channel's sound goes and of a new send, knobs for a device's
// parameters, and a grip to drag a modulator by.
#pragma once

#include "model/base/IDs.h"
#include "model/mixer/MixerModel.h"
#include "ui/components/Controls.h"
#include "ui/components/KeptComponents.h"
#include "ui/theme/ButtonRole.h"
#include "ui/theme/DesignTokens.h"

#include <functional>
#include <memory>
#include <optional>
#include <vector>

namespace phazite::ui
{
class CommandBridge;

namespace strip
{
    inline constexpr int buttonHeight = 24, headingHeight = 16; // the Devices view's column's
    inline constexpr int slotPowerWidth = 21;                   // a slot's On switch, at its right end: its key Space::xs in
    inline constexpr int sidechainStripeWidth = 3;              // a slot whose sidechain listens to a track: that track's colour
    inline constexpr int reductionLineHeight = 2;               // a slot whose device turns the sound down: how far, along its foot
    inline constexpr float reductionMeterRange = 24.0f;         // in decibels, as the compressor's editor shows it

    // A strip's plate inside its bounds, at either side: half the gap between two strips, which the mixer lays side by side,
    // and so the gap between the mixer's card's edge and the first strip's plate, or the master's. Its corners nest in the
    // card's by it (ui/theme/Materials.h: getNestedCorner()).
    inline constexpr int plateInset = 2;

    // How wide a strip is, the master's as a track's, and its rows (a device, a send, the output): as tall as each other, the
    // same room apart, one column of them (docs/design/mixer.md, "A strip, top to bottom"; the owner, 2026-12-22).
    inline constexpr int stripWidth = 142, rowHeight = 22, rowPitch = 24;
    inline constexpr int addGap = 2;              // what a button that adds a row stands off the last one by, over the rows' own gap
    inline constexpr int selectedMarkHeight = 10; // a selected strip's mark, down from the plate's top edge

    // Where a strip's parts go in its bounds: the same in every strip, so that the faders of all of them, the master's too,
    // stand level, and one scale, on the master's, serves them all. The name across the whole strip; under it what comes in,
    // with the highest peak at its right, over the fader; the fader and its meter down the right side; along the foot the pan
    // and the volume's number, under the fader; and between them, at the left, the rows.
    struct StripLayout
    {
        StripLayout (juce::Rectangle<int> bounds, int faderWidth);

        juce::Rectangle<int> mark; // the track's colour, over the name
        juce::Rectangle<int> title, input, peak, fader, pan, volume, rows;
    };

    // A strip's plate within the mixer's card, in its look's raised surface, with the edge a lifted one has (getLiftEdge()). Its
    // mark across its top: taller while selected, from the plate's edge, so that what is under it stays where it is. And the
    // outline of one the selected channel's sound reaches, or whose sound reaches it, or, thicker, of one a device is dragged
    // over.
    void drawStripPlate (juce::Graphics&, const juce::Component& strip, std::optional<Lift>);
    void drawStripMark (juce::Graphics&, const juce::Component& strip, juce::Colour, bool selected);
    void drawStripOutline (juce::Graphics&, const juce::Component& strip, bool dropping);

    // The look a component stands in, lifted so far (LookAndFeel::getLifted()), to give it, or none for the look as it is: asked
    // of its parent, as its own may be a lifted one already.
    juce::LookAndFeel* findLiftedLook (const juce::Component&, std::optional<Lift>);

    // Whether a strip is where the Tab key brought the keyboard's focus, as the focus in it changes (focusOfChildComponentChanged()):
    // not where a click put it, and as it was where it came back by itself (from a menu, from a field that closed).
    bool isReachedByKeys (const juce::Component& strip, juce::Component::FocusChangeType, bool wasReached);

    // How tall a strip must be for its parts not to overlap: three rows, and what is over and under them.
    int getMinimumStripHeight();
    inline constexpr float relatedOutlineAlpha = 0.5f; // a channel the selected one feeds, or is fed by

    // The devices or sends a channel's slots show (model/mixer/MixerModel.h), to tell when they change.
    template <typename Item>
    std::vector<DeviceID> getIDs (const std::vector<Item>& items)
    {
        std::vector<DeviceID> ids;

        for (const auto& item : items)
            ids.push_back (item.id);

        return ids;
    }

    // A button that tells a right-click (which opens a menu) from a click.
    struct MenuButton : public juce::TextButton
    {
        MenuButton() { setButtonIntent (*this, ButtonIntent::open); } // what it names: its editor, or its menu

        using juce::TextButton::clicked;
        std::function<void (bool isMenuClick)> onClicked;
        std::function<void (const juce::ModifierKeys&)> onClickedWith; // in place of onClicked, for clicks with Ctrl or Shift

        void clicked (const juce::ModifierKeys& mods) override
        {
            if (onClickedWith != nullptr)
                onClickedWith (mods);
            else if (onClicked != nullptr)
                onClicked (mods.isPopupMenu());
        }
    };

    // A device's name in its line, flat, as a list's row is (the Devices view's column, a container's chains): its line
    // shows it under the pointer and while it shows; bright while ticked.
    struct FlatName : public MenuButton
    {
        void paintButton (juce::Graphics&, bool, bool) override;
    };

    // The menu of where a channel's sound goes (MixerModel.h: getOutputChoices()): the master, or a bus, which a track or a
    // bus then goes into, or under a line, "Tracks", a track it plays into (its saved output); each whose sound would come back
    // to it greyed, with why; and, but for a return, a new bus from the selected tracks, this one among them. Made, and shown
    // under its button.
    juce::PopupMenu makeOutputMenu (ProjectContext&, CommandBridge&, TrackID);
    void showOutputMenu (ProjectContext&, CommandBridge&, TrackID, juce::Component& target);

    // Whether a channel sends to returns: a track, a bus or a return; not a plain folder, with no sound of its own.
    bool sendsFrom (const std::optional<Channel>&);

    // What the button that adds a send from a channel says it does (showNewSendMenu()), in a strip and the inspector alike.
    juce::String describeNewSend();

    // The menu of the button that adds a send from a channel: the returns it doesn't send to yet, then a new return, with an
    // effect (as Studio One makes one in one step) or empty, which the channel sends to. Made, and shown under its button.
    juce::PopupMenu makeNewSendMenu (ProjectContext&, TrackID from, juce::Component& button);
    void showNewSendMenu (ProjectContext&, TrackID from, juce::Component& button);

    // A knob for a parameter of a device, attached to it; nullptr for a handle of nothing.
    Knob* addParameterKnob (juce::Component& parent, juce::OwnedArray<Knob>& knobs, juce::OwnedArray<ParameterAttachment>& attachments,
                            ParameterHandle);

    // Links a knob to an effect's mix through the model's MixHandle, as ParameterAttachment links one to a parameter: one
    // named undo step per drag or key press.
    class MixAttachment
    {
    public:
        MixAttachment (juce::Slider&, MixHandle);
        void update(); // shows the mix as it is now, unless the knob is being dragged

    private:
        juce::Slider& slider;
        MixHandle handle;
        bool dragging = false;
    };

    // A knob for an effect's mix, 100% at a double-click, attached to it; its tooltip warns when the effect delays its sound.
    Knob* addMixKnob (juce::Component& parent, juce::OwnedArray<Knob>& knobs, std::unique_ptr<MixAttachment>&, ProjectContext&,
                      const DeviceSlot&);

    // Dots to drag a modulator or a macro by, onto a knob it can modulate (ui/components/ModulatorDrag.h), in devices'
    // windows too, in the modulation colour, lit under the pointer and while dragged (the owner, 2026-11-01: nothing showed
    // that the right part was being dragged until a knob was reached). Dragged, a chip with the modulator's name follows the
    // pointer, and the knobs it could modulate light up (its container calls Knob::showModulatorTargets()). Its drag-and-drop
    // container is the nearest around it.
    struct ModulatorGrip : public juce::Component,
                           public juce::SettableTooltipClient
    {
        ModulatorGrip (ModulatorID, const juce::String& name, const juce::String& tooltip);
        void paint (juce::Graphics&) override;
        void mouseEnter (const juce::MouseEvent&) override { repaint(); }
        void mouseExit (const juce::MouseEvent&) override { repaint(); }
        void mouseDrag (const juce::MouseEvent&) override;
        void mouseUp (const juce::MouseEvent&) override;

        bool isDragging() const noexcept { return dragging; }
        juce::ScaledImage makeDragImage() const; // the chip

        const ModulatorID modulator;
        juce::String chipText; // the modulator's name, on the chip that follows the pointer
        static constexpr int width = 12;

    private:
        bool dragging = false;
        void setDragging (bool); // and the slot it is in shows it: outlineDragSource()
    };

    // The outline of a modulator's slot while its grip is dragged, painted over the slot's children.
    void outlineDragSource (juce::Graphics&, const juce::Component& slot);
} // namespace strip

//==============================================================================
// A small heading over a group of a strip's controls, such as "Effects", in the theme's muted text color. Screen
// readers skip it: the group it heads has the same name.
class StripHeading : public juce::Component
{
public:
    explicit StripHeading (const juce::String& text);
    void paint (juce::Graphics&) override;

private:
    juce::String text;
};
} // namespace phazite::ui
