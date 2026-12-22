// SPDX-License-Identifier: AGPL-3.0-or-later
// The rows of a mixer strip that say what comes into its channel and where its sound goes (docs/design/mixer.md, "A strip,
// top to bottom"), and the inspector's of a track, which are the same ones: the line under its name, a button that opens the
// menu of what comes in; and at its foot one list of where it goes, a row for each send, with how much of a copy goes there,
// over the output's, where the channel itself goes. Each row of the list begins with an arrow in the colour of the channel it
// names.
#pragma once

#include "StripParts.h"
#include "model/arrangement/TrackColours.h"
#include "model/base/IDs.h"
#include "ui/components/Controls.h"
#include "ui/components/KeptComponents.h"
#include "ui/theme/Icons.h"

#include <functional>
#include <optional>
#include <vector>

namespace phazite::ui
{
class CommandBridge;
}

namespace phazite::ui::strip
{
// A button on a row of a strip, drawn as buttons are, its words at its left, after an icon or none, and room kept free at its
// right for what stands there: a device's switch, the chevron of a menu.
struct RowButton : public MenuButton
{
    void setRowIcon (std::optional<Icon>, juce::Colour);
    void setRightRoom (int);
    // A chevron at its right end, so far in from its edge: as far as a list's, or nearer where its name needs the room (a
    // strip's).
    void setOpensMenu (bool, int arrowInset = Space::m);

    void paintButton (juce::Graphics&, bool isHighlighted, bool isDown) override;

private:
    std::optional<TintedIcon> icon;
    juce::Colour iconColour;
    int rightRoom = 0, arrowInset = Space::m;
    bool opensMenu = false;
};

// What comes into a channel, read from the model as it is now (readChannelInput()): two reads of a channel whose input didn't
// change are equal.
struct ChannelInput
{
    TrackID track {};
    std::optional<Channel> channel {}; // nothing once it is gone
    bool folded = false;               // a folder whose tracks are folded away, here and in the playlist
    bool takesInstrument = false;      // a track that an instrument can go on: not one with audio clips
    juce::String audioInput {};        // the audio input it records from, by its name, or none
    juce::String padOf {};             // for a drum pad's own track, the track whose drum sampler plays it, by its name
    juce::StringArray comingIn {};     // the other channels that play into it or send to it, each once, in the song's order
    std::optional<DeviceSlot> instrument {};

    bool operator== (const ChannelInput&) const = default;
};

ChannelInput readChannelInput (const ProjectContext&, TrackID, const std::optional<Channel>&);

// What comes into a channel: under a strip's name, flat, as a second line of it, with a chevron while a click opens a menu there
// or folds a folder's tracks away; and in a row of the inspector's, as the buttons and lists over and under it are drawn
// (setFramed()), where a bus's says only what else comes in, the page's top saying how many tracks it holds. A click opens the
// menu of what comes in (RoutingMenus.h: makeInputMenu()), offers an instrument where a track has notes and none to play them,
// loads a plug-in again that went, or folds a folder; a right-click opens the instrument's own menu, as one on an effect's name
// opens the effect's (DeviceSlots.h: showDeviceMenu()), or without an instrument that of what comes in, a bus's too.
class InputButton : public MenuButton
{
public:
    InputButton (ProjectContext&, CommandBridge&);

    // What a click does, which its mark says: nothing, a menu, a folder's tracks folded away (unfolded) or shown again (folded),
    // something to come in offered (its words begin with a plus sign), or a plug-in loaded again.
    enum class Mark
    {
        none,
        menu,
        unfolded,
        folded,
        add,
        reload
    };

    // How it reads: what comes in, in the text colour; words about it, muted; something that needs doing (an instrument for
    // notes that make no sound) or that went wrong (a plug-in that crashed).
    enum class Tone
    {
        plain,
        muted,
        warning,
        danger
    };

    void show (const ChannelInput&);
    Mark getMark() const noexcept { return mark; }
    void setFramed (bool);

    // Called after the instrument's menu changed it, so that what shows the channel shows it at once.
    std::function<void()> onChanged;

    void paintButton (juce::Graphics&, bool isHighlighted, bool isDown) override;

private:
    ProjectContext& context;
    CommandBridge& commands;
    ChannelInput shown;
    TintedIcon down { Icon::expanded }, right { Icon::folded };
    Mark mark = Mark::none;
    Tone tone = Tone::plain;
    bool framed = false;

    void say (const juce::String& words, Mark, Tone, const juce::String& tooltip);
    juce::Colour getWordsColour (bool isHighlighted) const;
    void open();
    void openMenu(); // a right-click's
};

// Where a channel itself goes, under its sends: an arrow in the colour of the channel it names, muted for the master, or no
// arrow and "No Output"; a click opens the menu of where it can go (RoutingMenus.h: showOutputMenu()). Hidden for a plain
// folder, with no sound of its own.
class OutputRow : public RowButton
{
public:
    OutputRow (ProjectContext&, CommandBridge&);

    void show (TrackID, const std::optional<Channel>&, bool choosesOutput); // whether it chooses (canChooseOutput())
    void lookAndFeelChanged() override;                                     // the named channel's hue in the look

private:
    TrackID track;
    std::optional<Channel> shown;

    bool goesNowhere() const;
    void updateArrow();
};

// A channel's pan as a slider, L and R at its ends, filled from its middle (LookAndFeel.h: setFilledFromMiddle()).
class PanControl : public juce::Component
{
public:
    explicit PanControl (const juce::String& title);

    void paint (juce::Graphics&) override;
    void resized() override;

    Fader slider;
};

// A volume's or a send's level at a fader's position, in decibels without the unit, as every number of a strip is.
juce::String describeLevel (double position);

// A slider's value under it or beside it, as given: a click on it types over it (ValueSlider::setValueReadout()).
class ValueReadout : public juce::Label
{
public:
    ValueReadout (ValueSlider&, std::function<juce::String (double)>); // which outlives it

    void update(); // the value as it is now

private:
    const ValueSlider& slider;
    const std::function<juce::String (double)> describe;
};

// The highest peak since the song started playing, over the fader: whole from -10 dB down, where a tenth says nothing at a
// glance, and in the danger colour over 0 dB. A click starts it again.
class PeakNumber : public juce::Button
{
public:
    explicit PeakNumber (LevelMeter&); // which outlives it

    void update(); // at its owner's ticks
    void restart();
    void paintButton (juce::Graphics&, bool isHighlighted, bool isDown) override;
    using juce::Button::clicked; // the overload with the keys held, which this leaves as it is
    void clicked() override { restart(); }

private:
    LevelMeter& meter;
    std::optional<float> shown;
};

// A send's row: an arrow in its target's colour, the target's name and how much of a copy goes there, filled as far as its
// level is up its travel, in that colour. Worked as a value strip is (Controls.h: ValueStrip): dragged sideways or up and down,
// a value typed over it, a double-click for 0 dB. A right-click shows the level's menu and, under it, whether the copy is
// taken before the fader, and Remove Send. A send taken before the fader says so after the name.
class SendRow : public ValueStrip
{
public:
    SendRow (ProjectContext&, const Send&);

    void show (const Send&);
    void update() { attachment.update(); } // its level as it is now, unless it is being dragged: at its owner's ticks
    void lookAndFeelChanged() override;    // the target's hue in the look

    juce::PopupMenu makeMenu(); // what a right-click shows

private:
    ProjectContext& context;
    Send shown;
    ParameterAttachment attachment { *this };

    void updateColours();
};

// A channel's sends as rows, kept by their sends (KeptComponents.h): the row of a send that stays is the same one, whatever
// others come or go. Another channel's, or another project's, are made anew (clear()).
class SendRows
{
public:
    // Shows these, each kept row as its send is now, new ones made and added to the parent, those of sends gone gone. True
    // where the rows or their order changed, which their owner then lays out again.
    bool show (ProjectContext&, const std::vector<Send>&, juce::Component& parent);

    const std::vector<SendRow*>& getRows() const noexcept { return rows; }
    void update();
    void clear();

private:
    KeptComponents<DeviceID, SendRow> kept;
    std::vector<SendRow*> rows; // in the sends' order
    std::vector<DeviceID> order;
};
} // namespace phazite::ui::strip
