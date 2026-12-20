// SPDX-License-Identifier: AGPL-3.0-or-later
// Stand-ins for the pieces of the window the gallery can't make without a project, the app's engine or its commands.
// Each is the window's own drawing on a component of the gallery's: it calls the painter the window's piece calls (a
// lamp's, the Add track row's), makes the window's own parts (a status bar item, the transport display's readouts) or
// draws through the material function the window calls, with the window's texts from the strings table. So a look's
// change, or a change to the window's drawing, shows here as it shows there. Only what needs a project stays the
// gallery's: the places the parts are laid in (as the window's code lays them, named at each) and the values they show.
#pragma once

#include "model/mixer/MixerModel.h"
#include "ui/shell/PanelLayout.h"
#include "ui/shell/StatusItem.h"
#include "ui/shell/TransportDisplay.h"
#include "ui/theme/Icons.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <array>
#include <memory>
#include <optional>

namespace phazite::gallery
{
// What a control sits on in the window, where its look draws it by that: a track's header, washed in its track's colour
// (TrackHeader::getBackground(): a selected track's, the most a header is washed, in the bluish green, the track hue nearest
// the playing light's, where a lit light has the most to do); a mixer strip, in the raised surface
// (ChannelStrip::paint(): a strip not selected); or the time line's editor, in the surface, which the playlist's header
// column shows (TimelineEditor::paintEditorBackground(): the column paints nothing of its own).
enum class Ground
{
    trackHeader,
    mixerStrip,
    editorSurface
};

juce::Colour getGroundColour (Ground, const juce::Component&);

// A control on its ground: the ground across its bounds, the control on it at a size (square, Space::s from its left),
// or, where no size is given, across it: on a mixer strip but the inset the strip keeps round its buttons, on the
// editor's surface all of it, as the Add track row fills the header column.
class OnGround final : public juce::Component
{
public:
    OnGround (Ground, std::unique_ptr<juce::Component> control, int size);

    juce::Component& getControl() noexcept { return *control; }

    void paint (juce::Graphics&) override;
    void resized() override;

private:
    const Ground ground;
    const std::unique_ptr<juce::Component> control;
    const int size;
};

// A track's switch for mute and solo (ui/components/TrackSwitch.h) as it shows a state, drawn by the window's painter,
// ui::paintMuteSoloLight(): muted while its toggle state is on (a click mutes it, as the window's does). On a track's
// header, on the header's tint, as TrackHeader::updateColours() gives it.
class MuteSoloLight final : public juce::Button
{
public:
    MuteSoloLight (MuteSolo shown, Ground);

    void paintButton (juce::Graphics&, bool isHighlighted, bool isDown) override;

private:
    const MuteSolo shown;
    const Ground ground;
    ui::TintedIcon symbol { ui::Icon::power };
};

// A track's arm switch (ui/components/ArmButton.h), drawn by the window's painter, ui::paintArmLamp(): armed while its
// toggle state is on; on a track's header, its mark in the header's ink.
class ArmLamp final : public juce::Button
{
public:
    explicit ArmLamp (Ground);

    void paintButton (juce::Graphics&, bool isHighlighted, bool isDown) override;

private:
    const Ground ground;
};

// The row under the playlist's last track that adds one (ui/playlist/Playlist.h), drawn by the window's painter,
// ui::paintAddTrackRow().
class AddTrackSlot final : public juce::Button
{
public:
    AddTrackSlot();

    void paintButton (juce::Graphics&, bool isHighlighted, bool isDown) override;
};

// A status bar on the window's frame (StatusBar::paint()) with its switch, Low latency, the window's own item
// (ui::StatusItem) made as StatusBar makes it, five times, in from the bar's side as StatusBar::resized() lays its
// items: off, under the pointer, focused by the keyboard, on, and on under the pointer.
class StatusStrip final : public juce::Component
{
public:
    StatusStrip();

    void paint (juce::Graphics&) override;
    void resized() override;

private:
    std::array<std::unique_ptr<ui::StatusItem>, 5> items;
};

// The transport's display (ui/shell/TransportDisplay.h) on the window's frame, as the top bar has it: the window's own
// readouts (ui::DisplayField, ui::DisplayButton), with the top bar's titles, ranges and formats, on the box the bar
// paints (ui::paintDisplay()), laid out as TopBar::resized() lays them. Its readouts are live: drag, scroll or type
// in them. pointedAndFocused shows the time signature under the pointer and the position focused by the keyboard.
class DisplayStrip final : public juce::Component
{
public:
    explicit DisplayStrip (bool pointedAndFocused);

    static int getPreferredWidth();
    static int getPreferredHeight();

    void paint (juce::Graphics&) override;
    void resized() override;

private:
    ui::DisplayField tempo, position, time;
    ui::DisplayButton timeSignature;
};

// The plates (ui/theme/Materials.h: drawPlate()) as the window lays them: its frame, two panels' cards on it
// Shell::cardGap apart (AppShell::paint() draws what lies under them, PanelCards their rims over them), one holding a
// component's ground (ActivityBar::paint()) and the other the devices view's ground with its column, parted from the
// rest by a line (DevicesView::paint()), and a modal card (ModalCard::paintCard()) beside them. Each named, in its
// corner, by the kinds of plate it is.
class Plates final : public juce::Component
{
public:
    Plates();

    static int getPreferredHeight();

    void paint (juce::Graphics&) override;
    void resized() override;

private:
    ui::PanelCards rims;

    juce::Rectangle<int> getCard (int index) const;
};
} // namespace phazite::gallery
