// SPDX-License-Identifier: AGPL-3.0-or-later
#include "StripRows.h"
#include "DeviceSlots.h"
#include "RoutingMenus.h"
#include "model/arrangement/PlaylistModel.h"
#include "model/mixer/MixerModel.h"
#include "model/project/ProjectContext.h"
#include "model/transport/TransportModel.h"
#include "player/plugins/ReloadedPlugins.h"
#include "player/transport/RecordingModel.h"
#include "ui/devices/DeviceMenus.h"
#include "ui/theme/LookAndFeel.h"
#include "ui/theme/Popups.h"
#include "ui/theme/TrackHue.h"

#include <PhaziteText/ui-mixer.h>
#include <PhaziteText/units.h>

#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <memory>
#include <set>
#include <utility>

namespace phazite::ui::strip
{
namespace words = ::phazite::text::ui::mixer;
namespace units = ::phazite::text::units;

namespace
{
    constexpr float rowIconSize = 12.0f, chevronSize = 11.0f;

    // A mark in the middle of an area's height, at its left.
    juce::Rectangle<float> getMarkArea (juce::Rectangle<int> area, float size)
    {
        return juce::Rectangle<float> (size, size).withCentre ({ (float) area.getX() + size / 2.0f, (float) area.getCentreY() });
    }
} // namespace

juce::String describeLevel (double position)
{
    return position <= 0.0 ? juce::String (words::stripRows::silence) : juce::String (faderPositionToDecibels ((float) position), 1);
}

//==============================================================================
void RowButton::setRowIcon (std::optional<Icon> newIcon, juce::Colour colour)
{
    if (newIcon.has_value())
        icon.emplace (*newIcon);
    else
        icon.reset();

    iconColour = colour;
    repaint();
}

void RowButton::setRightRoom (int room)
{
    rightRoom = room;
    repaint();
}

void RowButton::setOpensMenu (bool opens, int insetOfArrow)
{
    opensMenu = opens;
    arrowInset = insetOfArrow;
    repaint();
}

void RowButton::paintButton (juce::Graphics& g, bool isHighlighted, bool isDown)
{
    getLookAndFeel().drawButtonBackground (g, *this, findColour (buttonColourId), isHighlighted, isDown);

    const auto strength = isEnabled() ? 1.0f : 0.5f;
    auto area = getLocalBounds().withTrimmedLeft (getFieldTextInset()).withTrimmedRight (std::max (rightRoom, Space::xs));

    if (icon.has_value())
    {
        icon->draw (g, getMarkArea (area, rowIconSize), iconColour.withMultipliedAlpha (strength));
        area.removeFromLeft ((int) rowIconSize + Space::xs);
    }

    if (opensMenu)
    {
        drawListArrow (g, *this, getLocalBounds().toFloat(), arrowInset);
        area.setRight (juce::roundToInt (getListFieldNameArea (getLocalBounds().toFloat(), arrowInset).getRight()));
    }

    g.setColour (findColour (textColourOffId).withMultipliedAlpha (strength));
    g.setFont (juce::FontOptions (TextSize::body));
    g.drawFittedText (getButtonText(), area, juce::Justification::centredLeft, 1, ValueStrip::leastTextScale); // as a send's name is
}

//==============================================================================
ChannelInput readChannelInput (const ProjectContext& context, TrackID track, const std::optional<Channel>& channel)
{
    ChannelInput input { .track = track, .channel = channel };

    if (! channel.has_value())
        return input;

    // Each channel once, by its output or a send.
    std::set<TrackID> counted;

    for (const auto& feeder : getFeeders (context, track))
        if (counted.insert (feeder.from).second)
            input.comingIn.add (feeder.name);

    if (channel->kind == ChannelKind::track)
    {
        input.instrument = getInstrument (context, track);
        input.takesInstrument = takesInstrumentDropped (context, track);
        input.padOf = getPadSourceName (context, track);

        if (const auto name = getTrackInput (context, track); name.isNotEmpty() && hasAudioArm (context, track))
            input.audioInput = describeInput (name);
    }
    else
    {
        const auto row = getTrackRow (context, track);
        input.folded = row.has_value() && row->collapsed;
    }

    return input;
}

InputButton::InputButton (ProjectContext& projectContext, CommandBridge& bridge)
    : context (projectContext),
      commands (bridge)
{
    onClicked = [this] (bool isMenuClick)
    {
        if (isMenuClick)
            openMenu();
        else
            open();
    };
}

void InputButton::setFramed (bool isFramed)
{
    framed = isFramed;
    repaint();
}

void InputButton::say (const juce::String& words, Mark newMark, Tone newTone, const juce::String& tooltip)
{
    setButtonText (words);
    setTitle (words);
    setTooltip (tooltip);

    if (mark != newMark || tone != newTone)
    {
        mark = newMark;
        tone = newTone;
        setButtonIntent (*this, mark == Mark::add ? ButtonIntent::add : ButtonIntent::open);
        setWantsKeyboardFocus (mark != Mark::none); // no stop for the Tab key where there is nothing to open
        repaint();
    }
}

void InputButton::show (const ChannelInput& now)
{
    namespace input = words::channelStrip::input;
    shown = now;
    const auto& channel = shown.channel;

    if (! channel.has_value())
    {
        say ({}, Mark::none, Tone::muted, {});
        return;
    }

    // What other channels bring in, beside its own sound or a folder's own tracks.
    const auto count = (size_t) shown.comingIn.size();
    const auto from = count > 0 ? juce::String (input::fromTooltip (text::joinList (shown.comingIn))) : juce::String();
    const auto withOthers = [&] (const juce::String& own) { return count > 0 ? juce::String (input::withOthers (count, own)) : own; };

    // A tooltip's lines: what it plays of its own, what others bring in, and what a click there does.
    const auto lines = [] (std::initializer_list<juce::String> each)
    {
        juce::StringArray all;

        for (const auto& line : each)
            if (line.isNotEmpty())
                all.add (line);

        return all.joinIntoString ("\n");
    };

    if (channel->kind != ChannelKind::track)
    {
        const auto isBus = channel->kind == ChannelKind::bus;

        // In a row of its own, a bus's says what comes in beside its tracks, which the page's top counts.
        if (framed)
        {
            if (count > 0)
                say (input::fromTracks (count), Mark::menu, Tone::muted, lines ({ from, input::clickForOthers }));
            else
                say (input::add, Mark::add, Tone::plain, input::addToBusTooltip);

            return;
        }

        // Under a strip's name, its own tracks, folded and unfolded by a click where it has any.
        const auto forOthers = isBus ? juce::String (input::rightClickForOthers) : juce::String();

        if (channel->tracksInside > 0)
            say (withOthers (input::tracksInside ((size_t) channel->tracksInside)), shown.folded ? Mark::folded : Mark::unfolded,
                 Tone::muted, lines ({ shown.folded ? input::unfoldTooltip : input::foldTooltip, from, forOthers }));
        else
            say (withOthers (input::noTracks), isBus ? Mark::menu : Mark::none, Tone::muted,
                 lines ({ from, isBus ? juce::String (input::clickForOthers) : juce::String() }));

        return;
    }

    if (shown.instrument.has_value())
    {
        const auto slot = describeSlotName (*shown.instrument);
        const auto failed = slot.state == SlotWords::State::failed;
        const auto slotTone = failed ? Tone::danger : slot.state == SlotWords::State::loading ? Tone::muted : Tone::plain;
        say (withOthers (slot.text), failed ? Mark::reload : Mark::menu, slotTone,
             lines ({ failed ? slot.tooltip : juce::String (input::instrumentTooltip (shown.instrument->name)), from }));
        return;
    }

    if (shown.audioInput.isNotEmpty()) // an armed track's, though it was given notes since, with which it can take no other
        say (withOthers (shown.audioInput), Mark::menu, Tone::plain,
             lines ({ input::audioInputTooltip (shown.audioInput), from,
                      channel->needsInstrument ? input::clickForOthers : input::clickForInput }));
    else if (channel->needsInstrument) // notes that nothing plays: the one thing it needs, offered at once
        say (words::deviceSlots::addInstrument, Mark::add, Tone::warning,
             lines ({ words::shared::needsInstrumentTip, from, input::rightClickForOthers }));
    else if (shown.padOf.isNotEmpty())
        say (withOthers (input::pad (shown.padOf)), Mark::menu, Tone::plain,
             lines ({ input::padTooltip (shown.padOf), from, input::clickForOthers }));
    else if (! shown.takesInstrument) // audio clips, which an instrument would silence
        say (withOthers (input::audio), Mark::menu, Tone::muted, lines ({ input::audioTooltip, from, input::clickForOthers }));
    else if (count > 0)
        say (input::fromTracks (count), Mark::menu, Tone::muted, lines ({ from, input::clickForOthers }));
    else
        say (input::add, Mark::add, Tone::plain, input::addTooltip);
}

void InputButton::open()
{
    switch (mark)
    {
        case Mark::none:
            break;
        case Mark::unfolded:
        case Mark::folded:
            setCollapsed (context, shown.track, mark == Mark::unfolded); // as its row in the playlist folds it
            break;
        case Mark::reload:
            reloadDevice (context, shown.instrument->id, *this);
            break;
        case Mark::add:
        case Mark::menu:
            if (mark == Mark::add && shown.channel->needsInstrument) // as it says
                showInstrumentMenu (context, shown.track, *this);
            else
                showInputMenu (context, commands, shown.track, *this);
            break;
    }
}

void InputButton::openMenu()
{
    if (! shown.instrument.has_value())
    {
        showInputMenu (context, commands, shown.track, *this);
        return;
    }

    // As on an effect's name: the menu acts on the selected devices, so on the instrument once it is the one selected.
    showDeviceMenu (context, commands, *shown.instrument, DevicePlace::instrument, shown.track, 0, 1, false, *this,
                    [safe = juce::Component::SafePointer<InputButton> (this)]
                    {
                        if (safe != nullptr && safe->onChanged != nullptr)
                            safe->onChanged();
                    });
}

juce::Colour InputButton::getWordsColour (bool isHighlighted) const
{
    const auto& p = getPalette (*this);

    switch (tone)
    {
        case Tone::danger:
            return p.danger;
        case Tone::warning:
            return isHighlighted ? p.textBright : p.warning;
        case Tone::muted:
            return isHighlighted ? p.textBright : p.textMuted;
        case Tone::plain:
        default:
            return isHighlighted ? p.textBright : p.text;
    }
}

void InputButton::paintButton (juce::Graphics& g, bool isHighlighted, bool isDown)
{
    const auto& p = getPalette (*this);
    const auto strength = isEnabled() ? 1.0f : 0.5f;
    const auto opens = mark != Mark::none;

    // In a row of its own: a button as the output's is, its chevron at its right end, or an add button as every other is; words
    // alone where there is nothing to open.
    if (framed)
    {
        if (opens)
            getLookAndFeel().drawButtonBackground (g, *this, findColour (buttonColourId), isHighlighted, isDown);

        auto area = getLocalBounds().withTrimmedLeft (opens ? getFieldTextInset() : 0).withTrimmedRight (opens ? Space::xs : 0);

        if (opens && mark != Mark::add && mark != Mark::reload)
        {
            drawListArrow (g, *this, getLocalBounds().toFloat());
            area.setRight (juce::roundToInt (getListFieldNameArea (getLocalBounds().toFloat()).getRight()));
        }

        g.setColour (getWordsColour (false).withMultipliedAlpha (strength));
        g.setFont (juce::FontOptions (TextSize::body));
        g.drawText (getButtonText(), area, mark == Mark::add ? juce::Justification::centred : juce::Justification::centredLeft, true);
        return;
    }

    if (hasKeyboardFocus (false))
    {
        g.setColour (p.focus);
        g.drawRoundedRectangle (getLocalBounds().toFloat().reduced (0.5f), cornerRadius, 1.0f);
    }

    const auto colour = getWordsColour (isHighlighted && opens);
    const auto font = juce::Font (juce::FontOptions (TextSize::small));
    const auto area = getLocalBounds().withTrimmedLeft (2);
    const auto hasChevron = opens && mark != Mark::add && mark != Mark::reload;
    const auto markRoom = hasChevron ? (int) chevronSize + 2 : 0;
    const auto width = std::min (area.getWidth() - markRoom,
                                 juce::roundToInt (std::ceil (juce::GlyphArrangement::getStringWidth (font, getButtonText()))));

    g.setColour (colour.withMultipliedAlpha (strength));
    g.setFont (font);
    g.drawText (getButtonText(), area.withWidth (width), juce::Justification::centredLeft, true);

    // The chevron right after the words, as part of them.
    if (hasChevron)
        (mark == Mark::folded ? right : down)
            .draw (g, getMarkArea (area.withTrimmedLeft (width + 2), chevronSize), p.textMuted.withMultipliedAlpha (strength));
}

//==============================================================================
OutputRow::OutputRow (ProjectContext& context, CommandBridge& commands)
{
    setTitle (words::channelStrip::output);
    setOpensMenu (true);
    onClicked = [this, &context, &commands] (bool) { showOutputMenu (context, commands, track, *this); };
}

void OutputRow::show (TrackID newTrack, const std::optional<Channel>& channel, bool choosesOutput)
{
    track = newTrack;
    shown = channel;
    setVisible (channel.has_value() && channel->kind != ChannelKind::plainFolder);
    setEnabled (choosesOutput);
    setButtonText (goesNowhere()                                     ? juce::String (words::channelStrip::noOutput)
                   : shown.has_value() && shown->output.isNotEmpty() ? shown->output
                                                                     : juce::String (words::channelStrip::toMaster));
    setTooltip (! choosesOutput ? words::shared::whereTheSoundGoes
                : goesNowhere() ? words::channelStrip::noOutputTooltip
                                : words::channelStrip::outputTooltip);
    updateArrow();
}

bool OutputRow::goesNowhere() const
{
    return shown.has_value() && shown->kind != ChannelKind::plainFolder && ! shown->hasOutput;
}

void OutputRow::updateArrow()
{
    const auto named = shown.has_value() && shown->output.isNotEmpty();
    setRowIcon (goesNowhere() ? std::nullopt : std::optional (Icon::goesTo),
                named ? getTrackHue (shown->outputColour, *this) : getPalette (*this).textMuted);
}

void OutputRow::lookAndFeelChanged()
{
    RowButton::lookAndFeelChanged();
    updateArrow();
}

//==============================================================================
PanControl::PanControl (const juce::String& title)
    : slider (Fader::Direction::horizontal, title, 0.0)
{
    setFilledFromMiddle (slider);
    showAsPan (slider);
    addAndMakeVisible (slider);
}

void PanControl::resized()
{
    constexpr int letterRoom = 9;
    slider.setBounds (getLocalBounds().reduced (letterRoom, 0));
}

void PanControl::paint (juce::Graphics& g)
{
    g.setColour (getPalette (*this).textMuted);
    g.setFont (juce::FontOptions (TextSize::small));
    g.drawText (words::stripRows::pan::left, getLocalBounds().withTrimmedLeft (1), juce::Justification::centredLeft, false);
    g.drawText (words::stripRows::pan::right, getLocalBounds(), juce::Justification::centredRight, false);
}

//==============================================================================
ValueReadout::ValueReadout (ValueSlider& ofSlider, std::function<juce::String (double)> describeValue)
    : slider (ofSlider),
      describe (std::move (describeValue))
{
    setFont (LookAndFeel::getNumberFont (TextSize::small));
    setJustificationType (juce::Justification::centredRight);
    setBorderSize ({});
    setMinimumHorizontalScale (1.0f);
    setAccessible (false); // screen readers read the slider's value
    ofSlider.setValueReadout (this);
    update();
}

void ValueReadout::update()
{
    setText (describe (slider.getValue()), juce::dontSendNotification);
}

//==============================================================================
PeakNumber::PeakNumber (LevelMeter& ofMeter)
    : juce::Button (words::stripRows::peak::title),
      meter (ofMeter)
{
    setTitle (words::stripRows::peak::title);
    setButtonIntent (*this, ButtonIntent::act);
    setTooltip (words::stripRows::peak::tooltip);
    setWantsKeyboardFocus (false); // no stop for the Tab key in every strip: a new play starts it again too
}

void PeakNumber::restart()
{
    meter.resetHighest();
    update();
}

void PeakNumber::update()
{
    auto now = meter.getHighest();

    if (now.has_value())
        now = *now <= -9.95f ? std::round (*now) : std::round (*now * 10.0f) / 10.0f;

    if (now.has_value() != shown.has_value() || (now.has_value() && ! juce::exactlyEqual (*now, *shown)))
    {
        shown = now;
        setDescription (shown.has_value() ? juce::String (units::decibels (juce::String (*shown, 1))) : juce::String());
        repaint();
    }
}

void PeakNumber::paintButton (juce::Graphics& g, bool isHighlighted, bool)
{
    if (! shown.has_value())
        return;

    const auto& p = getPalette (*this);
    g.setColour (*shown > 0.0f ? p.danger : isHighlighted ? p.text : p.textMuted);
    g.setFont (LookAndFeel::getNumberFont (TextSize::small));
    g.drawText (juce::String (*shown, *shown <= -10.0f ? 0 : 1), getLocalBounds(), juce::Justification::centredRight, false);
}

//==============================================================================
SendRow::SendRow (ProjectContext& projectContext, const Send& send)
    : ValueStrip (words::stripParts::send::level, decibelsToFaderPosition (0.0f)),
      context (projectContext)
{
    setTextSize (TextSize::body);
    showAsDecibels (*this);
    setShownTextFrom (describeLevel);
    attachment.setParameter (getSendLevel (context, send.id));

    onContextMenu = [this] { makeMenu().showMenuAsync (getContextMenuOptions (*this)); };

    show (send);
}

void SendRow::show (const Send& send)
{
    shown = send;
    setTitle (words::stripParts::send::sendTo (send.name));
    setTooltip (words::stripParts::send::rowTooltip (send.name));
    setCaption (send.preFader ? juce::String (words::stripParts::send::beforeFader (send.name)) : send.name);
    updateColours();
}

void SendRow::updateColours()
{
    const auto hue = getTrackHue (shown.colour, *this);
    setCaptionIcon (Icon::goesTo, hue);
    setColour (juce::Slider::rotarySliderFillColourId, hue);
}

void SendRow::lookAndFeelChanged()
{
    ValueStrip::lookAndFeelChanged();
    updateColours();
}

juce::PopupMenu SendRow::makeMenu()
{
    auto menu = attachment.getMenu();
    menu.addSeparator();
    menu.addItem (words::stripParts::send::takeBeforeFader, true, shown.preFader,
                  [&projectContext = context, id = shown.id, before = ! shown.preFader] { setPreFader (projectContext, id, before); });
    menu.addItem (words::stripParts::send::removeSend, [&projectContext = context, id = shown.id] { removeSend (projectContext, id); });
    return menu;
}

//==============================================================================
bool SendRows::show (ProjectContext& context, const std::vector<Send>& sends, juce::Component& parent)
{
    MakingBudget all; // a channel's sends are few: each made at once
    std::vector<SendRow*> now;
    std::vector<DeviceID> ids;

    for (const auto& send : sends)
    {
        auto made = false;
        auto* row = kept.keepOrMake (send.id, all,
                                     [&]
                                     {
                                         made = true;
                                         auto fresh = std::make_unique<SendRow> (context, send);
                                         parent.addAndMakeVisible (*fresh);
                                         return fresh;
                                     });

        if (! made)
            row->show (send);

        now.push_back (row);
        ids.push_back (send.id);
    }

    const auto changed = ids != order;
    kept.dropUnasked ([] (const DeviceID&, const SendRow&) { return false; });
    rows = std::move (now);
    order = std::move (ids);
    return changed;
}

void SendRows::update()
{
    for (auto* row : rows)
        row->update();
}

void SendRows::clear()
{
    kept.clear();
    rows.clear();
    order.clear();
}
} // namespace phazite::ui::strip
