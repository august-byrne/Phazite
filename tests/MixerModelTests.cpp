// SPDX-License-Identifier: AGPL-3.0-or-later
// The mixer as the UI reaches it, by IDs and plain values (src/model/mixer/MixerModel.h, src/player/mixer/PlayedLevels.h).
#include "EnginePlayback.h"
#include "HostedDevice.h"
#include "TestClips.h"
#include "TestDeviceValues.h"
#include "TestDevices.h"
#include "TestEngine.h"
#include "TestHelpers.h"
#include "TestPlugin.h"
#include "TestTracks.h"
#include "UiTestHelpers.h"
#include "UndoCheck.h"
#include "devices/synth/Synth.h"
#include "engine/nodes/Channel.h"
#include "engine/nodes/DeviceNode.h"
#include "engine/nodes/Strip.h"
#include "model/arrangement/PlaylistModel.h"
#include "model/arrangement/internal/Tracks.h"
#include "model/automation/AutomationModel.h"
#include "model/base/internal/Schema.h"
#include "model/commands/internal/Undo.h"
#include "model/devices/internal/DrumKit.h"
#include "model/devices/internal/Parameters.h"
#include "model/mixer/ContainerModel.h"
#include "model/mixer/MixerModel.h"
#include "model/mixer/internal/Mixer.h"
#include "model/project/ProjectContext.h"
#include "model/project/internal/Project.h"
#include "model/project/internal/ProjectContext.h"
#include "player/engine/internal/EngineContext.h"
#include "player/mixer/PlayedLevels.h"
#include "player/playback/internal/PlaybackHost.h"
#include "player/playback/internal/PlaybackSession.h"
#include "player/plugins/internal/PluginInstances.h"
#include "player/transport/RecordingModel.h"

#include <algorithm>
#include <functional>
#include <iterator>

namespace
{
// An open project with two tracks, A and B, as the app has it.
struct TwoTracks
{
    TwoTracks()
    {
        const auto tracks = phazite::ensureTracks (*song, 2);
        REQUIRE (tracks.size() == 2);
        a = tracks[0];
        b = tracks[1];
        phazite::setTrackName (*song, a, "A");
        phazite::setTrackName (*song, b, "B");
        setSong (context, song.get());
    }

    ~TwoTracks() { setSong (context, nullptr); }

    phazite::DeviceType find (const char* type) const
    {
        for (const auto& each : phazite::getDeviceTypes (context))
            if (each.identity.identifier == juce::String (type))
                return each;

        FAIL ("no such device");
        return {};
    }

    // What Phazite's engine plays of a device, and of a channel's fader (a track's by its ID, the master's by none), once
    // the song's session has given it the song as it is now; nullptr for what it doesn't play.
    phazite::engine::DeviceNode* findPlayedDevice (phazite::DeviceID device)
    {
        return getUpdatedSession().getPlayer().findDevice ((std::int64_t) device.getRaw());
    }

    phazite::engine::Channel* findPlayedChannel (phazite::TrackID channel)
    {
        auto* strip = getUpdatedSession().getPlayer().findStrip ((std::int64_t) channel.getRaw());
        return strip != nullptr ? &strip->getChannel() : nullptr;
    }

    phazite::Song::Ptr song = phazite::createSong();
    phazite::ProjectContext context { phazite::test::getEngineContext() };
    phazite::TrackID a, b;

private:
    phazite::PlaybackSession& getUpdatedSession()
    {
        auto* session = phazite::getSession (context);
        REQUIRE (session != nullptr);
        session->update();
        return *session;
    }
};

std::vector<juce::String> namesOf (const std::vector<phazite::DeviceSlot>& slots)
{
    std::vector<juce::String> names;

    for (const auto& slot : slots)
        names.push_back (slot.name);

    return names;
}
} // namespace

TEST_CASE ("The mixer's channels are the song's tracks in their order, each with what it is, what comes in and where it goes")
{
    TwoTracks tracks;
    auto& context = tracks.context;
    auto& song = *tracks.song;
    const auto folder = phazite::groupIntoFolder (song, { tracks.b }, nullptr); // a bus, as every new folder is
    REQUIRE (folder.isValid());
    phazite::setTrackName (song, folder, "Drums");
    const auto reverb = phazite::test::addTrackNamed (song, "Reverb");
    REQUIRE (reverb.isValid());
    phazite::moveTracksAfter (song, { reverb }, {}); // first in the playlist, and so in the mixer
    CHECK (phazite::getMixerChannels (context) == std::vector { reverb, tracks.a, folder, tracks.b });

    // A track goes into the bus of the folder it is in, and the bus to the master.
    const auto track = phazite::getChannel (context, tracks.b);
    REQUIRE (track.has_value());
    CHECK (track->name == juce::String ("B"));
    CHECK (track->kind == phazite::ChannelKind::track);
    CHECK (track->output == juce::String ("Drums"));
    CHECK (track->hasOutput);
    const auto rows = phazite::getTrackIDs (song);
    const auto rowOf = [&rows] (phazite::TrackID id)
    { return (int) std::distance (rows.begin(), std::find (rows.begin(), rows.end(), id)); };
    CHECK (track->colour == phazite::getTrackColour (song, tracks.b, rowOf (tracks.b)));
    CHECK (track->outputColour == phazite::getTrackColour (song, folder, rowOf (folder)));
    CHECK (phazite::getFeeders (context, folder).empty()); // its own tracks are in it: they don't come from elsewhere
    CHECK (phazite::getChannel (context, folder)->kind == phazite::ChannelKind::bus);
    CHECK (phazite::getChannel (context, folder)->output.isEmpty());
    CHECK (phazite::feeds (context, tracks.b, folder));
    CHECK_FALSE (phazite::feeds (context, tracks.a, folder));

    // How many tracks a folder holds, those of the folders in it too, but not the folders themselves; none for a track.
    CHECK (phazite::getChannel (context, folder)->tracksInside == 1);
    CHECK (track->tracksInside == 0);
    phazite::TrackID around;

    {
        const phazite::UndoStep step (song, "Around");
        around = phazite::groupIntoFolder (song, { tracks.a, folder }, nullptr);
    }

    CHECK (phazite::getChannel (context, around)->tracksInside == 2);
    phazite::undo (song);
    REQUIRE_FALSE (phazite::getChannel (context, around).has_value());

    // A plain folder only scales its tracks' volumes: it has no sound of its own for them to go into.
    phazite::setMixedAsBus (context, folder, false);
    CHECK (phazite::getChannel (context, folder)->kind == phazite::ChannelKind::plainFolder);
    CHECK_FALSE (phazite::getChannel (context, folder)->hasOutput);
    CHECK (phazite::getChannel (context, tracks.b)->output.isEmpty());
    CHECK_FALSE (phazite::feeds (context, tracks.b, folder));
    CHECK_FALSE (phazite::getPan (context, folder).isValid());
    CHECK (phazite::getVolume (context, folder).isValid()); // its VCA

    // What comes into a channel, by a send and by an output; one that plays nothing of its own says so.
    CHECK (phazite::getChannel (context, reverb)->kind == phazite::ChannelKind::track);
    CHECK_FALSE (phazite::takesInOnly (context, reverb)); // nothing comes in yet: an empty track
    CHECK (phazite::getFeeders (context, reverb).empty());
    phazite::addSendTo (context, tracks.a, reverb);
    phazite::setOutput (context, tracks.b, reverb);
    const auto send = phazite::getSends (context, tracks.a).front().id;
    CHECK (phazite::getFeeders (context, reverb)
           == std::vector { phazite::Feeder { tracks.a, "A", send }, phazite::Feeder { tracks.b, "B", {} } });
    CHECK (phazite::takesInOnly (context, reverb));

    // Where it can go and whom it can take in, each in its own colour, as the menus show them.
    for (const auto& choice : phazite::getOutputChoices (context, reverb))
        CHECK (choice.colour
               == (choice.channel.isValid() ? phazite::getTrackColour (song, choice.channel, rowOf (choice.channel))
                                            : phazite::TrackColourKey {}));

    for (const auto& choice : phazite::getSourceChoices (context, reverb))
        CHECK (choice.colour == phazite::getTrackColour (song, choice.channel, rowOf (choice.channel)));

    CHECK (phazite::feeds (context, tracks.a, reverb));

    // It takes an instrument as any track does, and is then a track that others play through.
    CHECK (phazite::canHoldInstrument (context, reverb));
    CHECK_FALSE (phazite::canHoldInstrument (context, folder));
    phazite::chooseInstrument (context, reverb, tracks.find ("phaziteSynth"));
    CHECK_FALSE (phazite::takesInOnly (context, reverb));
}

TEST_CASE ("A drum pad's own track only takes in others, as its sampler's track plays the pad into it, until it holds a clip")
{
    TwoTracks tracks;
    auto& context = tracks.context;
    auto& song = *tracks.song;
    phazite::chooseInstrument (context, tracks.a, tracks.find ("phaziteDrums"));
    const auto pad = phazite::givePadItsOwnTrack (song, phazite::getInstrument (song, tracks.a), 36);
    REQUIRE (pad.isValid());
    CHECK (phazite::takesInOnly (context, pad));
    CHECK (phazite::getTrackRow (context, pad)->takesInOnly);
    CHECK_FALSE (phazite::takesInOnly (context, tracks.a));

    const auto range = phazite::BeatRange { phazite::BeatPosition(), phazite::BeatPosition::fromBeats (4.0) };
    REQUIRE (phazite::insertMidiClip (song, pad, range, nullptr).isValid());
    CHECK_FALSE (phazite::takesInOnly (context, pad));
}

TEST_CASE ("What a track plays of its own makes it no longer one that only takes in others: a clip, an instrument, an input")
{
    TwoTracks tracks;
    auto& context = tracks.context;
    auto& song = *tracks.song;
    const auto reverb = phazite::test::addTrackNamed (song, "Reverb");
    CHECK_FALSE (phazite::takesInOnly (song, reverb));
    phazite::addSendTo (context, tracks.a, reverb);
    REQUIRE (phazite::takesInOnly (song, reverb));

    SUBCASE ("A clip, until it goes")
    {
        const auto range = phazite::BeatRange { phazite::BeatPosition(), phazite::BeatPosition::fromBeats (4.0) };

        {
            const phazite::UndoStep step (song, "Add Clip");
            REQUIRE (phazite::insertMidiClip (song, reverb, range, nullptr).isValid());
        }

        CHECK_FALSE (phazite::takesInOnly (song, reverb));
        phazite::undo (song);
        CHECK (phazite::takesInOnly (song, reverb));
    }

    SUBCASE ("An instrument")
    {
        phazite::chooseInstrument (context, reverb, tracks.find ("phaziteSynth"));
        CHECK_FALSE (phazite::takesInOnly (song, reverb));
    }

    SUBCASE ("An audio input")
    {
        phazite::setTrackInput (context, reverb, "1");
        CHECK_FALSE (phazite::takesInOnly (song, reverb));
    }

    SUBCASE ("The send taken away, it is an empty track")
    {
        phazite::removeSend (context, phazite::getSends (context, tracks.a).front().id);
        CHECK_FALSE (phazite::takesInOnly (song, reverb));
    }
}

TEST_CASE ("A channel, a device's slot and a send read twice of an unchanged song are equal, and differ in each field")
{
    TwoTracks tracks;
    auto& context = tracks.context;
    auto& song = *tracks.song;
    const auto reverb = phazite::test::addTrackNamed (song, "Reverb");
    REQUIRE (reverb.isValid());
    phazite::addEffect (context, tracks.a, tracks.find ("phaziteCompressor"));
    const auto effects = phazite::getEffects (context, tracks.a);
    REQUIRE (effects.size() == 1);
    const auto compressor = effects.front().id;
    phazite::setSidechainSource (context, compressor, tracks.b);

    const auto channel = phazite::getChannel (context, tracks.a);
    const auto slot = phazite::getEffects (context, tracks.a).front();
    const auto choices = phazite::getSendChoices (context, tracks.a);
    REQUIRE (channel.has_value());
    REQUIRE (slot.sidechain.track == tracks.b);
    REQUIRE (choices.size() == 2);

    // Read again: the same.
    CHECK (phazite::getChannel (context, tracks.a) == channel);
    CHECK (phazite::getEffects (context, tracks.a).front() == slot);
    CHECK (phazite::getSendChoices (context, tracks.a) == choices);

    // Each field changed: another record.
    const auto differs = [] (auto record, const auto& change)
    {
        const auto before = record;
        change (record);
        return record != before;
    };

    using Channel = phazite::Channel;
    CHECK (differs (*channel, [] (Channel& c) { c.id = phazite::TrackID::fromRaw (c.id.getRaw() + 1); }));
    CHECK (differs (*channel, [] (Channel& c) { c.name = "Other"; }));
    CHECK (differs (*channel,
                    [] (Channel& c)
                    {
                        c.colour = c.colour == phazite::TrackColourKey::vermilion ? phazite::TrackColourKey::blue
                                                                                  : phazite::TrackColourKey::vermilion;
                    }));
    CHECK (differs (*channel, [] (Channel& c) { c.kind = phazite::ChannelKind::bus; }));
    CHECK (differs (*channel, [] (Channel& c) { c.hasEffects = ! c.hasEffects; }));
    CHECK (differs (*channel, [] (Channel& c) { c.needsInstrument = ! c.needsInstrument; }));
    CHECK (differs (*channel, [] (Channel& c) { c.hasOutput = ! c.hasOutput; }));
    CHECK (differs (*channel, [] (Channel& c) { c.output = "Drums"; }));
    CHECK (differs (*channel,
                    [] (Channel& c)
                    {
                        c.outputColour = c.outputColour == phazite::TrackColourKey::vermilion ? phazite::TrackColourKey::blue
                                                                                              : phazite::TrackColourKey::vermilion;
                    }));

    CHECK (differs (*channel, [] (Channel& c) { ++c.tracksInside; }));

    using Slot = phazite::DeviceSlot;
    CHECK (differs (slot, [] (Slot& s) { s.id = phazite::DeviceID::fromRaw (s.id.getRaw() + 1); }));
    CHECK (differs (slot, [] (Slot& s) { s.name = "Other"; }));
    CHECK (differs (slot, [] (Slot& s) { s.isOn = ! s.isOn; }));
    CHECK (differs (slot, [] (Slot& s) { s.hasMix = ! s.hasMix; }));
    CHECK (differs (slot, [] (Slot& s) { s.latencySeconds += 0.001; }));
    CHECK (differs (slot, [] (Slot& s) { s.isContainer = ! s.isContainer; }));
    CHECK (differs (slot, [] (Slot& s) { s.isInstrument = ! s.isInstrument; }));
    CHECK (differs (slot, [] (Slot& s) { s.opensWindow = ! s.opensWindow; }));
    CHECK (differs (slot, [] (Slot& s) { s.popsOut = ! s.popsOut; }));
    CHECK (differs (slot, [] (Slot& s) { s.windowOpen = ! s.windowOpen; }));
    CHECK (differs (slot, [] (Slot& s) { s.frozen = ! s.frozen; }));
    CHECK (differs (slot, [] (Slot& s) { s.crashed = ! s.crashed; }));
    CHECK (differs (slot, [] (Slot& s) { s.didntLoad = ! s.didntLoad; }));
    CHECK (differs (slot, [] (Slot& s) { s.whyNotLoaded = "Took too long"; }));
    CHECK (differs (slot, [] (Slot& s) { s.loading = ! s.loading; }));
    CHECK (differs (slot, [] (Slot& s) { s.hasSidechain = ! s.hasSidechain; }));
    CHECK (differs (slot, [] (Slot& s) { s.sidechain.track = {}; }));
    CHECK (differs (slot, [] (Slot& s) { s.sidechain.name = "Other"; }));
    CHECK (differs (slot,
                    [] (Slot& s)
                    {
                        s.sidechain.colour = s.sidechain.colour == phazite::TrackColourKey::vermilion ? phazite::TrackColourKey::blue
                                                                                                      : phazite::TrackColourKey::vermilion;
                    }));
    CHECK (differs (slot, [] (Slot& s) { s.sidechain.whyNot = "A loop"; }));

    using Choice = phazite::ConnectionChoice;
    CHECK (differs (choices.front(), [] (Choice& c) { c.channel = {}; }));
    CHECK (differs (choices.front(), [] (Choice& c) { c.name = "Other"; }));
    CHECK (differs (choices.front(), [] (Choice& c) { c.connected = ! c.connected; }));
    CHECK (differs (choices.front(), [] (Choice& c) { c.whyNot = "A loop"; }));

    using Send = phazite::Send;
    const Send send { phazite::DeviceID::fromRaw (1), reverb, "Reverb", {}, false };
    CHECK (differs (send, [] (Send& s) { s.id = phazite::DeviceID::fromRaw (2); }));
    CHECK (differs (send, [] (Send& s) { s.to = {}; }));
    CHECK (differs (send, [] (Send& s) { s.name = "Hall"; }));
    CHECK (differs (send, [] (Send& s) { s.preFader = ! s.preFader; }));

    using MuteSolo = phazite::MuteSolo;
    const auto muteSolo = phazite::getMuteSolo (context, tracks.a);
    REQUIRE (muteSolo.has_value());
    CHECK (phazite::getMuteSolo (context, tracks.a) == muteSolo);
    CHECK (differs (*muteSolo, [] (MuteSolo& m) { m.muted = ! m.muted; }));
    CHECK (differs (*muteSolo, [] (MuteSolo& m) { m.soloed = ! m.soloed; }));
    CHECK (differs (*muteSolo, [] (MuteSolo& m) { m.silencedBySolo = ! m.silencedBySolo; }));

    // And as the song changes: the track renamed, the effect switched off, the send made.
    phazite::renameTrack (song, tracks.a, "Lead");
    CHECK (phazite::getChannel (context, tracks.a) != channel);
    phazite::setDeviceOn (context, compressor, false);
    CHECK (phazite::getEffects (context, tracks.a).front() != slot);
    phazite::addSendTo (context, tracks.a, reverb);
    CHECK (phazite::getSendChoices (context, tracks.a) != choices);
}

TEST_CASE ("Mute and solo by ID, and the channel the inspector shows")
{
    TwoTracks tracks;
    auto& context = tracks.context;
    auto& song = *tracks.song;

    phazite::toggleMute (context, tracks.a);
    CHECK (phazite::isTrackMuted (song, tracks.a, false));
    CHECK (phazite::getMuteSolo (context, tracks.a)->muted);
    phazite::toggleMute (context, tracks.a);
    CHECK_FALSE (phazite::getMuteSolo (context, tracks.a)->muted);

    // A track that others' solos keep quiet.
    phazite::toggleSolo (context, tracks.b);
    CHECK (phazite::getMuteSolo (context, tracks.a)->silencedBySolo);
    CHECK (phazite::getMuteSolo (context, tracks.b)->soloed);

    phazite::toggleSoloAlone (context, tracks.a);
    CHECK (phazite::isTrackSoloed (song, tracks.a));
    CHECK_FALSE (phazite::isTrackSoloed (song, tracks.b));

    // The selected track; with none, the first.
    CHECK (phazite::getInspectedChannel (context) == tracks.a);
    context.getSongSelection().selectOnly (tracks.b);
    CHECK (phazite::getInspectedChannel (context) == tracks.b);
    context.getSongSelection().clear();
}

TEST_CASE ("The lower panel shows one track: the one the selection names, the one the clip editor moved to, or the one it kept")
{
    // The owner, 2026-12-17: the clip editor's track and the Devices view's channel are always the same one. What it is read
    // from is written as the selection changes and as the clip editor moves, never as it is read.
    TwoTracks tracks;
    auto& context = tracks.context;
    auto& song = *tracks.song;
    auto& selection = context.getSongSelection();
    const auto a = tracks.a, b = tracks.b;
    const auto midiA = phazite::test::addMidiClip (song, a, { phazite::test::at (0.0), phazite::test::at (4.0) });
    const auto midiB = phazite::test::addMidiClip (song, b, { phazite::test::at (4.0), phazite::test::at (8.0) });
    const auto effectB = phazite::addDeviceTo (song, b, tracks.find ("phaziteReverb"), nullptr);
    const auto masterEffect = phazite::addDeviceTo (song, {}, tracks.find ("phaziteLimiter"), nullptr);
    REQUIRE (effectB.isValid());
    REQUIRE (masterEffect.isValid());
    const auto shown = [&context] { return phazite::getShownChannel (context); };

    // Nothing chosen yet: the inspected channel, the first track, for want of one.
    selection.clear();
    CHECK_FALSE (phazite::getChosenChannel (context).has_value());
    CHECK (shown() == std::optional (a));

    // A device's channel, the master's too; a selected track, whatever it is; with clips, the clip editor's: the first MIDI
    // clip's, in the playlist's order, though another was selected first.
    selection.selectOnly (effectB);
    CHECK (shown() == std::optional (b));
    selection.selectOnly (masterEffect);
    CHECK (shown() == std::optional (phazite::TrackID()));
    selection.selectOnly (b);
    CHECK (shown() == std::optional (b));
    selection.selectOnly (midiB);
    selection.add (midiA);
    CHECK (shown() == std::optional (a));
    CHECK (phazite::getChosenChannel (context) == std::optional (a));

    // Reading it writes nothing.
    const auto writes = getLowerPanelChoice (context).writes;
    CHECK (shown() == shown());
    CHECK (getLowerPanelChoice (context).writes == writes);

    // A clip it names moved to another track: that track, though the selection didn't change.
    {
        const phazite::UndoStep step (song, "Move Clip");
        phazite::moveClip (context, midiA, phazite::test::at (12.0), b);
    }

    CHECK (shown() == std::optional (b));
    phazite::undo (song);
    CHECK (shown() == std::optional (a));

    // The clip editor's clip, which new notes go into, where it is one of the clips selected: its track.
    struct Heard : public juce::ChangeListener
    {
        int count = 0;
        void changeListenerCallback (juce::ChangeBroadcaster*) override { ++count; }
    } heard;

    selection.addChangeListener (&heard);
    phazite::test::dispatchPendingMessages();
    heard.count = 0;
    phazite::followClipEditor (context, midiB);
    CHECK (shown() == std::optional (b));
    phazite::test::dispatchPendingMessages();
    CHECK (heard.count == 1); // what shows it read again
    phazite::followClipEditor (context, midiB);
    phazite::test::dispatchPendingMessages();
    CHECK (heard.count == 1); // the one shown already: nothing to tell

    // Notes, and nothing: the one chosen stays, the clip editor's.
    const auto noteB = phazite::test::addMidiNote (song, midiB, 60, phazite::test::at (0.0), phazite::BeatDuration::fromBeats (1.0));
    selection.setNoteClips ({ midiA, midiB });
    selection.selectNotes ({ noteB });
    CHECK (shown() == std::optional (b));
    selection.clear();
    CHECK (shown() == std::optional (b));

    // A channel the selection named and took back before anything read it is the one chosen: it is kept as the selection
    // changes, not as a view reads it.
    selection.selectOnly (a);
    selection.clear();
    CHECK (shown() == std::optional (a));

    // The clip editor moved to another track on its own while nothing is selected: that one, until the selection names
    // another; and nothing for what is no clip.
    phazite::followClipEditor (context, midiB);
    CHECK (shown() == std::optional (b));
    phazite::test::dispatchPendingMessages();
    CHECK (heard.count == 2);
    phazite::followClipEditor (context, phazite::ClipID());
    CHECK (shown() == std::optional (b));
    selection.removeChangeListener (&heard);

    // A device or a track selected chooses it over the clip editor, which moves nothing then.
    selection.selectOnly (masterEffect);
    phazite::followClipEditor (context, midiA);
    CHECK (shown() == std::optional (phazite::TrackID()));
    selection.selectOnly (a);
    CHECK (shown() == std::optional (a));

    // A track added and selected, its adding undone: one that is there (the inspected channel, for want of one); redone: it
    // again, still selected.
    const auto c = phazite::addTrackAtEnd (context, false);
    REQUIRE (selection.getTracks() == std::vector { c });
    CHECK (shown() == std::optional (c));
    phazite::undo (song);
    REQUIRE_FALSE (phazite::getTrackRow (context, c).has_value());
    CHECK (shown() == std::optional (a));
    phazite::redo (song);
    REQUIRE (phazite::getTrackRow (context, c).has_value());
    CHECK (shown() == std::optional (c));

    // Another project: nothing chosen.
    selection.selectOnly (b);
    CHECK (shown() == std::optional (b));
    setSong (context, nullptr);
    CHECK_FALSE (shown().has_value());
    setSong (context, tracks.song.get());
    CHECK_FALSE (phazite::getChosenChannel (context).has_value());
}

TEST_CASE ("A channel's devices by ID: its instrument, its effects in their order, switched, moved and removed")
{
    TwoTracks tracks;
    auto& context = tracks.context;
    const auto a = tracks.a;

    CHECK_FALSE (phazite::getInstrument (context, a).has_value());
    phazite::chooseInstrument (context, a, tracks.find ("phaziteSynth"));
    phazite::addEffect (context, a, tracks.find ("phaziteEq"));
    phazite::addEffect (context, a, tracks.find ("phaziteCompressor"));
    phazite::addEffect (context, {}, tracks.find ("phaziteLimiter")); // the master's

    const auto instrument = phazite::getInstrument (context, a);
    REQUIRE (instrument.has_value());
    CHECK (instrument->name == juce::String ("Synth"));
    CHECK_FALSE (instrument->hasMix);
    CHECK (namesOf (phazite::getEffects (context, a)) == std::vector<juce::String> { "EQ", "Compressor" });
    CHECK (namesOf (phazite::getEffects (context, {})).back() == juce::String ("Limiter"));

    // Each effect has a mix; Phazite's own devices have no key controls, which only a plug-in's card shows.
    const auto eq = phazite::getEffects (context, a).front();
    CHECK (eq.hasMix);
    CHECK (eq.isOn);
    CHECK (phazite::getMix (context, eq.id).isValid());
    CHECK (phazite::getKeyControls (context, eq.id, 2).empty());

    // Each change checked by its Undo and Redo, and by the plans a player compiles from what it changed (UndoCheck.h).
    phazite::test::UndoCheck undo (context);
    undo.check ("a device switched off", [&] { phazite::setDeviceOn (context, eq.id, false); });
    CHECK_FALSE (phazite::getEffects (context, a).front().isOn);

    undo.check ("a device moved", [&] { phazite::moveEffect (context, eq.id, 1); });
    CHECK (namesOf (phazite::getEffects (context, a)) == std::vector<juce::String> { "Compressor", "EQ" });
    phazite::moveEffect (context, eq.id, 1); // already last
    CHECK (namesOf (phazite::getEffects (context, a)) == std::vector<juce::String> { "Compressor", "EQ" });
    phazite::moveEffect (context, eq.id, -1);
    CHECK (namesOf (phazite::getEffects (context, a)) == std::vector<juce::String> { "EQ", "Compressor" });
    CHECK (phazite::getInstrument (context, a)->id == instrument->id); // effects move after the instrument only

    undo.check ("a device removed", [&] { phazite::removeDevice (context, eq.id); });
    CHECK (namesOf (phazite::getEffects (context, a)) == std::vector<juce::String> { "Compressor" });
    CHECK_FALSE (phazite::getMix (context, eq.id).isValid()); // a device that is gone

    // An instrument dropped on a track that has one replaces it; dropped on the master, an effect goes there.
    CHECK (phazite::addDeviceTo (context, a, tracks.find ("phaziteDrums")));
    CHECK (phazite::getInstrument (context, a)->name == juce::String ("Drum Sampler"));
    CHECK (phazite::addDeviceTo (context, {}, tracks.find ("phaziteReverb")));
    CHECK (namesOf (phazite::getEffects (context, {})).back() == juce::String ("Reverb"));
}

TEST_CASE ("A channel's devices are the song's, in order and on or off, which what plays follows, undo and redo too")
{
    namespace schema = phazite::schema;
    TwoTracks tracks;
    auto& context = tracks.context;
    auto& song = *tracks.song;
    const auto a = tracks.a;
    phazite::chooseInstrument (context, a, tracks.find ("phaziteSynth"));
    phazite::addEffect (context, a, tracks.find ("phaziteEq"));
    phazite::addEffect (context, a, tracks.find ("phaziteCompressor"));
    phazite::addEffect (context, {}, tracks.find ("phaziteLimiter"));

    // The song's: a track holds its devices in order, the instrument first, by their IDs and types; the master its own.
    const auto typesIn = [&song] (phazite::TrackID channel)
    {
        juce::StringArray types;

        for (const auto& device : phazite::getDevices (song, channel))
            types.add (phazite::test::copyDevice (song, device)[schema::deviceType].toString());

        return types.joinIntoString (" ");
    };

    CHECK (typesIn (a) == "phaziteSynth phaziteEq phaziteCompressor");
    CHECK (typesIn ({}) == "phaziteLimiter");
    const auto effects = phazite::getEffects (context, a);
    REQUIRE (effects.size() == 2);
    CHECK (phazite::getDevices (song, a)[1] == effects[0].id);

    // What plays each device: on or off as the song has it, and none for a device the song hasn't any more.
    const auto isPlayedOn = [&tracks] (phazite::DeviceID device)
    {
        auto* node = tracks.findPlayedDevice (device);
        REQUIRE (node != nullptr);
        return node->isOn();
    };

    // Switched off, moved and removed in the song, which what plays follows; undo and redo put both back.
    const auto eq = effects[0].id, compressor = effects[1].id;
    CHECK (isPlayedOn (eq));
    phazite::setDeviceOn (context, eq, false);
    CHECK ((bool) phazite::test::copyDevice (song, eq)[schema::deviceOff]);
    CHECK_FALSE (isPlayedOn (eq));
    phazite::moveEffect (context, eq, 1);
    CHECK (typesIn (a) == "phaziteSynth phaziteCompressor phaziteEq");
    phazite::removeDevice (context, compressor);
    CHECK (typesIn (a) == "phaziteSynth phaziteEq");
    CHECK (tracks.findPlayedDevice (compressor) == nullptr);

    phazite::undo (song);
    CHECK (typesIn (a) == "phaziteSynth phaziteCompressor phaziteEq");
    CHECK (isPlayedOn (compressor));
    phazite::undo (song);
    phazite::undo (song);
    CHECK (typesIn (a) == "phaziteSynth phaziteEq phaziteCompressor");
    CHECK_FALSE (phazite::test::copyDevice (song, eq).hasProperty (schema::deviceOff));
    CHECK (isPlayedOn (eq));
    phazite::redo (song);
    CHECK ((bool) phazite::test::copyDevice (song, eq)[schema::deviceOff]);
    CHECK_FALSE (isPlayedOn (eq));
}

TEST_CASE ("A channel's CPU meter shows the share of each block's time its devices take as Phazite's engine plays them")
{
    using phazite::test::TestBusy;
    TwoTracks tracks;
    auto& context = tracks.context;

    // Two devices that each take a fifth of the time, one of them in a container: two fifths of A's, once it has played a
    // while, nothing of B's, which has none, and nothing before anything plays.
    const auto first = phazite::test::addTestDevice (*tracks.song, tracks.a, TestBusy::typeID);
    const auto second = phazite::test::addTestDevice (*tracks.song, tracks.a, TestBusy::typeID);
    REQUIRE (phazite::groupIntoContainer (context, { second }).isValid());
    CHECK (phazite::getCpuLoad (context, tracks.a) == 0.0f);

    // By a clock that moves only as the devices move it, each block of each device takes a fifth of the block's time exactly,
    // and the engine's own work none: the meter shows the devices' time alone, however busy the machine is, and a device
    // counted twice (a container's time with that of the devices in it) would show three fifths. (The meter's average
    // reaches all but a few thousandths of it in a second and a half: DeviceNode.h.)
    const phazite::test::HeldClock clock;
    phazite::test::EnginePlayback playback;
    playback.play (1.5);
    CHECK (phazite::getCpuLoad (context, tracks.a) == doctest::Approx (2.0 * TestBusy::share).epsilon (0.01));
    CHECK (phazite::getCpuLoad (context, tracks.b) == 0.0f);

    // The heaviest channels, the most first, without those that take nothing; the master's among them.
    phazite::test::addTestDevice (*tracks.song, phazite::getMasterID (*tracks.song), TestBusy::typeID);
    playback.play (1.5);
    const auto heaviest = phazite::getHeaviestChannels (context, 3);
    REQUIRE (heaviest.size() == 2);
    CHECK (heaviest[0].name == phazite::getTrackName (*tracks.song, tracks.a));
    CHECK (heaviest[0].load == doctest::Approx (2.0 * TestBusy::share).epsilon (0.01));
    CHECK (heaviest[1].name == juce::String ("Master"));
    CHECK (phazite::getHeaviestChannels (context, 1).size() == 1);

    // Switched off, a device takes none, and its share falls away as the engine plays on.
    phazite::setDeviceOn (context, first, false);
    playback.play (2.0);
    CHECK (phazite::getCpuLoad (context, tracks.a) == doctest::Approx (TestBusy::share).epsilon (0.01));
}

TEST_CASE ("The values set by hand of Phazite's own devices are the song's, which what plays takes in, undo and redo too")
{
    namespace schema = phazite::schema;
    TwoTracks tracks;
    auto& context = tracks.context;
    auto& song = *tracks.song;
    phazite::chooseInstrument (context, tracks.a, tracks.find ("phaziteSynth"));
    const auto synth = phazite::getInstrument (context, tracks.a)->id;
    auto cutoff = phazite::getParameter (context, phazite::ParameterRef { synth, "cutoff" });
    REQUIRE (cutoff.exists());
    const auto index = phazite::devices::findParameter (phazite::devices::Synth::info, "cutoff");
    REQUIRE (index >= 0);

    // A value set by hand goes into the song, and what plays the device plays it; an undo takes both back.
    const auto values = [&song, synth] { return phazite::test::copyDevice (song, synth).getChildWithName (schema::VALUES); };
    const auto played = [&tracks, synth, index]
    {
        auto* device = tracks.findPlayedDevice (synth);
        REQUIRE (device != nullptr);
        return device->getValue (index);
    };

    const auto before = played();
    phazite::test::UndoCheck undo (song);
    undo.check ("a value set by hand", [&] { cutoff.setValue (2000.0f); });
    CHECK ((float) values()[juce::Identifier ("cutoff")] == doctest::Approx (2000.0f));
    CHECK (played() == doctest::Approx (2000.0f));
    phazite::undo (song);
    CHECK_FALSE (values().hasProperty ("cutoff"));
    CHECK (played() == doctest::Approx (before));
    phazite::redo (song);
    CHECK (played() == doctest::Approx (2000.0f));
}

TEST_CASE ("A plug-in is the song's: which it is, its mix, and its settings as the project stores them, which an undo makes it from")
{
    namespace schema = phazite::schema;
    using phazite::test::TestPlugin;
    TestPlugin testPlugin;
    TwoTracks tracks;
    auto& context = tracks.context;
    auto& song = *tracks.song;
    phazite::addEffect (context, tracks.a, tracks.find ("PhaziteTestEffect"));
    const auto effects = phazite::getEffects (context, tracks.a);
    REQUIRE (effects.size() == 1);
    const auto id = effects[0].id;
    const auto element = [&song, id] { return phazite::test::copyDevice (song, id); };

    // (It loads in the background, as a plug-in added does: waited for, until what plays the song plays it.)
    REQUIRE (phazite::test::dispatchMessagesUntil (
        [&tracks, &song, id]
        {
            auto* device = tracks.findPlayedDevice (id);
            return phazite::getPluginStatus (song, id) == phazite::PluginInstances::Status::playing && device != nullptr
                   && phazite::devices::findParameter (device->getDeviceInfo(), phazite::devices::mixParameterID) >= 0;
        }));

    // Which plug-in it is, as scanning found it.
    CHECK (element()[schema::deviceType].toString() == "plugin");
    CHECK (element()[schema::pluginFormat].toString() == "Test");
    CHECK (element()[schema::pluginName].toString() == "Test Effect");
    CHECK (element()[schema::pluginMaker].toString() == "Phazite Tests");
    CHECK (element()[schema::pluginIdentifier].toString() == "PhaziteTestEffect");
    CHECK ((int) element()[schema::pluginUid] == TestPlugin::getDescription().uniqueId);

    // Its mix is the song's, which what plays it plays; an undo takes it back.
    const auto playedMix = [&tracks, id]
    {
        auto* device = tracks.findPlayedDevice (id);
        REQUIRE (device != nullptr);
        const auto mix = phazite::devices::findParameter (device->getDeviceInfo(), phazite::devices::mixParameterID);
        REQUIRE (mix >= 0);
        return device->getValue (mix);
    };

    auto mix = phazite::getMix (context, id);
    mix.setValue (0.25f);
    CHECK ((float) element()[schema::deviceMix] == doctest::Approx (0.25f));
    CHECK (playedMix() == doctest::Approx (0.25f));
    phazite::undo (song);
    CHECK_FALSE (element().hasProperty (schema::deviceMix));
    CHECK (playedMix() == doctest::Approx (1.0f));
    phazite::redo (song);

    // Its settings, as its window sets them, go into the song as the project stores them.
    TestPlugin::setGain (song, id, 0.3f);
    song.storeDeviceStates();
    const auto stored = element()[schema::pluginState].toString();
    CHECK (stored.isNotEmpty());

    // Taken away, it keeps in the song what it held then and plays no more; an undo makes it again from the song, with
    // those settings and its mix.
    TestPlugin::setGain (song, id, 0.6f);
    phazite::removeDevice (context, id);
    CHECK (tracks.findPlayedDevice (id) == nullptr);
    phazite::undo (song);
    CHECK (element()[schema::pluginState].toString() != stored); // what it held as it went
    CHECK (TestPlugin::getGain (song, id) == doctest::Approx (0.6f));
    CHECK (playedMix() == doctest::Approx (0.25f));
}

TEST_CASE ("A channel's volume and pan are the song's, which its fader plays; the master's starts at -3 dB")
{
    namespace schema = phazite::schema;
    TwoTracks tracks;
    auto& context = tracks.context;
    auto& song = *tracks.song;
    const auto a = tracks.a;
    const auto track = [&song, a] { return phazite::test::copyTrack (song, a); };
    const auto master = [&song] { return phazite::test::copyTrack (song, phazite::getMasterID (song)); };
    const auto played = [&tracks] (phazite::TrackID channel)
    {
        auto* fader = tracks.findPlayedChannel (channel);
        REQUIRE (fader != nullptr);
        return std::pair { fader->getVolume(), fader->getPan() };
    };

    // Nothing in the song for a new track's 0 dB at the centre, nor for a new song's master at -3 dB, which it plays.
    CHECK_FALSE (track().hasProperty (schema::channelVolume));
    CHECK_FALSE (track().hasProperty (schema::channelPan));
    CHECK_FALSE (master().hasProperty (schema::channelVolume));
    CHECK (phazite::getChannelVolume (song, {}) == doctest::Approx (-3.0f));
    CHECK (phazite::faderPositionToDecibels (phazite::getMasterVolume (context).getValue()) == doctest::Approx (-3.0f).epsilon (0.01));
    CHECK (played ({}).first == doctest::Approx (-3.0f));
    CHECK (std::abs (played (a).first) < 0.01f);

    // Set by the faders' handles, as the strips set them: the song's, which its faders play; each an undo step.
    phazite::getVolume (context, a).setValue (phazite::decibelsToFaderPosition (-6.0f));
    phazite::getPan (context, a).setValue (-0.5f);
    phazite::getMasterVolume (context).setValue (phazite::decibelsToFaderPosition (0.0f));
    CHECK ((double) track()[schema::channelVolume] == doctest::Approx (-6.0));
    CHECK ((double) track()[schema::channelPan] == doctest::Approx (-0.5));
    CHECK (std::abs ((double) master()[schema::channelVolume]) < 1.0e-4);
    CHECK (played (a).first == doctest::Approx (-6.0f).epsilon (0.01));
    CHECK (played (a).second == doctest::Approx (-0.5f));
    CHECK (std::abs (played ({}).first) < 0.01f);

    phazite::undo (song);
    phazite::undo (song);
    phazite::undo (song);
    CHECK_FALSE (track().hasProperty (schema::channelVolume));
    CHECK_FALSE (master().hasProperty (schema::channelVolume));
    CHECK (std::abs (played (a).first) < 0.01f);
    CHECK (played ({}).first == doctest::Approx (-3.0f));
    phazite::redo (song);
    CHECK (played (a).first == doctest::Approx (-6.0f).epsilon (0.01));
}

TEST_CASE ("A send is the song's, to a channel by its track, with its level and its place before or after the fader")
{
    namespace schema = phazite::schema;
    TwoTracks tracks;
    auto& context = tracks.context;
    auto& song = *tracks.song;
    const auto a = tracks.a;
    const auto reverb = phazite::addSendToNewTrackWith (context, a, tracks.find ("phaziteReverb"));
    const auto sends = phazite::getSends (context, a);

    // The send as the song writes it: the SEND of the track's element in the song whole (as a save takes it).
    const auto written = [&song, a]
    {
        juce::ValueTree found;
        const std::function<void (const juce::ValueTree&)> visit = [&] (const juce::ValueTree& parent)
        {
            for (const auto& child : parent)
            {
                if (child.hasType (schema::TRACK) && phazite::readID (child[schema::trackID]) == a.getRaw())
                    found = child.getChildWithName (schema::SEND);
                else if (child.hasType (schema::TRACKS) || child.hasType (schema::TRACK))
                    visit (child);
            }
        };

        visit (phazite::test::copyWholeSong (song));
        return found;
    };

    // The song's: to the reverb's track, at -6 dB, after the fader.
    REQUIRE (sends.size() == 1);
    const auto value = phazite::getSendValue (song, sends[0].id);
    REQUIRE (value.has_value());
    CHECK (value->from == a);
    CHECK (value->to == reverb);
    CHECK (value->level == doctest::Approx (-6.0f));
    CHECK_FALSE (value->preFader);
    REQUIRE (written().isValid());
    CHECK ((juce::int64) written()[schema::sendID] == (juce::int64) sends[0].id.getRaw());
    CHECK ((juce::int64) written()[schema::sendTo] == (juce::int64) reverb.getRaw());
    CHECK ((double) written()[schema::sendLevel] == doctest::Approx (-6.0));
    CHECK_FALSE (written().hasProperty (schema::sendPreFader));
    CHECK (phazite::getSendTarget (song, sends[0].id) == reverb);
    CHECK (phazite::getSendTrack (song, sends[0].id) == a);
    CHECK (sends[0].to == reverb);
    CHECK (sends[0].name == juce::String ("Reverb"));

    // Its level and its place before the fader are the song's; an undo takes the place back.
    phazite::getSendLevel (context, sends[0].id).setValue (phazite::decibelsToFaderPosition (-12.0f));
    CHECK ((double) written()[schema::sendLevel] == doctest::Approx (-12.0));
    CHECK (phazite::getSendLevel (song, sends[0].id) == doctest::Approx (-12.0f).epsilon (0.01));
    CHECK_FALSE (phazite::isPreFader (song, sends[0].id));
    phazite::setPreFader (context, sends[0].id, true);
    CHECK ((bool) written()[schema::sendPreFader]);
    CHECK (phazite::isPreFader (song, sends[0].id));
    phazite::undo (song);
    CHECK_FALSE (written().hasProperty (schema::sendPreFader));
    CHECK_FALSE (phazite::isPreFader (song, sends[0].id));

    // Removed, the song's goes.
    phazite::removeSend (context, phazite::getSends (context, a)[0].id);
    CHECK_FALSE (written().isValid());
    CHECK (phazite::getSends (song, a).empty());
    CHECK_FALSE (phazite::getSendValue (song, sends[0].id).has_value());
}

TEST_CASE ("A device's channel, its handle for an editor, and whether its controls open in a window of their own")
{
    phazite::test::TestPlugin testPlugin;
    TwoTracks tracks;
    auto& context = tracks.context;
    const auto a = tracks.a;
    phazite::addEffect (context, a, tracks.find ("phaziteEq"));
    phazite::addEffect (context, a, tracks.find ("phaziteCompressor"));
    phazite::addEffect (context, {}, tracks.find ("phaziteLimiter")); // the master's
    const auto eq = phazite::getEffects (context, a)[0];
    const auto compressor = phazite::getEffects (context, a)[1];
    const auto limiter = phazite::getEffects (context, {}).back();

    // Phazite's own devices show whole in the Devices view, through their handles, and in a window of their own only when
    // the user pops one out.
    CHECK_FALSE (eq.opensWindow);
    CHECK (eq.popsOut);
    CHECK_FALSE (eq.windowOpen);
    CHECK (phazite::getDeviceHandle (context, eq.id).isValid());
    CHECK (phazite::getDeviceChannel (context, eq.id) == std::optional (a));
    CHECK (phazite::getDeviceChannel (context, limiter.id) == std::optional (phazite::TrackID()));

    // A container's devices are on its channel; a container shows whole too, and has no handle of its own.
    const auto container = phazite::groupIntoContainer (context, { eq.id, compressor.id });
    REQUIRE (container.isValid());
    CHECK (phazite::getDeviceChannel (context, eq.id) == std::optional (a));
    CHECK (phazite::getDeviceChannel (context, container) == std::optional (a));
    CHECK_FALSE (phazite::getEffects (context, a).front().opensWindow);
    CHECK_FALSE (phazite::getDeviceHandle (context, container).isValid());

    // A plug-in has its controls in a window of its own.
    phazite::addEffect (context, a, tracks.find ("PhaziteTestEffect"));
    const auto effects = phazite::getEffects (context, a);
    REQUIRE (effects.size() == 2);
    CHECK (effects.back().opensWindow);
    CHECK_FALSE (phazite::getDeviceHandle (context, effects.back().id).isValid());

    // Nothing for a device that is gone.
    phazite::removeDevice (context, limiter.id);
    CHECK_FALSE (phazite::getDeviceChannel (context, limiter.id).has_value());
    CHECK_FALSE (phazite::getDeviceHandle (context, limiter.id).isValid());
}

TEST_CASE ("Sends by ID: to a channel, to a new track with an effect or empty, before or after the fader, and removed")
{
    TwoTracks tracks;
    auto& context = tracks.context;
    const auto a = tracks.a;

    const auto reverb = phazite::addSendToNewTrackWith (context, a, tracks.find ("phaziteReverb"));
    REQUIRE (reverb.isValid());
    CHECK (phazite::getChannel (context, reverb)->name == juce::String ("Reverb"));

    auto sends = phazite::getSends (context, a);
    REQUIRE (sends.size() == 1);
    CHECK (sends[0].name == juce::String ("Reverb"));
    CHECK (phazite::getTrackIDs (*tracks.song).back() == reverb); // new tracks go last
    CHECK_FALSE (sends[0].preFader);
    CHECK (phazite::getSendLevel (context, sends[0].id).isValid());

    phazite::setPreFader (context, sends[0].id, true);
    CHECK (phazite::getSends (context, a)[0].preFader);

    const auto empty = phazite::addSendToNewTrack (context, a);
    sends = phazite::getSends (context, a);
    REQUIRE (sends.size() == 2);
    CHECK (sends[1].to == empty);
    CHECK (phazite::getTrackIDs (*tracks.song).back() == empty);
    CHECK (phazite::getEffects (context, empty).empty());

    // Sent there already: no second send.
    phazite::addSendTo (context, a, empty);
    CHECK (phazite::getSends (context, a).size() == 2);

    phazite::removeSend (context, sends[0].id);
    CHECK (phazite::getSends (context, a).size() == 1);
}

TEST_CASE ("Mixer functions give nothing, and do nothing, for what is gone or with no project open")
{
    TwoTracks tracks;
    auto& context = tracks.context;
    auto& song = *tracks.song;
    const auto gone = tracks.b;
    phazite::deleteTracks (song, { tracks.b }, nullptr);

    CHECK_FALSE (phazite::getChannel (context, gone).has_value());
    CHECK_FALSE (phazite::getMuteSolo (context, gone).has_value());
    CHECK_FALSE (phazite::getVolume (context, gone).isValid());
    CHECK_FALSE (phazite::getLevel (context, gone).isMeasuring());
    CHECK (phazite::getEffects (context, gone).empty());
    CHECK (phazite::getSends (context, gone).empty());
    CHECK_FALSE (phazite::addDeviceTo (context, gone, tracks.find ("phaziteEq")));
    CHECK_FALSE (phazite::addSendToNewTrackWith (context, gone, tracks.find ("phaziteReverb")).isValid());
    phazite::toggleMute (context, gone);
    phazite::addEffect (context, gone, tracks.find ("phaziteEq"));
    CHECK (phazite::getEffects (context, {}).size() == phazite::getEffects (song, {}).size()); // not the master's
    CHECK (phazite::getEffects (song, {}).empty());

    CHECK (phazite::getMasterVolume (context).isValid());
    // Phazite's engine measures the master's loudness, with the project open.
    const auto loudness = phazite::getLoudness (context);
    REQUIRE (loudness.has_value());
    CHECK_FALSE (loudness->integrated.has_value()); // until enough has been measured

    setSong (context, nullptr);
    CHECK (phazite::getMixerChannels (context).empty());
    CHECK_FALSE (phazite::getMasterVolume (context).isValid());
    CHECK_FALSE (phazite::getLoudness (context).has_value());
    CHECK (phazite::getEffects (context, {}).empty());
    CHECK_FALSE (phazite::getInspectedChannel (context).isValid());
    CHECK_FALSE (phazite::getShownChannel (context).has_value());
}

TEST_CASE ("A volume fader's positions stand for levels in decibels")
{
    CHECK (phazite::faderPositionToDecibels (phazite::decibelsToFaderPosition (0.0f)) == doctest::Approx (0.0f).epsilon (0.001));
    CHECK (phazite::faderPositionToDecibels (phazite::decibelsToFaderPosition (-12.0f)) == doctest::Approx (-12.0f).epsilon (0.001));
    CHECK (phazite::decibelsToFaderPosition (-6.0f) < phazite::decibelsToFaderPosition (0.0f));
    CHECK (phazite::decibelsToFaderPosition (6.0f) == doctest::Approx (1.0f));
}

TEST_CASE ("Delay compensation: how long the song's sound waits, and for which devices")
{
    // Played through a device, as the app has it: devices know their latency once playback has prepared them.
    phazite::test::HostedDevice device;
    TwoTracks tracks;
    auto& context = tracks.context;
    auto& host = getPlaybackHost (phazite::test::getEngineContext());
    CHECK (phazite::getDelayCompensation (context).devices.empty());
    CHECK (phazite::getDelayCompensation (context).seconds == 0.0);

    // A limiter on B and one on the master look ahead; an EQ doesn't, nor a limiter that is off.
    phazite::addEffect (context, tracks.b, tracks.find ("phaziteLimiter"));
    phazite::addEffect (context, tracks.a, tracks.find ("phaziteEq"));
    phazite::addEffect (context, {}, tracks.find ("phaziteLimiter"));
    phazite::addEffect (context, tracks.a, tracks.find ("phaziteLimiter"));
    phazite::setDeviceOn (context, phazite::getEffects (context, tracks.a).back().id, false);

    phazite::test::dispatchPendingMessages(); // the song, as it is now, handed to the engine for its next block
    device.process (20);
    const auto compensation = phazite::getDelayCompensation (context);
    REQUIRE (compensation.devices.size() == 2);
    CHECK (juce::StringArray { compensation.devices[0].first, compensation.devices[1].first }
           == juce::StringArray { "Limiter on Master", "Limiter on B" });
    CHECK (compensation.devices[0].second == compensation.devices[1].second);
    CHECK (compensation.devices[0].second > 0.001);
    CHECK (compensation.devices[0].second < 0.005);
    CHECK (compensation.seconds == doctest::Approx (2.0 * compensation.devices[0].second).epsilon (0.02)); // B's, then the master's

    // Low latency turns it off; Phazite's devices that look ahead are bypassed then, so report none.
    host.setLowLatency (true);
    CHECK (phazite::getDelayCompensation (context).seconds == 0.0);
    CHECK (phazite::getDelayCompensation (context).devices.empty());
    host.setLowLatency (false);
    phazite::test::dispatchPendingMessages(); // the song, as it is now, handed to the engine for its next block
    device.process (20);
    CHECK (phazite::getDelayCompensation (context).seconds == doctest::Approx (compensation.seconds));
}

TEST_CASE ("Delay compensation counts a device's wait for a sidechain that comes later than its own sound")
{
    // A device whose key comes later than the sound coming into it waits for it (engine::Plan::Device::inputDelay), and what
    // its track plays after it comes out as much later: A is 1,000 samples late (Test Latency), and B's Test Sidechain listens
    // to it, with Test Latency of 500 samples after it. The song waits 1,500 samples, not the 1,000 of A's alone.
    phazite::test::HostedDevice device;
    TwoTracks tracks;
    auto& context = tracks.context;
    auto& model = *tracks.song;
    const auto rate = phazite::getPlaybackHost (phazite::test::getEngineContext()).getEngine().getSampleRate();
    const auto late = [&model] (phazite::TrackID track, float samples)
    {
        const phazite::UndoStep step (model, "Add Latency");
        const auto latency = phazite::test::addTestDevice (model, track, phazite::test::TestLatency::typeID);
        phazite::setValueSetByHand (model, phazite::ParameterRef { latency, "samples" }, samples);
    };

    late (tracks.a, 1000.0f);
    const auto listener = phazite::test::addTestDevice (model, tracks.b, phazite::test::TestSidechain::typeID);
    phazite::setSidechainSource (context, listener, tracks.a);
    late (tracks.b, 500.0f);

    phazite::test::dispatchPendingMessages(); // the song, as it is now, handed to the engine for its next block
    device.process (20);
    CHECK (phazite::getDelayCompensation (context).seconds == doctest::Approx (1500.0 / rate));
    CHECK (phazite::getEngineDelaySeconds (context) == doctest::Approx (1500.0 / rate));

    // Its sidechain off, nothing waits.
    phazite::setSidechainSource (context, listener, phazite::TrackID());
    phazite::test::dispatchPendingMessages();
    device.process (20);
    CHECK (phazite::getDelayCompensation (context).seconds == doctest::Approx (1000.0 / rate));
}

TEST_CASE ("A bus ducks under a track outside it as a track does; a plain folder, which has no effects, doesn't")
{
    TwoTracks tracks;
    auto& context = tracks.context;
    auto& song = *tracks.song;
    const auto bus = phazite::groupIntoFolder (song, { tracks.b }, nullptr); // a bus, as every new folder is
    REQUIRE (bus.isValid());

    // The tracks it can duck under: the one outside it, and its own, whose sound comes to it and not from it.
    const auto choices = phazite::getDuckUnderChoices (context, bus);
    REQUIRE (choices.size() == 2);
    CHECK (std::all_of (choices.begin(), choices.end(), [] (const phazite::SidechainChoice& choice) { return choice.whyNot.isEmpty(); }));

    const auto compressor = phazite::duckUnder (context, bus, tracks.a);
    REQUIRE (compressor.isValid());
    CHECK (phazite::getDeviceChannel (context, compressor) == bus);
    CHECK (phazite::getSidechainSource (context, compressor) == tracks.a);

    // What plays follows: the bus's compressor hears the track.
    auto* played = tracks.findPlayedDevice (compressor);
    REQUIRE (played != nullptr);

    // A plain folder has no effects to duck with, and offers none.
    phazite::undo (song);
    phazite::setMixedAsBus (context, bus, false);
    CHECK (phazite::getDuckUnderChoices (context, bus).empty());
    CHECK_FALSE (phazite::duckUnder (context, bus, tracks.a).isValid());
}

TEST_CASE ("An instrument goes on a track of the playlist's with no audio clips, frozen or not, by one rule for a drop and for "
           "placing it")
{
    TwoTracks tracks;
    auto& song = *tracks.song;
    const auto folder = phazite::insertFolder (song, tracks.b, nullptr);
    const auto delay = phazite::test::addTrackNamed (song, "Delay");
    REQUIRE (folder.isValid());
    REQUIRE (phazite::addSend (song, tracks.a, delay, false).isValid());

    // A track takes one, one others send to alike; a folder, the master and a track the song hasn't take none.
    CHECK (phazite::takesInstrument (song, tracks.a));
    CHECK_FALSE (phazite::takesInstrument (song, folder));
    CHECK (phazite::takesInstrument (song, delay));
    CHECK_FALSE (phazite::takesInstrument (song, phazite::TrackID()));
    CHECK_FALSE (phazite::takesInstrument (song, phazite::TrackID::fromRaw (999999)));

    // A track that plays audio clips takes none: audio and notes don't share a track.
    const auto sound = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("Drums.wav");
    REQUIRE (phazite::test::addAudioClip (song, tracks.b, "Drums", sound, 0.0, 1.0).isValid());
    CHECK_FALSE (phazite::takesInstrument (song, tracks.b));

    // A frozen track takes one, in place of its instrument; what keeps it frozen then unfreezes it at the next turn of the
    // message loop, its devices no longer what its file holds (FreezeTests.cpp: a frozen device changed unfreezes its track),
    // as the playlist's hint says. (Frozen here without a file, which that keeper unfreezes at its next look in any case: the
    // rule alone is tested.)
    phazite::setTrackFrozen (song, tracks.a, true);
    REQUIRE (phazite::isTrackFrozen (song, tracks.a));
    CHECK (phazite::takesInstrument (song, tracks.a));

    // The drop asks the same rule, and with no song takes nothing.
    for (const auto& track : { tracks.a, tracks.b, folder, delay, phazite::TrackID() })
        CHECK (phazite::takesInstrumentDropped (tracks.context, track) == phazite::takesInstrument (song, track));

    phazite::ProjectContext empty { phazite::test::getEngineContext() };
    CHECK_FALSE (phazite::takesInstrumentDropped (empty, tracks.a));

    // And placing one follows it: on the frozen track, on it; on the track with audio clips, on a new track below it.
    const auto synth = tracks.find (phazite::devices::Synth::typeID);
    REQUIRE (phazite::isTrackFrozen (song, tracks.a));
    const auto onFrozen = phazite::addDeviceTo (song, tracks.a, synth, nullptr);
    REQUIRE (onFrozen.isValid());
    CHECK (phazite::getDeviceChannel (song, onFrozen) == tracks.a);

    const auto placed = phazite::addDeviceTo (song, tracks.b, synth, nullptr);
    REQUIRE (placed.isValid());
    CHECK (phazite::getDeviceChannel (song, placed) != tracks.b);
    CHECK (phazite::takesInstrument (song, phazite::getDeviceChannel (song, placed)));
}

TEST_CASE ("An SFZ instrument dropped on a device's line goes on a Sampler alone, a frozen track's too, by the model's rule")
{
    TwoTracks tracks;
    auto& song = *tracks.song;
    auto& context = tracks.context;
    phazite::chooseInstrument (context, tracks.a, tracks.find ("phaziteSampler"));
    phazite::addEffect (context, tracks.a, tracks.find ("phaziteEq"));
    phazite::chooseInstrument (context, tracks.b, tracks.find ("phaziteSynth"));
    REQUIRE (phazite::getInstrument (context, tracks.a).has_value());
    REQUIRE (phazite::getInstrument (context, tracks.b).has_value());
    REQUIRE (phazite::getEffects (context, tracks.a).size() == 1);
    const auto sampler = phazite::getInstrument (context, tracks.a)->id;
    const auto synth = phazite::getInstrument (context, tracks.b)->id;
    const auto eq = phazite::getEffects (context, tracks.a).front().id;

    // A Sampler's line takes it; an effect's, another instrument's and none don't.
    CHECK (phazite::takesInstrumentOn (context, sampler));
    CHECK_FALSE (phazite::takesInstrumentOn (context, eq));
    CHECK_FALSE (phazite::takesInstrumentOn (context, synth));
    CHECK_FALSE (phazite::takesInstrumentOn (context, phazite::DeviceID()));

    // On a frozen track too, which its new instrument then unfreezes, as a drop on the playlist's row does.
    phazite::setTrackFrozen (song, tracks.a, true);
    REQUIRE (phazite::isTrackFrozen (song, tracks.a));
    CHECK (phazite::takesInstrumentOn (context, sampler));

    // A Sampler that is gone, or no song, takes nothing.
    phazite::removeDevice (context, sampler);
    CHECK_FALSE (phazite::takesInstrumentOn (context, sampler));

    phazite::ProjectContext empty { phazite::test::getEngineContext() };
    CHECK_FALSE (phazite::takesInstrumentOn (empty, eq));
}
