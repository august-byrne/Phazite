// SPDX-License-Identifier: AGPL-3.0-or-later
#include "RoutingMenus.h"
#include "model/mixer/MixerModel.h"
#include "model/project/ProjectContext.h"
#include "player/transport/RecordingModel.h"
#include "ui/components/ArmButton.h"
#include "ui/devices/DeviceMenus.h"
#include "ui/devices/SidechainMenus.h"
#include "ui/input/CommandBridge.h"

#include <PhaziteText/ui-mixer.h>

#include <optional>
#include <utility>

namespace phazite::ui
{
namespace words = ::phazite::text::ui::mixer::routingMenus;

namespace
{
    void show (juce::PopupMenu menu, juce::Component& target)
    {
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&target));
    }

    // A choice's name, with why after it where it can't be made: "Lead (its sound goes into Reverb)".
    juce::String describeChoice (const juce::String& name, const juce::String& whyNot)
    {
        return whyNot.isNotEmpty() ? juce::String (words::choices::cant (name, whyNot)) : name;
    }

    // Every channel one could take in, each ticked that comes in: choosing one makes its send there, or takes it away. Whether
    // there is any.
    bool addSources (juce::PopupMenu& menu, ProjectContext& context, TrackID track, const juce::Component& target)
    {
        const auto choices = getSourceChoices (context, track);

        for (const auto& choice : choices)
            menu.addItem (makeTrackItem (target, choice.name, choice.colour, choice.whyNot, choice.connected,
                                         [&context, from = choice.channel, track]
                                         {
                                             for (const auto& send : getSends (context, from))
                                             {
                                                 if (send.to == track)
                                                 {
                                                     removeSend (context, send.id);
                                                     return;
                                                 }
                                             }

                                             addSendTo (context, from, track);
                                         }));

        return ! choices.empty();
    }
} // namespace

juce::PopupMenu makeInputMenu (ProjectContext& context, CommandBridge& commands, TrackID track, juce::Component& target)
{
    juce::PopupMenu menu;
    const auto channel = getChannel (context, track);

    if (! channel.has_value() || channel->kind == ChannelKind::plainFolder)
        return menu;

    menu.addSectionHeader (words::inputMenu::title);

    // A bus has no sound but its tracks' and what others send it.
    if (channel->kind == ChannelKind::bus)
    {
        if (! addSources (menu, context, track, target))
            menu.addItem (words::inputMenu::anotherTrack, false, false, nullptr);

        return menu;
    }

    // Audio and notes don't share a track: an instrument would silence its audio clips, and a track with an instrument or notes
    // records none.
    const auto takesInstrument = takesInstrumentDropped (context, track), takesAudio = canRecordAudio (context, track);
    menu.addSubMenu (
        describeChoice (words::inputMenu::instrument, takesInstrument ? juce::String() : juce::String (words::inputMenu::holdsAudio)),
        makeInstrumentMenu (context, track, target), takesInstrument);

    juce::PopupMenu inputs;
    addInputItems (inputs, context, track);
    menu.addSubMenu (
        describeChoice (words::inputMenu::audioInput, takesAudio ? juce::String() : juce::String (words::inputMenu::holdsNotes)), inputs,
        takesAudio);

    juce::PopupMenu sources;
    const auto hasSources = addSources (sources, context, track, target);
    menu.addSubMenu (words::inputMenu::anotherTrack, sources, hasSources);

    if (const auto instrument = getInstrument (context, track))
    {
        menu.addSeparator();
        menu.addItem (words::inputMenu::showInDevices (instrument->name),
                      [&context, &commands, device = *instrument] { showDevice (context, commands, device); });
        menu.addItem (words::inputMenu::remove (instrument->name),
                      [&context, id = instrument->id] { removeDeviceWithPluginStates (context, id); });
    }

    return menu;
}

void showInputMenu (ProjectContext& context, CommandBridge& commands, TrackID track, juce::Component& target)
{
    if (auto menu = makeInputMenu (context, commands, track, target); menu.getNumItems() > 0)
        show (std::move (menu), target);
}

juce::PopupMenu makeSendMenu (ProjectContext& context, TrackID from, juce::Component& target)
{
    juce::PopupMenu menu;
    const auto channel = getChannel (context, from);

    if (! channel.has_value() || channel->kind == ChannelKind::plainFolder)
        return menu;

    menu.addSectionHeader (words::sendMenu::title);
    menu.addItem (words::sendMenu::newTrack, [&context, from] { addSendToNewTrack (context, from); });
    menu.addSubMenu (words::sendMenu::newTrackWithEffect, makeEffectTrackMenu (context, from, target));

    const auto choices = getSendChoices (context, from);

    if (! choices.empty())
        menu.addSeparator();

    for (const auto& choice : choices)
        menu.addItem (makeTrackItem (target, choice.name, choice.colour, choice.whyNot, choice.connected,
                                     [&context, from, to = choice.channel, connected = choice.connected]
                                     {
                                         if (! connected)
                                             addSendTo (context, from, to);
                                     }));

    return menu;
}

void showSendMenu (ProjectContext& context, TrackID from, juce::Component& target)
{
    if (auto menu = makeSendMenu (context, from, target); menu.getNumItems() > 0)
        show (std::move (menu), target);
}

juce::PopupMenu makeOutputMenu (ProjectContext& context, CommandBridge& commands, TrackID track, juce::Component& target)
{
    juce::PopupMenu menu;
    menu.addSectionHeader (::phazite::text::ui::mixer::shared::whereTheSoundGoes);
    auto tracksShown = false;
    std::optional<OutputChoice> none;

    // The master, the buses, then under a line the tracks it can play through; one whose sound comes back to it greyed, with
    // why.
    for (const auto& choice : getOutputChoices (context, track))
    {
        if (choice.kind == OutputChoice::Kind::none)
        {
            none = choice;
            continue;
        }

        if (choice.kind == OutputChoice::Kind::track && ! std::exchange (tracksShown, true))
        {
            menu.addSeparator();
            menu.addSectionHeader (words::outputMenu::tracks);
        }

        const auto choose = [&context, track, output = choice.channel] { setOutput (context, track, output); };

        if (choice.kind == OutputChoice::Kind::master)
            menu.addItem (choice.name, true, choice.chosen, choose);
        else
            menu.addItem (makeTrackItem (
                target, choice.kind == OutputChoice::Kind::bus ? juce::String (words::outputMenu::bus (choice.name)) : choice.name,
                choice.colour, choice.whyNot, choice.chosen, choose));
    }

    if (! getChannel (context, track).has_value())
        return menu;

    // A folder that is a bus, made of the selected tracks: this one, unless it is one of several selected.
    menu.addSeparator();
    menu.addItem (words::outputMenu::newBusFromSelected,
                  [&context, &commands, track]
                  {
                      auto& selection = context.getSongSelection();

                      if (! selection.isSelected (track))
                          selection.selectOnly (track);

                      commands.invoke ("track.groupIntoFolder");
                  });

    if (none.has_value())
    {
        menu.addSeparator();
        menu.addItem (words::outputMenu::none (none->name), true, none->chosen, [&context, track] { setNoOutput (context, track); });
    }

    return menu;
}

void showOutputMenu (ProjectContext& context, CommandBridge& commands, TrackID track, juce::Component& target)
{
    show (makeOutputMenu (context, commands, track, target), target);
}

juce::String describeNewSend()
{
    return words::sendMenu::tooltip;
}
} // namespace phazite::ui
