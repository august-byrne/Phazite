// SPDX-License-Identifier: AGPL-3.0-or-later
#include "ChannelStrip.h"
#include "RoutingMenus.h"
#include "model/arrangement/PlaylistModel.h"
#include "model/mixer/FreezeModel.h"
#include "model/presets/PresetModel.h"
#include "model/transport/RecordingModel.h"
#include "ui/devices/DeviceMenus.h"
#include "ui/input/CommandUI.h"
#include "ui/input/LibraryDrag.h"
#include "ui/input/PresetPick.h"
#include "ui/theme/ButtonRole.h"
#include "ui/theme/LookAndFeel.h"
#include "ui/theme/Materials.h"
#include "ui/theme/TrackHue.h"

#include <PhaziteText/ui-mixer.h>

#include <algorithm>
#include <utility>

namespace phazite::ui
{
namespace words = ::phazite::text::ui::mixer;

using namespace strip;

//==============================================================================
ChannelStrip::ChannelStrip (CommandBridge& bridge, ProjectContext& projectContext, TrackID firstTrack)
    : DisplayTicker::Display (static_cast<juce::Component&> (*this), 8.0),
      context (projectContext),
      inputButton (projectContext, bridge),
      effects (projectContext, bridge),
      outputRow (projectContext, bridge),
      addSendButton (words::channelStrip::addSend, Icon::plus),
      volume (words::channelStrip::volume, words::channelStrip::level, decibelsToFaderPosition (0.0f), FaderScale::Marks::alone),
      pan (words::channelStrip::pan),
      muteSolo (projectContext),
      arm (projectContext),
      frozen (projectContext)
{
    setTitle (words::channelStrip::channel);
    arm.onChange = [this]
    {
        resized();         // the arm switch, shown or not
        refreshDue = true; // and what comes in: a track given notes since it was armed says its input until it is disarmed
    };

    nameLabel.setFont (juce::FontOptions (TextSize::body, juce::Font::bold));
    nameLabel.setBorderSize ({});
    nameLabel.setMinimumHorizontalScale (0.8f);
    nameLabel.setInterceptsMouseClicks (false, false); // a click on the name selects the track

    inputButton.onChanged = [this] { refresh(); };
    outputRow.setOpensMenu (true, Space::s);

    showAsDecibels (volume.fader);
    volume.fader.setTooltip (words::shared::volumeTip);
    volume.onMoved = [this] { volumeNumber.update(); };
    volume.onHeld = [this] (std::optional<float> thumbY)
    {
        if (onFaderHeld != nullptr)
            onFaderHeld (thumbY.has_value() ? std::optional ((float) volume.getY() + *thumbY) : std::nullopt);
    };

    pan.slider.setTooltip (words::shared::panTip);

    setButtonIntent (addSendButton, ButtonIntent::add);
    addSendButton.setTooltip (describeNewSend());
    addSendButton.onClick = [this]
    {
        if (sendsFrom (shown.channel))
            showSendMenu (context, track, addSendButton);
    };

    rowView.setTitle (words::channelStrip::devices); // what a screen reader says as the keys go to it, to scroll it
    rowView.setViewedComponent (&rowHolder, false);
    rowView.setScrollBarsShown (true, false);
    rowView.setScrollBarThickness (Space::xs);
    rowHolder.addAndMakeVisible (effects);

    for (auto* c : std::initializer_list<juce::Component*> { &nameLabel, &inputButton, &peakNumber, &rowView, &outputRow, &volume,
                                                             &volumeNumber, &pan, &muteSolo })
        addAndMakeVisible (c);

    addChildComponent (arm);
    addChildComponent (frozen);
    addChildComponent (addSendButton);

    // The Tab key's way through the switches of the title's row, from the one every strip has: the arm switch, which shows as the
    // keys reach the strip, is then still ahead of them. The rest follow from the top.
    muteSolo.setExplicitFocusOrder (1);
    arm.setExplicitFocusOrder (2);
    frozen.setExplicitFocusOrder (3);

    addMouseListener (&pointer, true);

    context.addListener (this);
    setTrack (firstTrack); // once: a strip made as its channel scrolls into view reads it once
}

ChannelStrip::~ChannelStrip()
{
    removeMouseListener (&pointer);
    context.removeListener (this);
    sends.clear(); // before rowHolder, which holds them
    setLookAndFeel (nullptr);
}

void ChannelStrip::setTrack (TrackID newTrack)
{
    track = newTrack;
    effects.setTrack (newTrack);
    muteSolo.setTrack (newTrack);
    arm.setTrack (newTrack);
    frozen.setTrack (newTrack);
    volume.meter.setSource (getLevel (context, newTrack));
    peakNumber.update();
    sends.clear();
    refresh();
}

void ChannelStrip::setSelected (bool isSelected)
{
    if (selected != isSelected)
    {
        selected = isSelected;
        updateLift();
        updateInUse();
        repaint();
    }
}

void ChannelStrip::setShownBelow (bool isShown)
{
    if (shownBelow != isShown)
    {
        shownBelow = isShown;
        updateLift();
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

std::optional<Lift> ChannelStrip::getLift() const
{
    return selected ? std::optional (Lift::selected) : shownBelow ? std::optional (Lift::shown) : std::nullopt;
}

void ChannelStrip::updateLift()
{
    setLookAndFeel (findLiftedLook (*this, getLift()));
}

void ChannelStrip::lookAndFeelChanged()
{
    updateColours();
}

void ChannelStrip::updateColours()
{
    // The switches told what they stand on, the plate as it is lifted.
    const auto& p = getPalette (*this);
    muteSolo.setGround (p.surfaceRaised);
    arm.setMarkInk (getInkFor (p.surfaceRaised, p.text));
}

bool ChannelStrip::showsArm() const
{
    return arm.isShown() && (inUse || isArmed (context, track) || isMidiArmed (context, track));
}

void ChannelStrip::updateInUse()
{
    // While a menu of the strip's is open, the pointer over the menu, what opened it stays.
    const auto menuOpen = inUse && juce::Component::getCurrentlyModalComponent() != nullptr;
    const auto now = shown.channel.has_value() && (selected || isMouseOverOrDragging (true) || reachedByKeys || menuOpen);

    if (inUse != now)
    {
        inUse = now;
        effects.setAddShown (inUse);
        resized();
    }
}

void ChannelStrip::songChanged (const SongChanges& changes)
{
    // Shown at the next tick: a fader dragged on another strip changes the song as often as the mouse moves. Of the devices'
    // changes, only those in this channel, or in a send to it, which it lists (tracks' changes can rename what it shows:
    // where it goes, what comes into it, whether another's solo silences it): read at the tick, and shown where it differs. Its
    // clips say whether it has notes that no instrument plays, or sounds; a folder is folded as its row in the playlist is.
    refreshDue = refreshDue || changes.tracks || (changes.devices && changes.deviceChannels.mayInclude (track))
                 || (changes.clips && changes.clipTracks.mayInclude (track)) || (changes.view && isFolder());
}

void ChannelStrip::focusOfChildComponentChanged (FocusChangeType cause)
{
    reachedByKeys = isReachedByKeys (*this, cause, reachedByKeys);
    updateInUse();

    if (cause == focusChangedByTabKey && hasKeyboardFocus (true) && onFocusedByKeys != nullptr)
        onFocusedByKeys();
}

void ChannelStrip::refresh()
{
    show (readShown());
}

void ChannelStrip::refreshIfChanged()
{
    // Each strip hears every track's change (another track renamed can be the bus it goes into, or one it sends to),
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

    if (effects.show (shown.effects))
        layOutRows();
}

bool ChannelStrip::isFolder() const
{
    return shown.channel.has_value() && (shown.channel->kind == ChannelKind::bus || shown.channel->kind == ChannelKind::plainFolder);
}

ChannelStrip::Shown ChannelStrip::readShown() const
{
    Shown now;
    now.channel = getChannel (context, track);
    now.volume = getVolume (context, track).getRef();
    now.pan = getPan (context, track).getRef();

    now.input = readChannelInput (context, track, now.channel);

    if (! now.channel.has_value())
        return now;

    // A track or a bus chooses where its sound goes; a plain folder has no sound.
    now.choosesOutput = now.channel->kind != ChannelKind::plainFolder && canChooseOutput (context, track);
    now.muteSolo = getMuteSolo (context, track);
    now.frozen = isFrozen (context, track);
    now.effects = effects.getChannelDevices();

    if (sendsFrom (now.channel))
        now.sends = getSends (context, track);

    return now;
}

void ChannelStrip::show (Shown now)
{
    refreshDue = false;
    ++refreshes;
    shown = std::move (now);

    nameLabel.setText (shown.channel.has_value() ? shown.channel->name : juce::String (words::channelStrip::noTrack),
                       juce::dontSendNotification);
    inputButton.show (shown.input);
    inputButton.setVisible (shown.channel.has_value());
    outputRow.show (track, shown.channel, shown.choosesOutput);
    updateColours();

    // A plain folder has no pan of its own: its VCA only scales its tracks.
    volumeAttachment.setParameter (getVolume (context, track));
    panAttachment.setParameter (getPan (context, track));
    volumeNumber.update();

    effects.show (shown.effects);
    sends.show (context, shown.sends, rowHolder);
    muteSolo.update();
    arm.update();
    frozen.update();
    updateInUse();
    resized();
    repaint(); // its mark's colour
}

void ChannelStrip::tick()
{
    // What is due waits until it shows: the ticker ticks it only then (docs/archive/performance-audit.md, U5).
    if (refreshDue)
        refreshIfChanged();

    volumeAttachment.update();
    panAttachment.update();
    volume.update();
    volumeNumber.update();
    sends.update();
    effects.updateCurves();
    updateInUse(); // a menu closed, the pointer elsewhere

    if (arm.isVisible() != showsArm()) // armed or disarmed elsewhere, which changes nothing of the song
        resized();

    peakNumber.update();
}

void ChannelStrip::mouseDown (const juce::MouseEvent&)
{
    if (! shown.channel.has_value())
        return;

    if (onPressed != nullptr)
        onPressed();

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
    // A plate within the mixer's card, lighter while it is selected (its look's raised surface is), and across its top the
    // track's colour as its mark, as a header has it down its left in the playlist.
    drawStripPlate (g, *this, getLift());

    if (shown.channel.has_value())
        drawStripMark (g, *this, getTrackHue (shown.channel->colour, *this), selected);

    // Related to the selected channel by a send or a bus, faint, so the routing shows; and under a device dragged over it from
    // the browser, thicker. None for the selection: an outline there is the keyboard's focus.
    if (related || dropping)
        drawStripOutline (g, *this, dropping);
}

void ChannelStrip::resized()
{
    const StripLayout layout (getLocalBounds(), MeterFader::getWidthFor (FaderScale::Marks::alone));

    // The name, with the track's switches at its right, as FL Studio's mixer has its mute switch at the top: the snowflake of a
    // frozen track, the arm switch of one that records audio, while it is armed or the strip is in use, and mute and solo. Each
    // as large to click as a track header's (WCAG 2.2's target size) where the row is as tall, its key and the arm's light a
    // pair in the middle (PowerSwitch.h: getSwitchKey()), the key's right edge over the rows' right end.
    auto title = layout.title;
    const auto switchSize = juce::jmin (SwitchTint::trackHitSize, title.getHeight());
    title.setRight (title.getRight() + (switchSize - SwitchTint::key) / 2);
    muteSolo.setBounds (title.removeFromRight (switchSize));
    arm.setVisible (showsArm());

    if (arm.isVisible())
        arm.setBounds (title.removeFromRight (switchSize));

    frozen.setVisible (frozen.isTrackFrozen());

    if (frozen.isVisible())
        frozen.setBounds (title.removeFromRight (switchSize).withSizeKeepingCentre (switchSize, switchSize));

    nameLabel.setBounds (title);
    inputButton.setBounds (layout.input);
    peakNumber.setBounds (layout.peak);
    volume.setBounds (layout.fader);
    volumeNumber.setBounds (layout.volume);
    pan.setBounds (layout.pan);

    // The rows: the output's at their foot, always in the same place, and over it the effects and the sends.
    auto rows = layout.rows;
    auto output = rows.removeFromBottom (rowHeight);
    rows.removeFromBottom (rowPitch - rowHeight);
    addSendButton.setVisible (inUse && sendsFrom (shown.channel));

    if (addSendButton.isVisible())
        addSendButton.setBounds (output.removeFromRight (rowPitch + addGap).removeFromRight (rowHeight));

    outputRow.setBounds (output);
    rowView.setBounds (rows);
    layOutRows();
}

void ChannelStrip::layOutRows()
{
    // The effects from the top, and the sends at the foot, right over the output's row, so that they read as one list of where
    // the sound goes; in a strip too full for that, right after its effects, all of it scrolling.
    const auto& sendRows = sends.getRows();
    const auto sendsHeight = sendRows.empty() ? 0 : (int) sendRows.size() * rowPitch - (rowPitch - rowHeight);
    const auto effectsHeight = effects.getPreferredHeight();
    const auto needed = effectsHeight + (sendsHeight > 0 && effectsHeight > 0 ? Space::s : 0) + sendsHeight;
    const auto scrolls = needed > rowView.getHeight();
    const auto rowWidth = std::max (1, rowView.getWidth() - (scrolls ? rowView.getScrollBarThickness() : 0));

    rowHolder.setSize (rowWidth, std::max (needed, rowView.getHeight()));
    effects.setBounds (0, 0, rowWidth, effectsHeight);
    auto y = rowHolder.getHeight() - sendsHeight;

    for (auto* row : sendRows)
    {
        row->setBounds (0, y, rowWidth, rowHeight);
        y += rowPitch;
    }
}

} // namespace phazite::ui
