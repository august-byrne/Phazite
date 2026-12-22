// SPDX-License-Identifier: AGPL-3.0-or-later
#include "StripRows.h"
#include "DeviceSlots.h"
#include "model/arrangement/PlaylistModel.h"
#include "model/mixer/MixerModel.h"
#include "model/project/ProjectContext.h"
#include "model/transport/RecordingModel.h"
#include "model/transport/TransportModel.h"
#include "ui/devices/DeviceMenus.h"
#include "ui/theme/LookAndFeel.h"
#include "ui/theme/Popups.h"
#include "ui/theme/TrackHue.h"

#include <PhaziteText/ui-mixer.h>
#include <PhaziteText/units.h>

#include <algorithm>
#include <cmath>
#include <memory>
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
    g.drawText (getButtonText(), area, juce::Justification::centredLeft, true);
}

//==============================================================================
ChannelInput readChannelInput (const ProjectContext& context, TrackID track, const std::optional<Channel>& channel)
{
    ChannelInput input { .track = track, .channel = channel };

    if (! channel.has_value())
        return input;

    if (channel->kind == ChannelKind::track)
    {
        input.instrument = getInstrument (context, track);
        input.takesInstrument = takesInstrumentDropped (context, track);

        if (const auto name = getTrackInput (context, track); name.isNotEmpty() && hasAudioArm (context, track))
            input.audioInput = describeInput (name);
    }
    else if (channel->kind != ChannelKind::returnTrack)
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
    onClicked = [this] (bool) { open(); };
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

    if (channel->kind == ChannelKind::bus || channel->kind == ChannelKind::plainFolder)
    {
        say (input::tracksInside ((size_t) channel->tracksInside), shown.folded ? Mark::folded : Mark::unfolded, Tone::muted,
             shown.folded ? input::unfoldTooltip : input::foldTooltip);
        return;
    }

    // What other channels bring in: a return's senders, or what plays into a track beside its own sound.
    const auto& others = channel->kind == ChannelKind::returnTrack ? channel->senders : channel->playingIn;
    const auto count = (size_t) others.size();
    const auto from = count > 0 ? juce::String (input::fromTooltip (text::joinList (others))) : juce::String();
    const auto withOthers = [&] (const juce::String& own) { return count > 0 ? juce::String (input::withOthers (count, own)) : own; };
    const auto andFrom = [&] (const juce::String& own) { return count > 0 ? own + "\n" + from : own; };

    if (channel->kind == ChannelKind::returnTrack)
    {
        say (count > 0 ? juce::String (input::fromTracks (count)) : juce::String (input::fromNothing), Mark::none, Tone::muted,
             count > 0 ? from : juce::String (input::fromNothingTooltip));
        return;
    }

    if (shown.instrument.has_value())
    {
        const auto slot = describeSlotName (*shown.instrument);
        const auto failed = slot.state == SlotWords::State::failed;
        const auto slotTone = failed ? Tone::danger : slot.state == SlotWords::State::loading ? Tone::muted : Tone::plain;
        say (withOthers (slot.text), failed ? Mark::reload : Mark::menu, slotTone,
             andFrom (failed ? slot.tooltip : juce::String (input::instrumentTooltip (shown.instrument->name))));
        return;
    }

    if (shown.audioInput.isNotEmpty())
    {
        say (withOthers (shown.audioInput), Mark::none, Tone::plain, andFrom (input::audioInputTooltip (shown.audioInput)));
        return;
    }

    // A track with audio clips takes no instrument, which would silence them.
    if (! shown.takesInstrument)
    {
        say (withOthers (input::audio), Mark::none, Tone::muted, andFrom (input::audioTooltip));
        return;
    }

    if (count > 0 && ! channel->needsInstrument)
    {
        say (input::fromTracks (count), Mark::menu, Tone::muted, from);
        return;
    }

    say (words::deviceSlots::addInstrument, Mark::add, channel->needsInstrument ? Tone::warning : Tone::plain,
         channel->needsInstrument ? words::shared::needsInstrumentTip : words::shared::addInstrumentTip);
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
            if (shown.instrument.has_value())
                makeMenu().showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this));
            else
                showInstrumentMenu (context, shown.track, *this);
            break;
    }
}

juce::PopupMenu InputButton::makeMenu()
{
    juce::PopupMenu menu;

    if (! shown.instrument.has_value())
        return menu;

    menu.addItem (words::channelStrip::input::showInDevices, [&projectContext = context, &bridge = commands, device = *shown.instrument]
                  { showDevice (projectContext, bridge, device); });
    menu.addSeparator();
    const auto ofDevice = makeDeviceMenu (context, commands, *shown.instrument, DevicePlace::instrument, shown.track, 0, 1, false, *this,
                                          [safe = juce::Component::SafePointer<InputButton> (this)]
                                          {
                                              if (safe != nullptr && safe->onChanged != nullptr)
                                                  safe->onChanged();
                                          });

    for (juce::PopupMenu::MenuItemIterator item (ofDevice); item.next();)
        menu.addItem (item.getItem());

    return menu;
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
    const auto named = channel.has_value() && channel->output.isNotEmpty();
    setVisible (channel.has_value() && channel->kind != ChannelKind::plainFolder);
    setEnabled (choosesOutput);
    setButtonText (named ? channel->output : juce::String (words::channelStrip::toMaster));
    setTooltip (choosesOutput ? words::channelStrip::outputTooltip : words::shared::whereTheSoundGoes);
    updateArrow();
}

void OutputRow::updateArrow()
{
    const auto named = shown.has_value() && shown->output.isNotEmpty();
    setRowIcon (Icon::goesTo, named ? getTrackHue (shown->outputColour, *this) : getPalette (*this).textMuted);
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
std::vector<ShownSend> getShownSends (const ProjectContext& context, TrackID track, const std::optional<Channel>& channel)
{
    std::vector<ShownSend> sends;

    if (sendsFrom (channel))
        for (const auto& target : getSendTargets (context, track))
            if (target.send.has_value())
                if (const auto to = getChannel (context, target.returnTrack))
                    sends.push_back ({ target.send->id, to->id, to->name, to->colour, target.send->preFader });

    return sends;
}

SendRow::SendRow (ProjectContext& projectContext, const ShownSend& send)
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

void SendRow::show (const ShownSend& send)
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
bool SendRows::show (ProjectContext& context, const std::vector<ShownSend>& sends, juce::Component& parent)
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
