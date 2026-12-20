// SPDX-License-Identifier: AGPL-3.0-or-later
#include "StandIns.h"

#include "model/arrangement/TrackColours.h"
#include "model/transport/TempoValues.h"
#include "ui/components/ArmButton.h"
#include "ui/components/TrackSwitch.h"
#include "ui/components/ValueText.h"
#include "ui/mixer/StripParts.h"
#include "ui/playlist/Playlist.h"
#include "ui/theme/ButtonRole.h"
#include "ui/theme/DesignTokens.h"
#include "ui/theme/Materials.h"
#include "ui/theme/TrackHue.h"
#include "ui/timeline/SongPlaceText.h"

#include <cmath>
#include <span>

#include <PhaziteText/ui-components.h>
#include <PhaziteText/ui-playlist.h>
#include <PhaziteText/ui-shell.h>

namespace phazite::gallery
{
namespace
{
    namespace components = ::phazite::text::ui::components;
    namespace playlistWords = ::phazite::text::ui::playlist::playlist;
    namespace shell = ::phazite::text::ui::shell;

    // The plates' cards: as tall as a list of a few rows.
    constexpr int cardHeight = ui::Space::xl * 4;

    // The top bar's latest place for the playhead, in beats and in seconds (TopBar.cpp).
    constexpr double latestPlace = 1.0e6;

    // Where the playhead is, in bars, beats and sixteenths from 1, in 4/4: "17.3.2", as ui::formatBarPosition()
    // (ui/timeline/SongPlaceText.h) writes it for the top bar's readout by the open project's time signatures, which
    // the gallery has none of.
    juce::String formatBars (double beats)
    {
        constexpr auto perBeat = (int) (1.0 / ui::sixteenthBeats), perBar = 4 * perBeat;
        const auto sixteenths = (int) std::floor (beats / ui::sixteenthBeats + 1.0e-9);
        return juce::String (sixteenths / perBar + 1) + "." + juce::String (sixteenths / perBeat % 4 + 1) + "."
               + juce::String (sixteenths % perBeat + 1);
    }

    // A track header's ink on its ground, which its lamps' marks take (TrackHeader::updateColours()); none elsewhere.
    std::optional<juce::Colour> getMarkInk (Ground ground, const juce::Component& component)
    {
        if (ground == Ground::trackHeader)
            return ui::getInkFor (getGroundColour (ground, component), ui::getPalette (component).text);

        return std::nullopt;
    }
} // namespace

juce::Colour getGroundColour (Ground ground, const juce::Component& component)
{
    const auto& p = ui::getPalette (component);

    switch (ground)
    {
        case Ground::trackHeader:
            return ui::getTrackWash (TrackColourKey::bluishGreen, component); // a selected header's, the most a header is tinted
        case Ground::mixerStrip:
            return p.surfaceRaised;
        case Ground::editorSurface:
            break;
    }

    return p.surface;
}

//==============================================================================
OnGround::OnGround (Ground groundToUse, std::unique_ptr<juce::Component> controlToHold, int sizeToUse)
    : ground (groundToUse),
      control (std::move (controlToHold)),
      size (sizeToUse)
{
    addAndMakeVisible (*control);
}

void OnGround::paint (juce::Graphics& g)
{
    g.setColour (getGroundColour (ground, *this));

    // A header's tint and the editor's surface fill their rows; a strip is rounded, its corners nested in the mixer's card's, as
    // ChannelStrip::paint() fills it.
    if (ground == Ground::mixerStrip)
        g.fillRoundedRectangle (getLocalBounds().toFloat(), ui::getNestedCorner (ui::getLook (*this), (float) ui::strip::plateInset));
    else
        g.fillAll();
}

void OnGround::resized()
{
    if (size > 0)
        control->setBounds (getLocalBounds().withTrimmedLeft (ui::Space::s).removeFromLeft (size).withSizeKeepingCentre (size, size));
    else if (ground == Ground::mixerStrip)
        control->setBounds (getLocalBounds().reduced (ui::Space::xs));
    else
        control->setBounds (getLocalBounds());
}

//==============================================================================
MuteSoloLight::MuteSoloLight (MuteSolo shownState, Ground groundToUse)
    : juce::Button (components::trackSwitch::muteAndSolo),
      shown (shownState),
      ground (groundToUse)
{
    // As TrackSwitch's constructor makes it: a toggle, which a click doesn't give the keys to.
    setTitle (components::trackSwitch::muteAndSolo);
    ui::setButtonIntent (*this, ui::ButtonIntent::toggle);
    setMouseClickGrabsKeyboardFocus (false);
    setClickingTogglesState (true);
}

void MuteSoloLight::paintButton (juce::Graphics& g, bool isHighlighted, bool isDown)
{
    auto state = shown;
    state.muted = getToggleState();
    ui::paintMuteSoloLight (g, *this, symbol, state, isHighlighted, isDown,
                            ground == Ground::trackHeader ? std::optional (getGroundColour (ground, *this)) : std::nullopt);
}

//==============================================================================
ArmLamp::ArmLamp (Ground groundToUse)
    : juce::Button (components::armButton::arm),
      ground (groundToUse)
{
    // As ArmButton's constructor makes it: a toggle, which a click doesn't give the keys to.
    setTitle (components::armButton::arm);
    ui::setButtonIntent (*this, ui::ButtonIntent::toggle);
    setMouseClickGrabsKeyboardFocus (false);
    setClickingTogglesState (true);
}

void ArmLamp::paintButton (juce::Graphics& g, bool isHighlighted, bool isDown)
{
    ui::paintArmLamp (g, *this, getToggleState(), isHighlighted, isDown, getMarkInk (ground, *this));
}

//==============================================================================
AddTrackSlot::AddTrackSlot()
    : juce::Button (playlistWords::addTrackRow::title)
{
    // As AddTrackRow's constructor makes it, but for what a click does.
    ui::setButtonIntent (*this, ui::ButtonIntent::add);
    setTitle (playlistWords::addTrackRow::title);
    setDescription (playlistWords::addTrackRow::description);
    setMouseCursor (juce::MouseCursor::PointingHandCursor);
    setMouseClickGrabsKeyboardFocus (false);
}

void AddTrackSlot::paintButton (juce::Graphics& g, bool isHighlighted, bool isDown)
{
    ui::paintAddTrackRow (g, *this, isHighlighted, isDown);
}

//==============================================================================
StatusStrip::StatusStrip()
{
    // The items in turn: off (the first), under the pointer, focused, on, and on under the pointer.
    constexpr size_t pointedAt = 1, focused = 2, on = 3, onPointedAt = 4;

    for (size_t i = 0; i < items.size(); ++i)
    {
        // As StatusBar's constructor makes its Low latency, and StatusBar::update() shows it on or off; a click here
        // switches it, as the command a click runs there does.
        auto& item = items[i];
        item = std::make_unique<ui::StatusItem> (shell::statusBar::texts::lowLatency);
        item->setIcon (ui::Icon::lowLatency);
        ui::setButtonIntent (*item, ui::ButtonIntent::toggle);
        item->show (shell::statusBar::texts::lowLatency, ui::StatusItem::Emphasis::quiet);
        item->setClickingTogglesState (true);

        const auto showTitle = [&shown = *item]
        { shown.setTitle (shown.getToggleState() ? shell::statusBar::lowLatency::titleOn : shell::statusBar::lowLatency::titleOff); };
        item->setAction (showTitle);
        item->setToggleState (i >= on, juce::dontSendNotification);
        showTitle();
        addAndMakeVisible (*item);

        if (i == pointedAt || i == onPointedAt) // once it shows: a button made visible takes its state from the pointer
            item->setState (juce::Button::buttonOver);

        if (i == focused)
            ui::setShownFocused (*item);
    }
}

void StatusStrip::paint (juce::Graphics& g)
{
    const auto& p = ui::getPalette (*this);
    ui::drawPlate (g, ui::getLook (*this), p, { .kind = ui::PlateKind::frame, .area = getLocalBounds().toFloat(), .fill = p.surface });
}

void StatusStrip::resized()
{
    auto area = getLocalBounds().reduced (ui::Shell::cardGap, 0);

    for (auto& item : items)
        item->setBounds (area.removeFromLeft (item->getPreferredWidth()));
}

//==============================================================================
DisplayStrip::DisplayStrip (bool pointedAndFocused)
    // As TopBar's constructor makes the display's readouts, showing a tempo and a place.
    : tempo (shell::topBar::texts::tempo, minTempo, maxTempo, 1.0, 124.0),
      position (shell::topBar::texts::playheadPosition, 0.0, latestPlace, 1.0, 66.25),
      time (shell::topBar::texts::playheadTime, 0.0, latestPlace, 1.0, 83.4),
      timeSignature (ui::formatTimeSignature (4, 4))
{
    tempo.textFromValueFunction = [] (double bpm) { return ui::formatTempo (bpm); };
    tempo.valueFromTextFunction = [this] (const juce::String& text) { return ui::parseTempo (text).value_or (tempo.getValue()); };
    position.textFromValueFunction = [] (double beats) { return formatBars (beats); };
    time.textFromValueFunction = [] (double seconds) { return ui::formatSongTime (seconds); };
    time.valueFromTextFunction = [this] (const juce::String& text) { return ui::parseSongTime (text).value_or (time.getValue()); };

    for (auto* readout : { &tempo, &position, &time })
    {
        readout->updateText();
        addAndMakeVisible (*readout);
    }

    ui::setButtonIntent (timeSignature, ui::ButtonIntent::open); // it opens a menu of time signatures
    timeSignature.setTitle (shell::topBar::titles::timeSignature);
    addAndMakeVisible (timeSignature);

    if (pointedAndFocused)
    {
        timeSignature.setState (juce::Button::buttonOver);
        ui::setShownFocused (position);
    }
}

int DisplayStrip::getPreferredWidth()
{
    using namespace ui::Shell;
    return 2 * ui::Space::s + transportTempoWidth + transportGap + transportTimeSignatureWidth + transportGroupGap + transportPositionWidth
           + transportGap + transportTimeWidth;
}

int DisplayStrip::getPreferredHeight()
{
    return ui::controlHeight + 2 * ui::Space::s;
}

void DisplayStrip::resized()
{
    // TopBar::resized()'s places for the display's readouts.
    using namespace ui::Shell;
    auto area = getLocalBounds().reduced (ui::Space::s);
    const auto place = [&area] (juce::Component& control, int gapBefore, int width)
    {
        area.removeFromLeft (gapBefore);
        control.setBounds (area.removeFromLeft (width));
    };

    place (tempo, 0, transportTempoWidth);
    place (timeSignature, transportGap, transportTimeSignatureWidth);
    place (position, transportGroupGap, transportPositionWidth);
    place (time, transportGap, transportTimeWidth);
}

void DisplayStrip::paint (juce::Graphics& g)
{
    // TopBar::paint()'s: the frame under it, and the display's box with the lines between its readouts.
    const auto& p = ui::getPalette (*this);
    ui::drawPlate (g, ui::getLook (*this), p, { .kind = ui::PlateKind::frame, .area = getLocalBounds().toFloat(), .fill = p.surface });

    const juce::Component* const readouts[] { &tempo, &timeSignature, &position, &time };
    ui::paintDisplay (g, *this, tempo.getBounds().getUnion (time.getBounds()), readouts);
}

//==============================================================================
Plates::Plates()
{
    addAndMakeVisible (rims);
}

int Plates::getPreferredHeight()
{
    return ui::ListRow::height + cardHeight + 2 * ui::Shell::cardGap;
}

juce::Rectangle<int> Plates::getCard (int index) const
{
    // Three across, under a row that names the frame, Shell::cardGap apart and from the frame's sides, as the window's
    // panels.
    const auto gap = ui::Shell::cardGap;
    const auto width = (getWidth() - 4 * gap) / 3;
    return { gap + index * (width + gap), ui::ListRow::height + gap, width, cardHeight };
}

void Plates::resized()
{
    rims.setBounds (getLocalBounds());
    rims.setCards ({ getCard (0), getCard (1) });
}

void Plates::paint (juce::Graphics& g)
{
    const auto& p = ui::getPalette (*this);
    const auto look = ui::getLook (*this);
    const auto name = [&g, &p] (const juce::String& text, juce::Rectangle<int> area)
    {
        g.setColour (p.textMuted);
        g.setFont (juce::FontOptions (ui::TextSize::small));
        g.drawText (text, area.reduced (ui::Space::s, 0).removeFromTop (ui::ListRow::height), juce::Justification::centredLeft, true);
    };

    // What a component in a card draws over its own bounds alone, as the window's components there paint theirs: a
    // ground fills all it is given.
    const auto inCard = [&g] (juce::Rectangle<int> card, auto draw)
    {
        const juce::Graphics::ScopedSaveState saved (g);
        g.reduceClipRegion (card);
        draw();
    };

    // The frame, and what lies under each panel's card (AppShell::paint()).
    ui::drawPlate (g, look, p, { .kind = ui::PlateKind::frame, .area = getLocalBounds().toFloat(), .fill = p.surface });
    name ("frame", getLocalBounds());

    for (const auto index : { 0, 1 })
        ui::drawPlate (
            g, look, p,
            { .kind = ui::PlateKind::panel, .area = getCard (index).toFloat(), .fill = p.surface, .radius = ui::getPanelCorner (look) });

    // In the first card, a component's ground (ActivityBar::paint()).
    const auto first = getCard (0);
    inCard (first, [&] { ui::drawPlate (g, look, p, { .kind = ui::PlateKind::ground, .area = first.toFloat(), .fill = p.surface }); });
    name ("panel: a ground", first.withTrimmedTop (ui::Space::xs));

    // In the second, the devices view's ground and its column, parted from the rest by its line (DevicesView::paint()).
    const auto second = getCard (1);
    const auto column = second.withWidth (second.getWidth() / 2);
    inCard (second,
            [&]
            {
                ui::drawPlate (g, look, p, { .kind = ui::PlateKind::ground, .area = second.toFloat(), .fill = p.surface });
                ui::drawPlate (g, look, p,
                               { .kind = ui::PlateKind::column,
                                 .area = column.toFloat(),
                                 .divider = { column.getRight() - 1, column.getY(), 1, column.getHeight() } });
            });
    name ("a column", column.withTrimmedTop (ui::Space::xs));
    name ("a ground", second.withTrimmedLeft (column.getWidth()).withTrimmedTop (ui::Space::xs));

    // Beside them, a modal card, its body, its header and its edge (ModalCard::paintCard()), with the shadow its look draws
    // with its body (Porcelain's, in the light mode), without the one Classic's and Slate's place draws on the window.
    const auto third = getCard (2);
    const auto header = third.reduced (1, 0).withTrimmedTop (1).withHeight (ui::ModalTint::headerHeight);
    ui::drawPlate (g, look, p,
                   { .kind = ui::PlateKind::card, .area = third.toFloat(), .fill = p.background, .radius = ui::cardCornerRadius });
    ui::drawPlate (g, look, p,
                   { .kind = ui::PlateKind::cardHeader,
                     .area = header.toFloat(),
                     .fill = p.surface,
                     .divider = header.withY (header.getBottom()).withHeight (1),
                     .radius = ui::cardCornerRadius - 1.0f });
    name ("card", header.withTrimmedLeft (ui::Space::xs));
    ui::drawPlate (g, look, p, { .kind = ui::PlateKind::cardEdge, .area = third.toFloat(), .radius = ui::cardCornerRadius });
}
} // namespace phazite::gallery
