// SPDX-License-Identifier: AGPL-3.0-or-later
// What the mixer's strips share (ChannelStrip.h, MasterStrip.h, DeviceSlots.h), and with the inspector and the Devices view:
// the sizes of their parts, a heading over a group of controls, a button that tells a right-click from a click, a channel's
// kind in words, its sends' controls, kept by their returns, and the menu that adds one, knobs for a device's parameters, and
// a grip to drag a modulator by.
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
    inline constexpr int slotNameHeight = 22, sendHeight = 26, buttonHeight = 24, headingHeight = 16;
    inline constexpr int slotPowerWidth = 32;           // a slot's On switch
    inline constexpr int sidechainStripeWidth = 3;      // a slot whose sidechain listens to a track: that track's colour
    inline constexpr int reductionMeterWidth = 4;       // a slot whose device turns the sound down: how far, before its switch
    inline constexpr float reductionMeterRange = 24.0f; // in decibels, as the compressor's editor shows it
    inline constexpr int panKnobSize = 44, meterWidth = 10, headerHeight = 46, outputHeight = 18;
    inline constexpr int markRoom = 4; // over a strip's name, below its margin: what its track's mark takes besides the margin

    // A strip's plate inside its bounds, at either side: half the gap between two strips, which the mixer lays side by side,
    // and so the gap between the mixer's card's edge and the first strip's plate, or the master's. Its corners nest in the
    // card's by it (ui/theme/Materials.h: getNestedCorner()).
    inline constexpr int plateInset = 2;
    inline constexpr int minSlotsHeight = headingHeight + buttonHeight;

    // A strip's fader and meter: as tall in every strip, however many devices and sends it shows above them, which scroll
    // in what is left (the owner, 2026-10-30); the fader and the meter so wide together, with the fader's scale left of them.
    inline constexpr int faderHeight = 160, faderWidth = 56;
    inline constexpr int loudnessHeight = 4 * 16 + buttonHeight + Space::xs; // the master's readout: four lines and Reset
    inline constexpr float relatedOutlineAlpha = 0.5f;                       // a channel the selected one feeds, or is fed by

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

    // "Out: Master", or the name of the bus or the track it plays into; a plain folder has no sound of its own.
    juce::String describeOutput (const std::optional<Channel>&);

    // What a track others play into says under its name: "Track, from Lead, Pad"; empty for any other channel.
    juce::String describeComingIn (const std::optional<Channel>&);

    // Whether a channel sends to returns: a track, a bus or a return; not a plain folder, with no sound of its own.
    bool sendsFrom (const std::optional<Channel>&);

    // What kind of channel it is, in the words the inspector and the Devices view show it in: "Track", "Bus: mixes its tracks",
    // "Folder: scales its tracks" or "Return: shares its effects", each whole in the Devices view's column. (A strip says
    // nothing of it: what feeds a return or a track, and a folder's Bus switch, say it there.)
    juce::String describeKind (ChannelKind);

    // A channel's send to a return (MixerModel.h: SendTarget): its level, off until first turned, which makes the send
    // (question 13), and whether it takes the sound before or after the fader. In a strip, a slot: the return's name (a
    // right-click on it removes the send), a knob, and Pre or Post. In the inspector, a row whose name is the return's: a
    // fader, Pre or Post, and a button that removes the send.
    class SendControl : public juce::Component
    {
    public:
        enum class Style
        {
            slot, // a strip's
            row   // the inspector's
        };

        SendControl (ProjectContext&, TrackID from, const SendTarget&, Style);

        void show (const SendTarget&); // the send as it is now
        void update();                 // its level as it is now, unless it is being dragged: at its owner's ticks
        void resized() override;

    private:
        ProjectContext& context;
        SendTarget shown;
        std::unique_ptr<MenuButton> nameButton; // a slot's
        std::unique_ptr<ValueSlider> level;     // a slot's knob, a row's fader
        ParameterAttachment attachment;
        juce::TextButton prePost;
        std::unique_ptr<juce::TextButton> remove; // a row's

        void showMenu(); // a slot's name right-clicked
    };

    // A channel's send controls, one for each return it can send to, in the returns' order, kept by the return
    // (KeptComponents.h), as a strip and the inspector show them: the control of a return that stays is the same one, whatever
    // returns come or go; another channel's are all made anew.
    class SendControls
    {
    public:
        explicit SendControls (SendControl::Style);

        // Shows a channel's sends (getSendTargets()): each kept control as its send is now, one made and added to the parent for
        // each new return, and those of returns gone gone. True where the controls or their order changed, or another
        // channel's took the place of some, which their owner then lays out again: no control gone is left in its rows.
        bool show (ProjectContext&, TrackID from, const std::vector<SendTarget>&, juce::Component& parent);

        const std::vector<SendControl*>& getControls() const noexcept { return controls; }
        SendControl* find (TrackID returnTrack) const noexcept; // the one to a return, or nullptr
        void update();                                          // each one's level, at its owner's ticks
        void clear(); // takes them all away: for another channel, or another project's, whose returns may have the same IDs

    private:
        const SendControl::Style style;
        TrackID channel;
        KeptComponents<TrackID, SendControl> kept;
        std::vector<SendControl*> controls; // in the returns' order
        std::vector<TrackID> returns;       // theirs
    };

    // What the button that adds a send from a channel says it does (showNewSendMenu()), in a strip and the inspector alike.
    juce::String describeNewSend();

    // The menu of the button that adds a send from a channel (a track or a return), under the controls of the returns there are:
    // a new return, with an effect (as Studio One makes one in one step) or empty, which the channel sends to.
    void showNewSendMenu (ProjectContext&, TrackID from, juce::Component& button);

    // A slim bar along a strip's bottom: how much of each block's time its devices take (MixerModel.h: getCpuLoad()), in
    // the warning color above half, with the share in its tooltip.
    class CpuBar : public juce::Component,
                   public juce::SettableTooltipClient
    {
    public:
        static constexpr int height = 4;
        CpuBar();
        void setLoad (float); // 0 to 1
        float getLoad() const noexcept { return load; }
        void paint (juce::Graphics&) override;

    private:
        float load = 0.0f;
    };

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
