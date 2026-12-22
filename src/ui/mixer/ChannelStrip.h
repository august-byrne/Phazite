// SPDX-License-Identifier: AGPL-3.0-or-later
// A channel's controls, as the mixer and the inspector show them (docs/design.md, section 8), top to bottom in the
// order the sound goes through them, as in Logic Pro and Studio One: the track's name and what feeds it, its
// instrument, its effects (each with a few key controls), a send knob for each return (off until first turned), where its
// sound goes (a menu of the master and the buses), pan, fader and meter, and how much CPU its devices take; and by its name,
// its switch for mute and solo (and its arm switch, while it records audio).
#pragma once

#include "DeviceSlots.h"
#include "StripParts.h"
#include "model/devices/ParameterRef.h"
#include "model/mixer/MixerModel.h"
#include "model/project/ProjectContext.h"
#include "ui/components/ArmButton.h"
#include "ui/components/Controls.h"
#include "ui/components/DisplayTicker.h"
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
    static constexpr int width = 128;

    // How tall the strip must be for its parts not to overlap; the mixer scrolls when it is shorter.
    static int getMinimumHeight();

    // Showing a channel from the start, or none (setTrack()).
    ChannelStrip (CommandBridge&, ProjectContext&, TrackID = {});
    ~ChannelStrip() override;

    // The channel to show (model/mixer/MixerModel.h): a track, a folder (a bus or a plain one) or a return; an empty ID
    // for none. The strip then shows what changes in it, and nothing once it is deleted. Set it again for a channel of
    // another project, even one with the same ID.
    void setTrack (TrackID);
    TrackID getTrack() const noexcept { return track; }

    void setSelected (bool);
    void setShownBelow (bool); // the lower panel shows its devices (MixerModel.h: getShownChannel()): washed, less than a selected one
    bool isLitAsShown() const noexcept { return shownBelow && ! selected; }
    void setRelated (bool); // its sound reaches the selected channel, or the selected channel's reaches it
    bool isRelated() const noexcept { return related; }

    // Called when the Tab key gives one of its controls the keyboard focus: the mixer scrolls it into view.
    std::function<void()> onFocusedByKeys;

    // How many times it has brought itself up to date with a change of the song, and whether it has one due at its next tick
    // (for tests: only the channel a change was in brings itself up to date, and only where what it shows differs).
    int getRefreshCount() const noexcept { return refreshes; }
    bool isRefreshDue() const noexcept { return refreshDue; }

    // What it shows of the channel itself, all of it read from the model as the song last changed: a change that leaves it
    // equal shows nothing of it again. The parameters its fader and pan knob work (a folder made a bus or plain has another
    // fader); their values, its meter and its CPU bar are read at its ticks, and its arm switch at the displays' (ArmButton.h).
    // Its mute and solo switch and its device slots also change by themselves as they are clicked, and bring themselves up to
    // date at each change of the song, equal or not.
    struct Shown
    {
        std::optional<Channel> channel; // nothing once it is gone
        ParameterRef volume, pan;       // what its fader and its pan knob work (none: a plain folder's pan)
        bool choosesOutput = false;     // a track, a bus or a return that chooses where its sound goes
        juce::String input;             // what feeds the channel (describeInput()); nothing for a folder, whose Bus switch says it
        std::optional<MuteSolo> muteSolo;
        std::vector<DeviceSlot> instrument, effects;
        std::vector<SendTarget> sends; // a slot for each return it can send to
        std::vector<TrackID> returns;  // and every return of the song, in order: its slots' rows

        bool operator== (const Shown&) const = default;
    };

    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseDown (const juce::MouseEvent&) override; // selects the track
    void lookAndFeelChanged() override;
    void focusOfChildComponentChanged (FocusChangeType) override;

    // A device or a preset dragged from the browser goes onto this channel (phazite::addDeviceTo(), loadPreset()).
    bool isInterestedInDragSource (const SourceDetails&) override;
    void itemDragEnter (const SourceDetails&) override;
    void itemDragExit (const SourceDetails&) override;
    void itemDropped (const SourceDetails&) override;

private:
    CommandBridge& commands;
    ProjectContext& context;
    TrackID track;
    Shown shown;
    bool selected = false, shownBelow = false, related = false, dropping = false;
    bool refreshDue = false, needDue = false; // the song changed: shown at the next tick (refresh(), refreshNeed())
    int refreshes = 0;

    juce::Label nameLabel, inputLabel; // the name, and what the channel is and what feeds it
    juce::TextButton outputButton;     // where its sound goes: a menu of the master, the buses and the tracks
    juce::TextButton busButton;        // a folder's: whether it mixes its tracks, or only scales them
    StripHeading instrumentHeading, effectsHeading, sendsHeading;
    DeviceSlots instrument, effects;
    strip::SendControls sendSlots { strip::SendControl::Style::slot }; // one for each return the channel can send to
    juce::TextButton addSendButton;
    juce::Component slotHolder; // the instrument, effects and sends, scrolling when they don't fit
    juce::Viewport slotView;

    Fader volume;
    FaderScale volumeScale { volume }; // the decibels along the fader, left of it
    LevelMeter meter;                  // right of the fader, on its scale
    Knob pan;
    TrackSwitch muteSolo; // mute (a click) and solo (a right-click)
    ArmButton arm;        // a track's that records audio
    strip::CpuBar cpuBar;
    ParameterAttachment volumeAttachment { volume }, panAttachment { pan };

    juce::Rectangle<float> getColourMarkArea() const; // its track's mark, across its top, over its name
    juce::Rectangle<int> getHeaderArea() const;       // under it, its name's rows: its name with its switches, and what feeds it
    juce::Colour getHeaderGround() const;             // what they stand on: the plate, or washed in the track's colour
    void updateColours();                             // their inks, as they read on it
    void refresh();                                   // shows the channel as it is now: its name, kind, devices and sends
    void refreshIfChanged();                          // the same, where what it would show differs from what it shows
    Shown readShown() const;
    void show (Shown);
    void showChannel();
    void attachControls();
    void layOutSlots();
    void showSendMenu();
    juce::String describeInput (const std::optional<Channel>&) const;

    void projectChanged() override {} // the mixer or the inspector gives it a channel of the new project
    void songChanged (const SongChanges&) override;
    // About eight times a second (every fourth tick of the displays' ticker) while it shows: the song's changes, and the
    // controls' values (undo, automation, devices' windows).
    void tick() override;
};

} // namespace phazite::ui
