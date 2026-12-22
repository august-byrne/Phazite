// SPDX-License-Identifier: AGPL-3.0-or-later
#include "ChannelStrip.h"
#include "model/presets/PresetModel.h"
#include "model/transport/RecordingModel.h"
#include "model/transport/TransportModel.h"
#include "ui/input/CommandUI.h"
#include "ui/input/LibraryDrag.h"
#include "ui/input/PresetPick.h"
#include "ui/theme/ButtonRole.h"
#include "ui/theme/LookAndFeel.h"
#include "ui/theme/Materials.h"
#include "ui/theme/TrackHue.h"

#include <PhaziteText/ui-mixer.h>

namespace phazite::ui
{
namespace words = ::phazite::text::ui::mixer;

using namespace strip;

//==============================================================================
ChannelStrip::ChannelStrip (CommandBridge& bridge, ProjectContext& projectContext, TrackID firstTrack)
    : DisplayTicker::Display (static_cast<juce::Component&> (*this), 8.0),
      commands (bridge),
      context (projectContext),
      busButton (words::channelStrip::bus),
      instrumentHeading (words::channelStrip::instrument),
      effectsHeading (words::channelStrip::effects),
      sendsHeading (words::channelStrip::sends),
      instrument (DeviceSlots::Kind::instrument, projectContext, bridge),
      effects (DeviceSlots::Kind::effects, projectContext, bridge),
      addSendButton (words::channelStrip::addSend),
      volume (Fader::Direction::vertical, words::channelStrip::volume, decibelsToFaderPosition (0.0f)),
      meter (words::channelStrip::level, volume),
      pan (words::channelStrip::pan, 0.0),
      muteSolo (projectContext),
      arm (projectContext)
{
    setTitle (words::channelStrip::channel);
    arm.onChange = [this]
    {
        shown.input = describeInput (shown.channel);
        inputLabel.setText (shown.input, juce::dontSendNotification);
        resized(); // the arm switch, shown or not
    };

    nameLabel.setJustificationType (juce::Justification::centred);
    nameLabel.setFont (juce::FontOptions (TextSize::body, juce::Font::bold));
    nameLabel.setInterceptsMouseClicks (false, false); // a click on the name selects the track

    for (auto* label : { &inputLabel })
    {
        label->setJustificationType (juce::Justification::centred);
        label->setFont (juce::FontOptions (TextSize::small));
        label->setMinimumHorizontalScale (0.8f);
        label->setInterceptsMouseClicks (false, false);
    }

    setButtonIntent (outputButton, ButtonIntent::open);
    outputButton.setTitle (words::channelStrip::output);
    outputButton.onClick = [this] { showOutputMenu (context, commands, track, outputButton); };

    setButtonIntent (busButton, ButtonIntent::toggle);
    busButton.setTitle (words::channelStrip::mixAsABus);
    busButton.onClick = [this]
    {
        const auto& channel = shown.channel;

        if (channel.has_value() && (channel->kind == ChannelKind::bus || channel->kind == ChannelKind::plainFolder))
            setMixedAsBus (context, track, channel->kind != ChannelKind::bus);

        refresh();
    };

    showAsDecibels (volume);
    showAsPan (pan);
    volume.setTooltip (words::shared::volumeTip);
    pan.setTooltip (words::shared::panTip);

    setButtonIntent (addSendButton, ButtonIntent::add);
    addSendButton.setTooltip (describeNewSend());
    addSendButton.onClick = [this] { showSendMenu(); };

    slotView.setTitle (words::channelStrip::devices); // what a screen reader says as the keys go to it, to scroll it
    slotView.setViewedComponent (&slotHolder, false);
    slotView.setScrollBarsShown (true, false);
    slotView.setScrollBarThickness (6);

    for (auto* c : std::initializer_list<juce::Component*> { &instrumentHeading, &instrument, &effectsHeading, &effects, &sendsHeading,
                                                             &addSendButton })
        slotHolder.addAndMakeVisible (c);

    for (auto* c : std::initializer_list<juce::Component*> { &nameLabel, &inputLabel, &busButton, &slotView, &outputButton, &meter, &volume,
                                                             &volumeScale, &pan, &muteSolo, &cpuBar })
        addAndMakeVisible (c);

    addChildComponent (arm);

    context.addListener (this);
    setTrack (firstTrack); // once: a strip made as its channel scrolls into view reads it once
}

ChannelStrip::~ChannelStrip()
{
    context.removeListener (this);
    sendSlots.clear(); // before slotHolder, which holds them
}

void ChannelStrip::setTrack (TrackID newTrack)
{
    track = newTrack;
    instrument.setTrack (newTrack);
    effects.setTrack (newTrack);
    muteSolo.setTrack (newTrack);
    arm.setTrack (newTrack);
    meter.setSource (getLevel (context, newTrack));
    sendSlots.clear();
    refresh();
    resized(); // a folder's header has the bus switch
}

void ChannelStrip::setSelected (bool isSelected)
{
    if (selected != isSelected)
    {
        selected = isSelected;
        updateColours();
    }
}

void ChannelStrip::setShownBelow (bool isShown)
{
    if (shownBelow != isShown)
    {
        shownBelow = isShown;
        updateColours();
    }
}

void ChannelStrip::setRelated (bool isRelated)
{
    if (related != isRelated)
    {
        related = isRelated;
        repaint();
    }
}

void ChannelStrip::songChanged (const SongChanges& changes)
{
    // Shown at the next tick: a fader dragged on another strip changes the song as often as the mouse moves. Of the devices'
    // changes, only those in this channel, or in a send to it, which it lists (tracks' changes can rename what it shows:
    // where it goes, what sends to it, whether another's solo silences it): read at the tick, and shown where it differs.
    refreshDue = refreshDue || changes.tracks || (changes.devices && changes.deviceChannels.mayInclude (track));
    needDue = needDue || (changes.clips && changes.clipTracks.mayInclude (track)); // notes that have no instrument to play them
}

void ChannelStrip::focusOfChildComponentChanged (FocusChangeType cause)
{
    if (cause == focusChangedByTabKey && hasKeyboardFocus (true) && onFocusedByKeys != nullptr)
        onFocusedByKeys();
}

void ChannelStrip::refresh()
{
    show (readShown());
}

void ChannelStrip::refreshIfChanged()
{
    // Each strip hears every track's change (another track renamed can be the bus it goes into, or one that sends to it),
    // and the changes of where sound can go: it reads what it shows, and shows it again only where it differs.
    if (auto now = readShown(); now != shown)
    {
        show (std::move (now));
        return;
    }

    refreshDue = false;

    // Its switch and its slots change by themselves as they are clicked (a device removed from its menu, switched off): where
    // the song went back to what the strip shows before this tick (an Undo at once), they show it again. Each compares, and
    // changes nothing where it shows it already.
    muteSolo.update();
    const auto rebuilt = instrument.show (shown.instrument);

    if (effects.show (shown.effects) || rebuilt)
        layOutSlots();

    if (std::exchange (needDue, false))
        instrument.refreshNeed();
}

ChannelStrip::Shown ChannelStrip::readShown() const
{
    Shown now;
    now.channel = getChannel (context, track);
    now.volume = getVolume (context, track).getRef();
    now.pan = getPan (context, track).getRef();

    // A track, a bus or a return chooses where its sound goes; a plain folder has no sound.
    now.choosesOutput = now.channel.has_value() && now.channel->kind != ChannelKind::plainFolder && canChooseOutput (context, track);
    now.input = describeInput (now.channel);
    now.muteSolo = track.isValid() ? getMuteSolo (context, track) : std::nullopt;
    now.instrument = instrument.getChannelDevices();
    now.effects = effects.getChannelDevices();

    // A slot for every return the channel can send to (tracks, buses and returns send; plain folders don't).
    if (sendsFrom (now.channel))
    {
        now.sends = getSendTargets (context, track);

        for (const auto& each : getReturns (context))
            now.returns.push_back (each.id);
    }

    return now;
}

void ChannelStrip::show (Shown now)
{
    refreshDue = needDue = false;
    ++refreshes;
    const auto shownColour = shown.channel.has_value() ? std::optional (shown.channel->colour) : std::nullopt;
    shown = std::move (now);

    showChannel();
    attachControls();
    instrument.show (shown.instrument);
    effects.show (shown.effects);
    sendSlots.show (context, track, shown.sends, slotHolder);
    muteSolo.update();
    arm.update();
    layOutSlots();

    // The track's mark and its name's wash, when its color changes (it follows the track's place in the palette unless it has its
    // own).
    if ((shown.channel.has_value() ? std::optional (shown.channel->colour) : std::nullopt) != shownColour)
        updateColours();
}

void ChannelStrip::updateColours()
{
    // As a track's header in the playlist (TrackHeader::updateColours()): the text colour where it reads on the wash, else black
    // or white, whichever reads better; the switches told what they stand on.
    const auto ground = getHeaderGround();
    const auto ink = getInkFor (ground, getPalette (*this).text);
    nameLabel.setColour (juce::Label::textColourId, ink);
    inputLabel.setColour (juce::Label::textColourId, ink);
    muteSolo.setGround (ground);
    arm.setMarkInk (ink);
    repaint();
}

void ChannelStrip::lookAndFeelChanged()
{
    updateColours();
}

void ChannelStrip::showChannel()
{
    const auto& channel = shown.channel;
    nameLabel.setText (channel.has_value() ? channel->name : juce::String (words::channelStrip::noTrack), juce::dontSendNotification);
    inputLabel.setText (shown.input, juce::dontSendNotification);
    outputButton.setButtonText (strip::describeOutput (channel));

    const auto chooses = shown.choosesOutput;
    outputButton.setEnabled (chooses);
    outputButton.setTooltip (chooses ? words::channelStrip::outputTooltip : words::shared::whereTheSoundGoes);
}

void ChannelStrip::attachControls()
{
    // A plain folder has no pan of its own: its VCA only scales its tracks.
    volumeAttachment.setParameter (getVolume (context, track));
    panAttachment.setParameter (getPan (context, track));

    // Instruments go on tracks: folders and returns take effects only. Sends come from tracks, buses and returns.
    const auto& channel = shown.channel;
    const auto kind = channel.has_value() ? channel->kind : ChannelKind::track;
    const auto holdsInstrument = channel.has_value() && kind == ChannelKind::track;
    const auto sends = sendsFrom (channel);
    instrumentHeading.setVisible (holdsInstrument);
    instrument.setVisible (holdsInstrument);
    sendsHeading.setVisible (sends);
    addSendButton.setVisible (sends);

    // A folder's bus switch. A bus with effects stays one: making it plain would take them away.
    const auto folder = channel.has_value() && (kind == ChannelKind::bus || kind == ChannelKind::plainFolder);
    const auto bus = channel.has_value() && kind == ChannelKind::bus, hasEffects = channel.has_value() && channel->hasEffects;
    busButton.setVisible (folder);
    busButton.setToggleState (bus, juce::dontSendNotification);
    busButton.setEnabled (! (bus && hasEffects));
    busButton.setTooltip (! bus        ? words::channelStrip::busTooltips::plainFolder
                          : hasEffects ? words::channelStrip::busTooltips::busWithEffects
                                       : words::channelStrip::busTooltips::bus);
}

void ChannelStrip::showSendMenu()
{
    if (sendsFrom (shown.channel))
        showNewSendMenu (context, track, addSendButton);
}

juce::String ChannelStrip::describeInput (const std::optional<Channel>& channel) const
{
    if (! channel.has_value())
        return {};

    switch (channel->kind)
    {
        case ChannelKind::bus: // its Bus switch says what it is, and its tooltip what that does
        case ChannelKind::plainFolder:
            return {};
        case ChannelKind::returnTrack: // a return says which tracks send to it
            return channel->senders.isEmpty() ? juce::String (words::channelStrip::input::returnFromNothing)
                                              : juce::String (words::channelStrip::input::returnFrom (text::joinList (channel->senders)));
        case ChannelKind::track:
            break;
    }

    // A track that records audio says from what, while it is armed; then a track others play into, which (Schema.h:
    // trackOutput); then a track that records audio, from what; the track live MIDI plays, that it is fed MIDI.
    const auto input = getTrackInput (context, track);
    const auto recordsAudio = input.isNotEmpty() && hasAudioArm (context, track);

    if (recordsAudio && isArmed (context, track))
        return words::channelStrip::input::armed (phazite::describeInput (input));

    if (const auto comingIn = describeComingIn (channel); comingIn.isNotEmpty())
        return comingIn;

    if (recordsAudio)
        return words::channelStrip::input::fromInput (phazite::describeInput (input));

    if (canRecordMidi (context, track) && getLiveMidiTrack (context) == track)
        return isMidiArmed (context, track) ? words::channelStrip::input::armedMidi : words::channelStrip::input::midi;

    return {};
}

void ChannelStrip::tick()
{
    // What is due waits until it shows: the ticker ticks it only then (docs/archive/performance-audit.md, U5).
    if (refreshDue)
        refreshIfChanged();
    else if (std::exchange (needDue, false))
        instrument.refreshNeed();

    volumeAttachment.update();
    panAttachment.update();

    sendSlots.update();
    cpuBar.setLoad (getCpuLoad (context, track));
}

void ChannelStrip::mouseDown (const juce::MouseEvent&)
{
    if (shown.channel.has_value())
        context.getSongSelection().selectOnly (track);
}

bool ChannelStrip::isInterestedInDragSource (const SourceDetails& details)
{
    return shown.channel.has_value()
           && (getDraggedDevice (details.description).has_value() || getDraggedPreset (details.description).has_value());
}

void ChannelStrip::itemDragEnter (const SourceDetails&)
{
    dropping = true;
    repaint();
}

void ChannelStrip::itemDragExit (const SourceDetails&)
{
    dropping = false;
    repaint();
}

void ChannelStrip::itemDropped (const SourceDetails& details)
{
    itemDragExit (details);

    if (! shown.channel.has_value())
        return;

    // A device, or a preset: a device's or a container's on this channel, a track's on a new track after it.
    auto placed = false;

    if (const auto device = getDraggedDevice (details.description))
        placed = addDeviceTo (context, track, *device);
    else if (const auto preset = getDraggedPreset (details.description))
        placed = dropPreset (context, details.description, *preset, track);

    if (placed)
        markPlaced (details.description);
}

void ChannelStrip::paint (juce::Graphics& g)
{
    // A plate within the mixer's card, its corners nested in the card's (getNestedCorner()), as the master's are; the outlines
    // on its edge round with it. Rounded rectangles, which Direct2D draws as they are, with no path made at a paint.
    const auto& p = getPalette (*this);
    const auto look = getLook (*this);
    const auto plate = getLocalBounds().reduced (plateInset, 0).toFloat();
    const auto corner = getNestedCorner (look, (float) plateInset);
    g.setColour (p.surfaceRaised);
    g.fillRoundedRectangle (plate, corner);

    // The track's colour as its mark, across its top, as a header has it down its left in the playlist.
    if (shown.channel.has_value())
        drawTrackMark (g, look, p,
                       { .area = getColourMarkArea(), .colour = getTrackHue (shown.channel->colour, *this), .ground = p.surfaceRaised });

    // Selected, its name's rows washed in the track's colour, as its header is in the playlist, and half as much while the lower
    // panel shows its devices without its being selected; not the whole strip, whose muted words wouldn't read on a wash.
    if (const auto ground = getHeaderGround(); ground != p.surfaceRaised)
        drawRowWash (g, look, getHeaderArea().expanded (plateInset, 0).toFloat(), ground);

    // Related to the selected channel by a send or a bus, faint, so the routing shows; and under a device dragged over it from
    // the browser, thicker. None for the selection: an outline there is the keyboard's focus.
    if (related || dropping)
    {
        g.setColour (p.accent.withAlpha (dropping ? 1.0f : relatedOutlineAlpha));
        g.drawRoundedRectangle (plate.reduced (0.5f), corner, dropping ? 2.0f : 1.0f);
    }
}

juce::Colour ChannelStrip::getHeaderGround() const
{
    const auto& p = getPalette (*this);

    if (! shown.channel.has_value() || ! (selected || shownBelow))
        return p.surfaceRaised;

    return getTrackWashOver (p.surfaceRaised, getTrackHue (shown.channel->colour, *this), *this, selected ? 1.0f : TrackTint::shownWash);
}

juce::Rectangle<int> ChannelStrip::getHeaderArea() const
{
    return getLocalBounds().reduced (Space::xs + plateInset, Space::xs).withTrimmedTop (markRoom).withHeight (headerHeight - markRoom);
}

juce::Rectangle<float> ChannelStrip::getColourMarkArea() const
{
    // As wide as what the strip holds, inside the padding its parts keep (resized()), so centred on the strip; its foot where
    // the room over the name ends.
    const auto inset = (float) (Space::xs + plateInset);
    const auto foot = (float) (Space::xs + markRoom);
    return { inset, foot - (float) TrackStrip::width, (float) getWidth() - 2.0f * inset, (float) TrackStrip::width };
}

void ChannelStrip::resized()
{
    auto area = getLocalBounds().reduced (Space::xs + plateInset, Space::xs);

    // Along the bottom, how much CPU the track's devices take.
    cpuBar.setBounds (area.removeFromBottom (CpuBar::height).reduced (Space::xs, 0));
    area.removeFromBottom (Space::xs);
    area.removeFromTop (headerHeight);

    // The name, with the track's switches at its right, as FL Studio's mixer has its mute switch at the top: the arm switch of
    // a track that records audio, and mute and solo.
    auto header = getHeaderArea();
    auto nameRow = header.removeFromTop (controlHeight - 4);
    // Each as large to click as a track header's (WCAG 2.2's target size) where the row is as tall, its key and the arm's light
    // a pair in the middle (PowerSwitch.h: getSwitchKey()).
    const auto switchSize = juce::jmin (SwitchTint::trackHitSize, nameRow.getHeight());
    const auto placeSwitch = [&nameRow, switchSize] (juce::Component& c)
    { c.setBounds (nameRow.removeFromRight (switchSize).withSizeKeepingCentre (switchSize, switchSize)); };
    placeSwitch (muteSolo);
    arm.setVisible (arm.isShown());

    if (arm.isVisible())
        placeSwitch (arm);

    nameLabel.setBounds (nameRow);

    if (busButton.isVisible())
        busButton.setBounds (header.removeFromRight (40).reduced (0, 1));

    inputLabel.setBounds (header);

    // At the bottom: the fader with its scale and the meter, as tall in every strip, pan, and where the sound goes. The
    // instrument, effects and sends get what is left above them, and scroll. (The mixer keeps the strip at least
    // getMinimumHeight() tall.)
    auto faderArea = area.removeFromBottom (faderHeight)
                         .withSizeKeepingCentre (std::min (area.getWidth(), faderWidth + FaderScaleTint::width), faderHeight);
    volumeScale.setBounds (faderArea.removeFromLeft (FaderScaleTint::width));
    meter.setBounds (faderArea.removeFromRight (meterWidth));
    volume.setBounds (faderArea);
    area.removeFromBottom (Space::xs);

    pan.setBounds (area.removeFromBottom (panKnobSize).withSizeKeepingCentre (panKnobSize, panKnobSize));
    area.removeFromBottom (Space::xs);
    outputButton.setBounds (area.removeFromBottom (outputHeight));
    area.removeFromBottom (Space::xs);

    slotView.setBounds (area);
    layOutSlots();
}

int ChannelStrip::getMinimumHeight()
{
    // As resized() lays it out: the header, a heading and a button, where the sound goes, pan, the fader, and the CPU bar.
    return 2 * Space::xs + headerHeight + minSlotsHeight + outputHeight + panKnobSize + faderHeight + 3 * Space::xs + CpuBar::height
           + Space::xs;
}

void ChannelStrip::layOutSlots()
{
    // Top to bottom as the sound goes: the instrument (on tracks) and the effects from the top, then the sends (from tracks) at
    // the foot, over where the sound goes, a row for every return in one order, so that a return's knobs stand in one row across
    // the mixer, however many effects each strip has: empty where the strip can't send to it (its own, or one that would make a
    // loop). In a strip too full for that, right after its effects, the slots scrolling.
    const auto slotWidth = std::max (1, slotView.getWidth() - slotView.getScrollBarThickness());
    auto y = 0;

    const auto place = [&y, slotWidth] (juce::Component& component, int height, int gapAfter)
    {
        component.setBounds (0, y, slotWidth, height);
        y += height + gapAfter;
    };

    if (instrument.isVisible())
    {
        place (instrumentHeading, headingHeight, 0);
        place (instrument, instrument.getPreferredHeight(), Space::s);
    }

    place (effectsHeading, headingHeight, 0);
    place (effects, effects.getPreferredHeight(), Space::s);

    if (addSendButton.isVisible())
    {
        const auto sendsHeight = headingHeight + (int) shown.returns.size() * (sendHeight + Space::xs) + buttonHeight;
        y = std::max (y, slotView.getHeight() - sendsHeight);
        place (sendsHeading, headingHeight, 0);

        for (const auto each : shown.returns)
        {
            if (auto* slot = sendSlots.find (each))
                place (*slot, sendHeight, Space::xs);
            else
                y += sendHeight + Space::xs;
        }

        place (addSendButton, buttonHeight, 0);
    }

    slotHolder.setSize (slotWidth, y);
}

} // namespace phazite::ui
