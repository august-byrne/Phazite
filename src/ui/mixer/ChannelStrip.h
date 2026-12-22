// SPDX-License-Identifier: AGPL-3.0-or-later
// A channel in the mixer (docs/design/mixer.md, "A strip, top to bottom"), read from what comes in to where it goes: its name
// across it with its switches; under it what comes in; its effects; and at its foot one list of where its sound goes, a row for
// each send and the output's. Down its right side its fader over its meter, and under them its pan and its volume.
//
// The mixer is where every channel stands beside the others, so a strip shows what is worth seeing on all of them at once, and
// the Devices view controls the devices of one. What can be added (an effect, a send) and the record switch, unless it is on,
// show on the strip in use alone: the selected one, the one under the pointer, or the one with the keyboard's focus.
#pragma once

#include "DeviceSlots.h"
#include "StripParts.h"
#include "StripRows.h"
#include "model/devices/ParameterRef.h"
#include "model/mixer/MixerModel.h"
#include "model/project/ProjectContext.h"
#include "ui/components/ArmButton.h"
#include "ui/components/Controls.h"
#include "ui/components/DisplayTicker.h"
#include "ui/components/FrozenButton.h"
#include "ui/components/TrackSwitch.h"
#include "ui/input/CommandBridge.h"

#include <functional>
#include <optional>
#include <vector>

namespace phazite::ui
{
class ChannelStrip : public juce::Component,
                     public juce::DragAndDropTarget,
                     private ProjectContext::Listener,
                     private DisplayTicker::Display
{
public:
    static constexpr int width = strip::stripWidth;

    // How tall the strip must be for its parts not to overlap; the mixer scrolls when it is shorter.
    static int getMinimumHeight() { return strip::getMinimumStripHeight(); }

    // Showing a channel from the start, or none (setTrack()).
    ChannelStrip (CommandBridge&, ProjectContext&, TrackID = {});
    ~ChannelStrip() override;

    // The channel to show (model/mixer/MixerModel.h): a track or a folder (a bus or a plain one); an empty ID
    // for none. The strip then shows what changes in it, and nothing once it is deleted. Set it again for a channel of
    // another project, even one with the same ID.
    void setTrack (TrackID);
    TrackID getTrack() const noexcept { return track; }

    // Selected, the whole strip stands lighter, with all that is on it (LookAndFeel::getLifted()), under a taller mark of its
    // colour; and less so while the lower panel shows its devices without its being selected (MixerModel.h: getShownChannel()).
    void setSelected (bool);
    void setShownBelow (bool);
    bool isLitAsShown() const noexcept { return shownBelow && ! selected; }
    void setRelated (bool); // its sound reaches the selected channel, or the selected channel's reaches it
    bool isRelated() const noexcept { return related; }

    // Whether it shows what can be added to it: selected, under the pointer, or reached by the Tab key (not where a click left
    // the keyboard's focus on one of its controls, which stays there long after the pointer has gone).
    bool isInUse() const noexcept { return inUse; }

    // Called when the Tab key gives one of its controls the keyboard focus: the mixer scrolls it into view.
    std::function<void()> onFocusedByKeys;

    // Called as a press on it selects its channel: the mixer scrolls nothing for that.
    std::function<void()> onPressed;

    // Called as its fader is taken hold of, as it moves and, with nothing, as it is let go of: where the middle of the thumb is,
    // down the strip (the mixer draws a line from there to the numbers on the master's).
    std::function<void (std::optional<float> thumbY)> onFaderHeld;

    // How many times it has brought itself up to date with a change of the song, and whether it has one due at its next tick
    // (for tests: only the channel a change was in brings itself up to date, and only where what it shows differs).
    int getRefreshCount() const noexcept { return refreshes; }
    bool isRefreshDue() const noexcept { return refreshDue; }

    // What it shows of the channel itself, all of it read from the model as the song last changed: a change that leaves it
    // equal shows nothing of it again. The parameters its fader and pan work (a folder made a bus or plain has another
    // fader); their values, its meter and its peak are read at its ticks, and its arm switch at the displays' (ArmButton.h).
    // Its mute and solo switch and its device slots also change by themselves as they are clicked, and bring themselves up to
    // date at each change of the song, equal or not.
    struct Shown
    {
        std::optional<Channel> channel; // nothing once it is gone
        ParameterRef volume, pan;       // what its fader and its pan work (none: a plain folder's pan)
        bool choosesOutput = false;     // a track or a bus, which chooses where its sound goes
        bool frozen = false;            // it plays a file of its sound (FreezeModel.h)
        std::optional<MuteSolo> muteSolo;
        strip::ChannelInput input;
        std::vector<DeviceSlot> effects;
        std::vector<Send> sends;

        bool operator== (const Shown&) const = default;
    };

    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseDown (const juce::MouseEvent&) override; // selects the track
    void parentHierarchyChanged() override { updateLift(); }
    void lookAndFeelChanged() override;
    void focusOfChildComponentChanged (FocusChangeType) override;

    // A device or a preset dragged from the browser goes onto this channel (phazite::addDeviceTo(), loadPreset()).
    bool isInterestedInDragSource (const SourceDetails&) override;
    void itemDragEnter (const SourceDetails&) override;
    void itemDragExit (const SourceDetails&) override;
    void itemDropped (const SourceDetails&) override;

private:
    ProjectContext& context;
    TrackID track;
    Shown shown;
    bool selected = false, shownBelow = false, related = false, dropping = false, inUse = false, reachedByKeys = false;
    bool refreshDue = false; // the song changed: shown at the next tick (refresh())
    int refreshes = 0;

    // Tells the strip when the pointer comes into it or leaves it, over its controls as over itself.
    struct Pointer : public juce::MouseListener
    {
        explicit Pointer (ChannelStrip& s)
            : strip (s)
        {
        }

        void mouseEnter (const juce::MouseEvent&) override { strip.updateInUse(); }
        void mouseExit (const juce::MouseEvent&) override { strip.updateInUse(); }

        ChannelStrip& strip;
    };

    Pointer pointer { *this };
    juce::Label nameLabel;
    strip::InputButton inputButton; // what comes in: its instrument, what feeds it, or a button that adds an instrument
    DeviceSlots effects;
    strip::SendRows sends;
    strip::OutputRow outputRow; // where its sound goes: a menu of the master, the buses and the tracks
    IconButton addSendButton;   // on the output's row, while the strip is in use
    juce::Component rowHolder;  // the effects and the sends, scrolling when they don't fit
    juce::Viewport rowView;

    MeterFader volume;
    strip::PeakNumber peakNumber { volume.meter };
    strip::ValueReadout volumeNumber { volume.fader, strip::describeLevel };
    strip::PanControl pan;
    TrackSwitch muteSolo; // mute (a click) and solo (a right-click)
    ArmButton arm;        // a track's that records audio
    FrozenButton frozen;  // while the track is
    ParameterAttachment volumeAttachment { volume.fader }, panAttachment { pan.slider };

    bool isFolder() const;
    void updateInUse();
    std::optional<Lift> getLift() const; // how far it stands from the others
    void updateLift();
    void updateColours();
    bool showsArm() const;   // while the track is armed, or the strip in use
    void refresh();          // shows the channel as it is now: its name, kind, devices and sends
    void refreshIfChanged(); // the same, where what it would show differs from what it shows
    Shown readShown() const;
    void show (Shown);
    void layOutRows();

    void projectChanged() override {} // the mixer gives it a channel of the new project
    void songChanged (const SongChanges&) override;
    // About eight times a second (every fourth tick of the displays' ticker) while it shows: the song's changes, and the
    // controls' values (undo, automation, devices' windows).
    void tick() override;
};

} // namespace phazite::ui
