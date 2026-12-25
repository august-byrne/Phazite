// SPDX-License-Identifier: AGPL-3.0-or-later
#include "InspectorTrackPage.h"
#include "RoutingMenus.h"
#include "StripParts.h"
#include "model/arrangement/PlaylistModel.h"
#include "model/arrangement/SongSelection.h"
#include "model/automation/AutomationModel.h"
#include "model/project/ProjectContext.h"
#include "player/transport/RecordingModel.h"
#include "ui/components/ValueText.h"
#include "ui/input/CommandBridge.h"
#include "ui/input/CommandUI.h"
#include "ui/theme/ButtonRole.h"
#include "ui/theme/LookAndFeel.h"

#include <PhaziteText/model-mixer.h>
#include <PhaziteText/ui-mixer.h>
#include <PhaziteText/ui-playlist.h>

#include <algorithm>
#include <utility>

namespace phazite::ui
{
namespace words = ::phazite::text::ui::mixer;

using namespace strip;

namespace
{
    constexpr int valueWidth = 62; // "-12.5 dB", at the right of a slider
} // namespace

//==============================================================================
InspectorTrackPage::SliderRow::SliderRow (juce::Component& s, ValueReadout& v)
    : slider (s),
      value (v)
{
    addAndMakeVisible (slider);
    addAndMakeVisible (value);
}

void InspectorTrackPage::SliderRow::resized()
{
    auto area = getLocalBounds();
    value.setBounds (area.removeFromRight (valueWidth));
    slider.setBounds (area);
}

//==============================================================================
InspectorTrackPage::OutputList::OutputList (CommandBridge& commands, ProjectContext& projectContext)
    : context (projectContext),
      output (projectContext, commands),
      addSend (words::channelStrip::addSend, Icon::plus)
{
    setButtonIntent (addSend, ButtonIntent::add);
    addSend.setTooltip (describeNewSend());
    addSend.onClick = [this] { showSendMenu (context, track, addSend); };
    addAndMakeVisible (output);
    addAndMakeVisible (addSend);
}

InspectorTrackPage::OutputList::~OutputList()
{
    sends.clear();
}

void InspectorTrackPage::OutputList::show (TrackID newTrack, const std::optional<Channel>& channel)
{
    track = newTrack;
    sends.show (context, sendsFrom (channel) ? getSends (context, track) : std::vector<Send>(), *this);
    output.show (track, channel, channel.has_value() && channel->kind != ChannelKind::plainFolder && canChooseOutput (context, track));
    addSend.setVisible (sendsFrom (channel));
    resized();
}

int InspectorTrackPage::OutputList::getPreferredHeight() const
{
    return (int) sends.getRows().size() * rowPitch + rowHeight;
}

void InspectorTrackPage::OutputList::resized()
{
    auto area = getLocalBounds();

    for (auto* row : sends.getRows())
    {
        row->setBounds (area.removeFromTop (rowHeight));
        area.removeFromTop (rowPitch - rowHeight);
    }

    auto line = area.removeFromTop (rowHeight);

    if (addSend.isVisible())
        addSend.setBounds (line.removeFromRight (rowPitch + addGap).removeFromRight (rowHeight));

    output.setBounds (line);
}

//==============================================================================
InspectorTrackPage::InspectorTrackPage (CommandBridge& bridge, ProjectContext& c, TrackID id)
    : InspectorPage (words::inspector::texts::track),
      context (c),
      track (id),
      input (c, bridge),
      effects (c, bridge),
      volume (Fader::Direction::horizontal, words::inspector::rows::volume, decibelsToFaderPosition (0.0f)),
      pan (words::inspector::rows::pan),
      volumeValue (volume, [this] (double) { return volume.getTextFromValue (volume.getValue()); }),
      panValue (pan.slider, [] (double value) { return formatPanShort (value); }),
      outputs (bridge, c),
      frozen (c),
      muteSolo (c)
{
    title.letChooseColour (words::inspector::tooltips::theTracksColorWhich,
                           [this] (juce::Component& mark)
                           {
                               showColourMenu (mark, title.getColour(),
                                               [&projectContext = context, shownTrack = track] (TrackColourKey chosen)
                                               { setTrackColours (projectContext, { shownTrack }, chosen); });
                           });
    title.addAction (frozen);
    title.addAction (muteSolo);

    input.setFramed (true);
    input.onChanged = [this] { refresh(); };
    effects.setOnPanel();
    effects.setAddShown (true);

    setSlim (volume);
    showAsDecibels (volume);
    volume.setTooltip (words::shared::volumeTip);
    pan.slider.setTooltip (words::shared::panTip);

    // As the page's other values are, and their right edges over the sends'.
    for (auto* value : { &volumeValue, &panValue })
    {
        value->setFont (LookAndFeel::getNumberFont (TextSize::body));
        value->setBorderSize ({ 0, 0, 0, Space::xs + 2 });
    }

    setButtonIntent (busButton, ButtonIntent::toggle);
    busButton.setButtonText (::phazite::text::model::mixer::commands::track::mixAsBus::name);
    busButton.onClick = [this]
    {
        setMixedAsBus (context, track, ! busButton.getToggleState());
        refresh();
    };

    for (const auto mode : { AutomationMode::read, AutomationMode::touch, AutomationMode::latch, AutomationMode::write })
        modeBox.addItem (getAutomationModeName (mode), (int) mode + 1);

    modeBox.setTitle (words::inspector::titles::automationMode);
    modeBox.setTooltip (::phazite::text::ui::playlist::playlistAutomation::header::modeTip);
    modeBox.onChange = [this] { setAutomationMode (context, track, (AutomationMode) (modeBox.getSelectedId() - 1)); };
    setButtonIntent (lanesButton, ButtonIntent::act);
    lanesButton.setTooltip (words::inspector::tooltips::showsTheTracksAutomation);
    lanesButton.onClick = [this]
    {
        toggleAutomationLanes (context, { track });
        refresh();
    };

    addRow (words::inspector::rows::input, input);
    addRow (words::inspector::rows::mixing, busButton);
    addRow (words::inspector::rows::effects, effects, [this] (int) { return effects.getPreferredHeight(); });
    startGroup();
    addRow (words::inspector::rows::volume, volumeRow);
    addRow (words::inspector::rows::pan, panRow);
    startGroup();
    addRow (words::inspector::rows::output, outputs, [this] (int) { return outputs.getPreferredHeight(); });
    startGroup();
    addRow (words::inspector::rows::automation, modeBox);
    addRow ({}, lanesButton);
    showTrack();
}

InspectorTrackPage::~InspectorTrackPage() = default;

bool InspectorTrackPage::take (const Inspector::Target& selected)
{
    if (selected.kind != Inspector::Target::Kind::track)
        return false;

    track = selected.track;
    showTrack();
    return true;
}

void InspectorTrackPage::showTrack()
{
    isMaster = track == getMasterTrack (context);

    if (isMaster)
        effects.setMaster();
    else
        effects.setTrack (track);

    // The name typed over, but for the master, which is what it is.
    if (isMaster)
        title.letRename ({}, nullptr);
    else
        title.letRename (words::inspector::tooltips::theTracksNameType,
                         [this] (const juce::String& name)
                         {
                             renameTrack (context, track, name);
                             refresh();
                         });

    outputs.clear();
    muteSolo.setVisible (! isMaster);
    muteSolo.setTrack (isMaster ? TrackID() : track);
    frozen.setTrack (isMaster ? TrackID() : track);
    refresh();
}

void InspectorTrackPage::refresh()
{
    channel = isMaster ? std::nullopt : getChannel (context, track);

    if (! isMaster && ! channel.has_value())
        return;

    frozen.update();
    frozen.setVisible (frozen.isTrackFrozen());
    title.resized(); // the name's room, beside the snowflake or without it
    title.setColour (isMaster ? std::nullopt : std::optional (channel->colour));
    title.showName (isMaster ? juce::String (words::inspector::texts::master) : channel->name);
    showAbout();

    const auto isFolder = channel.has_value() && (channel->kind == ChannelKind::bus || channel->kind == ChannelKind::plainFolder);
    const auto hasSound = isMaster || channel->kind != ChannelKind::plainFolder; // a plain folder only scales its tracks' volumes
    armed = ! isMaster && isArmed (context, track);
    input.show (readChannelInput (context, track, channel));
    setRowVisible (input, hasSound && ! isMaster);
    showBusButton();
    setRowVisible (busButton, isFolder);
    effects.refresh();
    setRowVisible (effects, hasSound);

    volumeAttachment.setParameter (isMaster ? getMasterVolume (context) : getVolume (context, track));
    panAttachment.setParameter (isMaster ? ParameterHandle() : getPan (context, track));
    volumeValue.update();
    panValue.update();
    setRowVisible (panRow, hasSound && ! isMaster);
    outputs.show (track, channel);
    setRowVisible (outputs, hasSound && ! isMaster);

    modeBox.setSelectedId ((int) getAutomationMode (context, track) + 1, juce::dontSendNotification);
    showLanesButton();
    laidOutEffects = effects.getPreferredHeight();
}

void InspectorTrackPage::showAbout()
{
    namespace about = words::inspector::about;

    if (isMaster)
    {
        setAbout (about::master);
        return;
    }

    const auto count = (size_t) channel->tracksInside;
    const auto what = channel->kind == ChannelKind::bus           ? juce::String (about::bus (count))
                      : channel->kind == ChannelKind::plainFolder ? juce::String (about::folder (count))
                                                                  : juce::String (about::track);

    // What its switch shows, in words, where the track doesn't simply play; and that it plays from its frozen file.
    saidState = getMuteSolo (context, track);

    if (saidState.has_value() && *saidState != MuteSolo())
        setAbout (about::withState (what, muteSolo.getStateText()));
    else if (frozen.isTrackFrozen())
        setAbout (about::withState (what, about::frozen));
    else
        setAbout (what);
}

void InspectorTrackPage::showBusButton()
{
    namespace mixing = words::inspector::mixing;

    if (! channel.has_value())
        return;

    const auto isBus = channel->kind == ChannelKind::bus;
    busButton.setToggleState (isBus, juce::dontSendNotification);
    busButton.setEnabled (! (isBus && channel->hasEffects)); // its effects need it to be one
    busButton.setTooltip (! isBus ? mixing::plainFolder : channel->hasEffects ? mixing::busWithEffects : mixing::bus);
}

void InspectorTrackPage::showLanesButton()
{
    namespace lanes = words::inspector::lanes;
    const auto shown = getAutomationLanes (context, track);
    const auto expanded = std::any_of (shown.begin(), shown.end(), [] (const AutomationLane& lane) { return ! lane.collapsed; });
    lanesButton.setButtonText (shown.empty() ? juce::String (lanes::showVolume)
                               : expanded    ? juce::String (lanes::collapse (shown.size()))
                                             : juce::String (lanes::show (shown.size())));
}

void InspectorTrackPage::updateValues()
{
    volumeAttachment.update();
    panAttachment.update();
    volumeValue.update();
    panValue.update();
    outputs.sends.update();
    effects.updateCurves();
    muteSolo.update();

    // Armed or disarmed, which changes nothing of the song: a track given notes since says its input until it is disarmed.
    if (! isMaster && channel.has_value() && isArmed (context, track) != armed)
        refresh();

    // Muted, or silenced by another track's solo, which changes nothing of the song.
    if (! isMaster && channel.has_value() && getMuteSolo (context, track) != saidState)
        showAbout();

    // An effect removed from its menu, before the song's change is told.
    if (std::exchange (laidOutEffects, effects.getPreferredHeight()) != laidOutEffects && onHeightChanged != nullptr)
        onHeightChanged();
}
} // namespace phazite::ui
