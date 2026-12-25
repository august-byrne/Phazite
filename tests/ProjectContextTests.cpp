// SPDX-License-Identifier: AGPL-3.0-or-later
// The open project as commands and panels find it (src/model/project/ProjectContext.h).
#include "TestClips.h"
#include "TestDeviceValues.h"
#include "TestEngine.h"
#include "TestHelpers.h"
#include "TestTracks.h"
#include "UiTestHelpers.h"
#include "devices/delay/Delay.h"
#include "devices/dynamics/Compressor.h"
#include "devices/eq/Equalizer.h"
#include "devices/reverb/Reverb.h"
#include "model/arrangement/TimelineModel.h"
#include "model/arrangement/internal/Clips.h"
#include "model/arrangement/internal/Sections.h"
#include "model/arrangement/internal/Tracks.h"
#include "model/automation/internal/Automation.h"
#include "model/base/internal/Devices.h"
#include "model/base/internal/Schema.h"
#include "model/base/internal/SongHistory.h"
#include "model/base/internal/SongValues.h"
#include "model/commands/internal/Undo.h"
#include "model/devices/internal/Parameters.h"
#include "model/mixer/ContainerModel.h"
#include "model/mixer/internal/Containers.h"
#include "model/mixer/internal/Mixer.h"
#include "model/mixer/internal/Sidechain.h"
#include "model/modulation/internal/Modulation.h"
#include "model/notes/internal/Notes.h"
#include "model/plugins/internal/DeviceStore.h"
#include "model/project/ProjectContext.h"
#include "model/project/internal/Project.h"
#include "model/project/internal/ProjectContext.h"
#include "model/transport/TransportModel.h"
#include "model/transport/internal/Loop.h"
#include "model/transport/internal/Playhead.h"
#include "model/transport/internal/Tempo.h"
#include "player/engine/internal/EngineContext.h"
#include "player/plugins/internal/PluginHost.h"

#include <algorithm>
#include <functional>
#include <optional>
#include <utility>
#include <vector>

TEST_CASE ("The open project's song and selection move together")
{
    auto song = phazite::createSong();
    const auto track = phazite::getTrackIDs (*song).front();

    phazite::ProjectContext context (phazite::test::getEngineContext());
    CHECK (findSong (context) == nullptr);

    setSong (context, song.get());
    CHECK (findSong (context) == song.get());
    CHECK (getSelection (context).getSong() == song.get()); // the model's commands find it there

    // Closing the project leaves nothing of it selected.
    getSelection (context).selectOnly (track);
    getRangeSelection (context).set ({ phazite::BeatPosition::fromBeats (0.0), phazite::BeatPosition::fromBeats (4.0) }, { track });
    REQUIRE (getSelection (context).isSelected (track));
    REQUIRE_FALSE (getRangeSelection (context).isEmpty());

    setSong (context, nullptr);
    CHECK (findSong (context) == nullptr);
    CHECK_FALSE (getSelection (context).isSelected (track));
    CHECK (getRangeSelection (context).isEmpty());

    // Opening it again selects nothing; the context keeps the song it holds open.
    setSong (context, song.get());
    CHECK_FALSE (getSelection (context).isSelected (track));
    auto* const held = song.get();
    song = nullptr;
    CHECK (findSong (context) == held);
    setSong (context, nullptr);
}

TEST_CASE ("Views hear when another project opens, or none, before the one that closes goes")
{
    struct View : phazite::ProjectContext::Listener
    {
        explicit View (phazite::ProjectContext& c)
            : context (c)
        {
        }

        void projectChanged() override { seen.push_back (findSong (context)); }

        phazite::ProjectContext& context;
        std::vector<phazite::Song*> seen;
    };

    auto song = phazite::createSong();
    phazite::ProjectContext context (phazite::test::getEngineContext());
    View view (context);
    context.addListener (&view);

    setSong (context, song.get());
    setSong (context, nullptr); // while the song is still there to let go of
    CHECK (view.seen == std::vector<phazite::Song*> { song.get(), nullptr });

    context.removeListener (&view);
    setSong (context, song.get());
    CHECK (view.seen.size() == 2);
    setSong (context, nullptr);
}

TEST_CASE ("The song's selection names tracks, clips and sections by their IDs")
{
    auto song = phazite::createSong(); // 120 BPM, 4/4
    const auto tracks = phazite::ensureTracks (*song, 2);
    phazite::ProjectContext context (phazite::test::getEngineContext());
    setSong (context, song.get());
    auto& selection = context.getSongSelection();

    const auto first = tracks[0], second = tracks[1];
    selection.selectOnly (second);
    selection.add (first);
    CHECK (selection.getTracks() == std::vector<phazite::TrackID> { first, second }); // in the playlist's order
    CHECK (getSelection (context).isSelected (first));                                // what the commands act on
    selection.remove (first);
    CHECK (selection.getTracks() == std::vector<phazite::TrackID> { second });

    // Clips by theirs, left to right; a section is no clip.
    const auto later = phazite::insertMidiClip (
        *song, first, { phazite::BeatPosition::fromBeats (8.0), phazite::BeatPosition::fromBeats (12.0) }, nullptr);
    const auto earlier =
        phazite::insertMidiClip (*song, first, { phazite::BeatPosition::fromBeats (0.0), phazite::BeatPosition::fromBeats (4.0) }, nullptr);
    const auto section = phazite::insertSection (*song, {}, { .name = "Verse", .length = phazite::BeatDuration::fromBeats (16.0) });
    REQUIRE (later.isValid());
    REQUIRE (earlier.isValid());
    REQUIRE (section.isValid());
    selection.selectOnly (later);
    selection.add (earlier);
    CHECK (selection.getClips() == std::vector<phazite::ClipID> { earlier, later });
    CHECK (selection.isSelected (later));
    CHECK_FALSE (selection.isSelected (second));
    CHECK_FALSE (selection.isSelected (phazite::ClipID::fromRaw (section.getRaw())));

    selection.selectOnly (section);
    CHECK (selection.getSections() == std::vector<phazite::SectionID> { section });
    CHECK (selection.getClips().empty());

    // An ID of nothing, or of something gone, does nothing.
    selection.selectOnly (phazite::TrackID());
    CHECK (selection.isSelected (section));
    selection.clear();
    CHECK (selection.getSections().empty());
    setSong (context, nullptr);
}

TEST_CASE ("A change of the selection says who made it: the pointer, where its mouse code marks it, or else a key or a command")
{
    auto song = phazite::createSong();
    const auto tracks = phazite::ensureTracks (*song, 3);
    phazite::ProjectContext context (phazite::test::getEngineContext());
    setSong (context, song.get());
    auto& selection = context.getSongSelection();
    using phazite::SelectionOrigin;

    // A click, and a drag's changes after it, marked as the pointer's, a mark inside another too.
    auto heard = selection.getChangeCount();
    CHECK (selection.getOriginSince (heard) == SelectionOrigin::pointer); // none since

    {
        const phazite::SongSelection::ByPointer click (selection);
        selection.selectOnly (tracks[0]);

        {
            const phazite::SongSelection::ByPointer inside (selection);
            selection.add (tracks[1]);
        }

        selection.add (tracks[2]);
    }

    CHECK (selection.getOriginSince (heard) == SelectionOrigin::pointer);

    // Unmarked: a key's or a command's.
    heard = selection.getChangeCount();
    selection.selectOnly (tracks[1]);
    CHECK (selection.getOriginSince (heard) == SelectionOrigin::keyOrCommand);

    // A click and then a key's change, heard together: a key's, whose change a view brings into view. Heard since the key's:
    // the click's after it alone.
    heard = selection.getChangeCount();

    {
        const phazite::SongSelection::ByPointer click (selection);
        selection.selectOnly (tracks[0]);
    }

    selection.selectOnly (tracks[2]);
    const auto afterKey = selection.getChangeCount();
    CHECK (selection.getOriginSince (heard) == SelectionOrigin::keyOrCommand);

    {
        const phazite::SongSelection::ByPointer click (selection);
        selection.add (tracks[1]);
    }

    CHECK (selection.getOriginSince (heard) == SelectionOrigin::keyOrCommand);
    CHECK (selection.getOriginSince (afterKey) == SelectionOrigin::pointer);
    setSong (context, nullptr);
}

TEST_CASE ("Views hear what changed in the song, in groups, once for the changes made at once")
{
    struct View : phazite::ProjectContext::Listener
    {
        void projectChanged() override {}
        void songChanged (const phazite::SongChanges& changes) override { heard.push_back (changes); }

        std::vector<phazite::SongChanges> heard;
    };

    auto song = phazite::createSong();
    const auto track = phazite::getTrackIDs (*song).front();
    phazite::ProjectContext context (phazite::test::getEngineContext());
    setSong (context, song.get());
    View view;
    context.addListener (&view);

    // The groups of what the view hears, a word each.
    const auto hear = [&view]
    {
        phazite::test::dispatchPendingMessages();
        phazite::SongChanges all;

        for (const auto& changes : std::exchange (view.heard, {}))
        {
            all.tracks = all.tracks || changes.tracks;
            all.devices = all.devices || changes.devices;
            all.clips = all.clips || changes.clips;
            all.sections = all.sections || changes.sections;
            all.tempo = all.tempo || changes.tempo;
            all.view = all.view || changes.view;
        }

        juce::StringArray groups;

        for (const auto& [group, name] :
             { std::pair (all.tracks, "tracks"), std::pair (all.devices, "devices"), std::pair (all.clips, "clips"),
               std::pair (all.sections, "sections"), std::pair (all.tempo, "tempo"), std::pair (all.view, "view") })
            if (group)
                groups.add (name);

        return groups.joinIntoString (" ").toStdString();
    };

    // A track renamed and a device put on it at once: one notification of both.
    phazite::setTrackName (*song, track, "Bass");
    phazite::test::addOwnDevice (*song, track, phazite::devices::Reverb::typeID);
    phazite::test::dispatchPendingMessages();

    {
        // What each notification held, said where there is more than the one.
        juce::StringArray each;

        for (const auto& changes : view.heard)
            each.add (juce::String (changes.tracks ? "tracks " : "") + (changes.devices ? "devices " : "") + (changes.clips ? "clips " : "")
                      + (changes.automation ? "automation " : "") + (changes.modulation ? "modulation " : "")
                      + (changes.view ? "view " : "") + (changes.any() ? "" : "nothing ") + "at version " + juce::String (changes.version));

        CAPTURE (each.joinIntoString ("; ").toStdString());
        CHECK (view.heard.size() == 1);
    }

    CHECK (hear() == "tracks devices");

    // Devices and tracks that change places.
    const auto delay = phazite::test::addOwnDevice (*song, track, phazite::devices::Delay::typeID);
    REQUIRE (delay.isValid());
    CHECK (hear() == "devices");
    phazite::moveDevice (*song, delay, 0);
    CHECK (hear() == "devices");
    const auto tracks = phazite::ensureTracks (*song, 2);
    CHECK (hear() == "tracks"); // a new track, with its fader on its element
    phazite::moveTracksAfter (*song, { track }, tracks[1]);
    CHECK (hear() == "tracks");

    // A clip, and its notes: no change to the track.
    const auto clip = phazite::test::addMidiClip (*song, track, { phazite::BeatPosition(), phazite::BeatPosition::fromBeats (4.0) });
    REQUIRE (clip.isValid());
    CHECK (hear() == "clips");
    phazite::test::addMidiNote (*song, clip, 60, phazite::BeatPosition(), phazite::BeatDuration::fromBeats (1.0), 100);
    CHECK (hear() == "clips");

    // A section; and the tempo, which leaves the clips on their beats.
    REQUIRE (phazite::insertSection (*song, {}, { .name = "Verse", .length = phazite::BeatDuration::fromBeats (16.0) }).isValid());
    CHECK (juce::String (hear()).contains ("sections"));
    phazite::setTempo (*song, 100.0);
    CHECK (hear() == "tempo");

    // Where the playhead is put is no change to the song; view state, such as how tall a track shows, is a group of its own.
    // Where a device's window was shows in no view: a window moved doesn't make the mixer show its devices again.
    phazite::movePlayhead (*song, phazite::BeatPosition::fromBeats (2.0));
    phazite::setSavedTrackHeight (*song, track, 120);
    CHECK (hear() == "view");
    phazite::setWindowPlace (*song, delay, { .x = 200, .y = 120 });
    CHECK (hear().empty());

    // Nor is a parameter's value, which a knob's drag sets at each move: controls read it as they show it. A device
    // switched off is a change.
    phazite::test::setValueAsControl (*song, { delay, "feedback" }, 0.7f);
    phazite::setChannelVolume (*song, track, -6.0f);
    CHECK (hear().empty());
    phazite::setDeviceOn (*song, delay, false);
    CHECK (hear() == "devices");

    // Changes not yet told are the closing project's: none come after another opens.
    phazite::setTrackName (*song, track, "Lead");
    setSong (context, nullptr);
    CHECK (hear().empty());
    context.removeListener (&view);
}

TEST_CASE ("Views hear a sidechain set or cleared, a mode that switches what it hears and a device with one removed as any channel's "
           "devices; a knob and a chain's volume as nothing; a chain's keys and the master's devices as their channel's")
{
    // The devices are heard from the song's values (SongValues.h: Listener::devicesChanged()): where sound can reach changes
    // every strip's send knobs (a send that would make a loop has none), so a sidechain's change names any channel; a
    // parameter's value is no change that views show; the notes a chain plays show on its channel, as the master's devices on
    // the master's, named by its ID.
    struct View : phazite::ProjectContext::Listener
    {
        void projectChanged() override {}
        void songChanged (const phazite::SongChanges& changes) override { heard.push_back (changes); }

        std::vector<phazite::SongChanges> heard;
    };

    namespace dev = phazite::devices;
    auto song = phazite::createSong();
    const auto tracks = phazite::ensureTracks (*song, 3);
    const auto bass = tracks[0], kick = tracks[1], keys = tracks[2];
    const auto compressor = phazite::test::addOwnDevice (*song, bass, dev::Compressor::typeID);
    const auto eq = phazite::test::addOwnDevice (*song, bass, dev::Equalizer::typeID);
    REQUIRE (compressor.isValid());
    REQUIRE (eq.isValid());
    phazite::ProjectContext context (phazite::test::getEngineContext());
    setSong (context, song.get());
    const auto container = phazite::addContainer (*song, bass);
    const auto instruments = phazite::addInstrumentContainer (context, keys);
    REQUIRE (container.isValid());
    REQUIRE (instruments.isValid());
    const auto chain = phazite::getChains (*song, container).front();
    const auto keysChain = phazite::getChains (*song, instruments).front();
    View view;
    context.addListener (&view);
    phazite::test::dispatchPendingMessages();
    view.heard.clear();

    // What the view heard of one edit, made as one step: one notification, or none.
    const auto hear = [&] (const juce::String& name, const std::function<void()>& edit) -> std::optional<phazite::SongChanges>
    {
        {
            const phazite::UndoStep step (*song, name);
            edit();
        }

        phazite::test::dispatchPendingMessages();
        auto heard = std::exchange (view.heard, {});
        REQUIRE (heard.size() <= 1);
        return heard.empty() ? std::nullopt : std::optional (heard.front());
    };

    const auto anyChannel = [&] (const juce::String& name, const std::function<void()>& edit)
    {
        INFO (name.toStdString());
        const auto changes = hear (name, edit);
        REQUIRE (changes.has_value());
        CHECK (changes->devices);
        CHECK (changes->deviceChannels.any);
    };

    const auto setMode = [&] (dev::Compressor::Mode to)
    {
        const auto& id = dev::Compressor::info.parameters[(size_t) dev::Compressor::mode].id;
        phazite::setValueSetByHand (*song, { compressor, juce::String (id.data(), id.size()) }, (float) (int) to);
    };

    anyChannel ("Sidechain", [&] { phazite::setSidechainSource (*song, compressor, kick); });
    anyChannel ("Transient Mode", [&] { setMode (dev::Compressor::Mode::transient); });
    anyChannel ("Duck Mode", [&] { setMode (dev::Compressor::Mode::duck); });
    anyChannel ("Clear Sidechain", [&] { phazite::setSidechainSource (*song, compressor, {}); });
    phazite::setSidechainSource (*song, compressor, kick);
    phazite::test::dispatchPendingMessages();
    view.heard.clear();
    anyChannel ("Remove Compressor", [&] { phazite::removeDevice (*song, compressor); });

    // A knob, a chain's volume: nothing.
    const auto& gain = dev::Equalizer::info.parameters[0].id;
    CHECK_FALSE (
        hear ("Turn", [&] { phazite::setValueSetByHand (*song, { eq, juce::String (gain.data(), gain.size()) }, 3.0f); }).has_value());
    CHECK_FALSE (hear ("Chain Volume", [&] { phazite::setChainVolume (*song, chain, -6.0f); }).has_value());

    // The keys a chain plays: its channel's devices, its channel named.
    const auto ranged = hear ("Chain Keys", [&] { phazite::setChainKeys (*song, keysChain, { 12, 60 }); });
    REQUIRE (ranged.has_value());
    CHECK (ranged->devices);
    CHECK_FALSE (ranged->deviceChannels.any);
    CHECK (ranged->deviceChannels.named == std::vector<phazite::TrackID> { keys });

    // A device on the master added and switched off: the master's channel, by its ID.
    const auto master = phazite::getMasterID (*song);
    phazite::DeviceID onMaster;

    for (const auto& [name, edit] :
         std::vector<std::pair<juce::String, std::function<void()>>> {
             { "Add to Master", [&] { onMaster = phazite::test::addOwnDevice (*song, master, dev::Delay::typeID); } },
             { "Turn Off", [&] { phazite::setDeviceOn (*song, onMaster, false); } } })
    {
        INFO (name.toStdString());
        const auto changes = hear (name, edit);
        REQUIRE (changes.has_value());
        CHECK (changes->devices);
        CHECK_FALSE (changes->deviceChannels.any);
        CHECK (changes->deviceChannels.named == std::vector<phazite::TrackID> { master });
    }

    setSong (context, nullptr);
    context.removeListener (&view);
}

TEST_CASE ("Views hear modulators and macros added, removed and modulating as their group, their values as no change, and a track "
           "that goes and comes back with one as its tracks' and their group")
{
    // The modulators are heard from the song's values (SongValues.h: Listener::modulationChanged()). A value set by hand, the
    // first one too, and a macro turned are no change that views show, as the tree's callbacks took a parameter's value; a
    // track that goes or comes with a modulator tells it taken out or added, so its group comes beside the tracks'.
    struct View : phazite::ProjectContext::Listener
    {
        void projectChanged() override {}
        void songChanged (const phazite::SongChanges& changes) override { heard.push_back (changes); }

        std::vector<phazite::SongChanges> heard;
    };

    auto song = phazite::createSong();
    const auto tracks = phazite::ensureTracks (*song, 2);
    const auto delay = phazite::test::addOwnDevice (*song, tracks[0], phazite::devices::Delay::typeID);
    phazite::ProjectContext context (phazite::test::getEngineContext());
    setSong (context, song.get());
    View view;
    context.addListener (&view);

    // The groups of what the view hears of an edit made as one step (an Undo: none), a word each.
    const auto hear = [&view, &song] (const juce::String& name, const std::function<void()>& change)
    {
        phazite::test::dispatchPendingMessages();
        view.heard.clear();

        if (name.isEmpty())
        {
            change();
        }
        else
        {
            const phazite::UndoStep step (*song, name);
            change();
        }

        phazite::test::dispatchPendingMessages();
        phazite::SongChanges all;

        for (const auto& changes : std::exchange (view.heard, {}))
        {
            all.tracks = all.tracks || changes.tracks;
            all.devices = all.devices || changes.devices;
            all.clips = all.clips || changes.clips;
            all.automation = all.automation || changes.automation;
            all.modulation = all.modulation || changes.modulation;
            all.view = all.view || changes.view;
        }

        juce::StringArray groups;

        for (const auto& [group, word] :
             { std::pair (all.tracks, "tracks"), std::pair (all.devices, "devices"), std::pair (all.clips, "clips"),
               std::pair (all.automation, "automation"), std::pair (all.modulation, "modulation"), std::pair (all.view, "view") })
            if (group)
                groups.add (word);

        return groups.joinIntoString (" ").toStdString();
    };

    const auto ref = [] (phazite::ModulatorID modulator, const juce::String& parameter)
    { return phazite::ParameterRef { phazite::DeviceID::fromRaw (modulator.getRaw()), parameter }; };

    phazite::ModulatorID lfo, macro;
    CHECK (hear ("Add LFO", [&] { lfo = phazite::addModulator (*song, tracks[0], phazite::ModulatorType::lfo); }) == "modulation");
    CHECK (hear ("Add Macro", [&] { macro = phazite::addModulator (*song, tracks[0], phazite::ModulatorType::macro); }) == "modulation");
    REQUIRE (lfo.isValid());
    REQUIRE (macro.isValid());

    // Its values: none, the first one set by hand too, as a parameter's value.
    CHECK (hear ("Change Rate", [&] { phazite::setValueSetByHand (*song, ref (lfo, "rate"), 2.0f); }).empty());
    CHECK (hear ("Change Rate", [&] { phazite::setValueSetByHand (*song, ref (lfo, "rate"), 3.0f); }).empty());
    CHECK (hear ("Change Macro", [&] { phazite::setValueSetByHand (*song, ref (macro, juce::String (macro.getRaw())), 0.5f); }).empty());

    // A modulation made, and a modulator removed.
    CHECK (hear ("Modulate Feedback", [&] { phazite::setModulation (*song, macro, { delay, "feedback" }, 0.5f); }) == "modulation");
    CHECK (hear ("Remove LFO", [&] { phazite::removeModulator (*song, lfo); }) == "modulation");

    // A track with a modulator removed, and brought back by its Undo: the tracks', and the modulators' it took and brought.
    REQUIRE (phazite::addModulator (*song, tracks[1], phazite::ModulatorType::random).isValid());
    CHECK (hear ("Delete Track", [&] { phazite::deleteTracks (*song, { tracks[1] }, nullptr); }) == "tracks modulation");
    CHECK (hear ({}, [&] { phazite::undo (*song); }) == "tracks modulation");

    setSong (context, nullptr);
    context.removeListener (&view);
}

TEST_CASE ("Views hear where the changes of clips and devices were: the clips, their tracks, the channels")
{
    struct View : phazite::ProjectContext::Listener
    {
        void projectChanged() override {}
        void songChanged (const phazite::SongChanges& changes) override { heard.push_back (changes); }

        std::vector<phazite::SongChanges> heard;
    };

    auto song = phazite::createSong();
    const auto tracks = phazite::ensureTracks (*song, 3);
    const auto reverb = phazite::test::addTrackNamed (*song, "Reverb");
    REQUIRE (reverb.isValid());
    phazite::ProjectContext context (phazite::test::getEngineContext());
    setSong (context, song.get());
    View view;
    context.addListener (&view);

    // What the view heard of one turn of the message loop.
    const auto take = [&view]
    {
        phazite::test::dispatchPendingMessages();
        REQUIRE (view.heard.size() == 1);
        return std::exchange (view.heard, {}).front();
    };

    using Tracks = std::vector<phazite::TrackID>;
    const auto sorted = [] (Tracks ids)
    {
        std::sort (ids.begin(), ids.end());
        return ids;
    };

    // A clip moved to another track: the clip, and both tracks, each once however many changes the move made.
    const auto clip = phazite::test::addMidiClip (*song, tracks[0], { phazite::BeatPosition(), phazite::BeatPosition::fromBeats (4.0) });
    phazite::test::dispatchPendingMessages();
    view.heard.clear();
    phazite::moveClip (*song, clip, phazite::BeatPosition::fromBeats (8.0), tracks[2]);
    auto changes = take();
    CHECK (changes.clips);
    CHECK_FALSE (changes.changedClips.any);
    CHECK (changes.changedClips.named == std::vector<phazite::ClipID> { clip });
    CHECK_FALSE (changes.clipTracks.any);
    CHECK (changes.clipTracks.named == sorted ({ tracks[0], tracks[2] }));

    // A send: its track, and the one it goes to; and, as it changes where sound can go (every strip's send knobs follow
    // it), any channel.
    const auto send = phazite::addSend (*song, tracks[1], reverb, false);
    REQUIRE (send.isValid());
    changes = take();
    CHECK (changes.devices);
    CHECK (changes.deviceChannels.any);
    CHECK (changes.deviceChannels.named == sorted ({ tracks[1], reverb }));

    // Switched before the fader: where sound goes is the same; its track and the track it goes to alone.
    phazite::setPreFader (*song, send, true);
    changes = take();
    CHECK_FALSE (changes.deviceChannels.any);
    CHECK (changes.deviceChannels.named == sorted ({ tracks[1], reverb }));

    // An effect added: its track alone.
    phazite::test::addOwnDevice (*song, tracks[2], phazite::devices::Delay::typeID);
    changes = take();
    CHECK_FALSE (changes.deviceChannels.any);
    CHECK (changes.deviceChannels.named == Tracks { tracks[2] });

    // A plug-in's helper gone, or reloaded: the plug-in host doesn't say whose, so any channel.
    phazite::getPluginHost (phazite::test::getEngineContext()).sendSynchronousChangeMessage();
    changes = take();
    CHECK (changes.devices);
    CHECK (changes.deviceChannels.any);

    setSong (context, nullptr);
    context.removeListener (&view);
}

TEST_CASE ("Views hear which tracks, curves, modulators and sections changed, an Undo and a Redo the same, and values set by hand and "
           "view state as none")
{
    // ProjectContext.h, SongChanges: each group names its items as the clips' does, and any of them where a change can't
    // name them (tracks in another order, a solo).
    struct View : phazite::ProjectContext::Listener
    {
        void projectChanged() override {}
        void songChanged (const phazite::SongChanges& changes) override { heard.push_back (changes); }

        std::vector<phazite::SongChanges> heard;
    };

    using phazite::test::at;
    using Tracks = std::vector<phazite::TrackID>;
    using Curves = std::vector<phazite::ParameterRef>;
    using Modulators = std::vector<phazite::ModulatorID>;
    using Sections = std::vector<phazite::SectionID>;
    namespace dev = phazite::devices;

    auto song = phazite::createSong();
    const auto tracks = phazite::ensureTracks (*song, 3);
    const auto delay = phazite::test::addOwnDevice (*song, tracks[0], dev::Delay::typeID);
    REQUIRE (delay.isValid());
    const auto& firstID = dev::Delay::info.parameters[0].id;
    const auto& secondID = dev::Delay::info.parameters[1].id;
    const phazite::ParameterRef first { delay, juce::String (firstID.data(), firstID.size()) };
    const phazite::ParameterRef second { delay, juce::String (secondID.data(), secondID.size()) };
    const auto verse = phazite::insertSection (*song, {}, { .name = "Verse", .length = phazite::BeatDuration::fromBeats (16.0) });
    const auto chorus = phazite::insertSection (*song, at (16.0), { .name = "Chorus", .length = phazite::BeatDuration::fromBeats (16.0) });
    REQUIRE (verse.isValid());
    REQUIRE (chorus.isValid());
    song->getHistory().clear();

    phazite::ProjectContext context (phazite::test::getEngineContext());
    setSong (context, song.get());
    View view;
    context.addListener (&view);
    phazite::test::dispatchPendingMessages();
    view.heard.clear();

    // What the view heard of one turn of the message loop: one notification, or none.
    const auto take = [&view]() -> std::optional<phazite::SongChanges>
    {
        phazite::test::dispatchPendingMessages();
        REQUIRE (view.heard.size() <= 1);
        auto heard = std::exchange (view.heard, {});
        return heard.empty() ? std::nullopt : std::optional (heard.front());
    };

    const auto sorted = [] (auto ids)
    {
        std::sort (ids.begin(), ids.end());
        return ids;
    };

    // Each edit as one undo step, and its Undo and its Redo, each heard naming the same items.
    const auto checkEdit =
        [&] (const juce::String& name, const std::function<void()>& edit, const std::function<void (const phazite::SongChanges&)>& check)
    {
        const auto once = [&] (const juce::String& when)
        {
            INFO (when.toStdString());
            const auto changes = take();
            REQUIRE (changes.has_value());
            check (*changes);
        };

        {
            const phazite::UndoStep step (*song, name);
            edit();
        }

        once (name);
        phazite::undo (*song);
        once ("Undo " + name);
        phazite::redo (*song);
        once ("Redo " + name);
    };

    SUBCASE ("tracks")
    {
        const auto names = [] (const Tracks& expected, bool any)
        {
            return [expected, any] (const phazite::SongChanges& changes)
            {
                CHECK (changes.tracks);
                CHECK (changes.changedTracks.any == any);
                CHECK (changes.changedTracks.named == expected);
            };
        };

        checkEdit (
            "Colour",
            [&]
            {
                phazite::setTrackColour (*song, tracks[2], phazite::TrackColourKey::skyBlue);
                phazite::setTrackColour (*song, tracks[0], phazite::TrackColourKey::vermilion);
            },
            names (sorted (Tracks { tracks[0], tracks[2] }), false));

        // A name: any too, as what the tracks without one are called hangs on the others' (TrackNames.h).
        checkEdit ("Rename", [&] { phazite::setTrackName (*song, tracks[1], "Bass"); }, names ({ tracks[1] }, true));

        // A switch: its track; a solo, which changes whether every other track is heard: any.
        phazite::setTrackMuted (*song, tracks[2], true);
        auto changes = take();
        REQUIRE (changes.has_value());
        CHECK_FALSE (changes->changedTracks.any);
        CHECK (changes->changedTracks.named == Tracks { tracks[2] });
        phazite::setTrackSoloed (*song, tracks[1], true);
        changes = take();
        REQUIRE (changes.has_value());
        CHECK (changes->changedTracks.any);

        // Tracks in another order: which moved isn't told, so any.
        phazite::moveTracksAfter (*song, { tracks[0] }, tracks[2]);
        changes = take();
        REQUIRE (changes.has_value());
        CHECK (changes->tracks);
        CHECK (changes->changedTracks.any);

        // A volume set by hand, and how tall a track shows (view state): no track named.
        phazite::setChannelVolume (*song, tracks[1], -6.0f);
        CHECK_FALSE (take().has_value());
        phazite::setSavedTrackHeight (*song, tracks[1], 120);
        changes = take();
        REQUIRE (changes.has_value());
        CHECK (changes->view);
        CHECK_FALSE (changes->tracks);
        CHECK_FALSE (changes->changedTracks.any);
        CHECK (changes->changedTracks.named.empty());
    }

    SUBCASE ("curves")
    {
        const auto names = [] (const Curves& expected)
        {
            return [expected] (const phazite::SongChanges& changes)
            {
                CHECK (changes.automation);
                CHECK_FALSE (changes.tracks);
                CHECK_FALSE (changes.changedCurves.any);
                CHECK (changes.changedCurves.named == expected);
            };
        };

        // The two in the order SongChanges gives them: by their device, then their own IDs.
        auto both = Curves { first, second };
        std::sort (both.begin(), both.end(),
                   [] (const phazite::ParameterRef& a, const phazite::ParameterRef& b) { return a.parameter.compare (b.parameter) < 0; });

        checkEdit ("Add Point", [&] { phazite::addPoint (*song, first, { at (0.0), 0.5f }); }, names ({ first }));
        checkEdit (
            "Move Point", [&] { phazite::movePoints (*song, first, { 0 }, phazite::BeatDuration::fromBeats (1.0), 0.1f); },
            names ({ first }));
        checkEdit (
            "Add Points",
            [&]
            {
                phazite::addPoint (*song, second, { at (0.0), 0.2f });
                phazite::addPoint (*song, first, { at (4.0), 0.7f });
            },
            names (both));
        checkEdit ("Delete Points", [&] { phazite::deletePoints (*song, second, { 0 }); }, names ({ second }));

        // A parameter's value set by hand is no change of a curve.
        phazite::test::setValueAsControl (*song, first, 0.3f);
        CHECK_FALSE (take().has_value());
    }

    SUBCASE ("modulators and macros")
    {
        const auto names = [] (const Modulators& expected, const Tracks& channels)
        {
            return [expected, channels] (const phazite::SongChanges& changes)
            {
                CHECK (changes.modulation);
                CHECK_FALSE (changes.changedModulators.any);
                CHECK (changes.changedModulators.named == expected);
                CHECK_FALSE (changes.modulatorChannels.any);
                CHECK (changes.modulatorChannels.named == channels);
            };
        };

        phazite::ModulatorID lfo, macro;
        checkEdit (
            "Add LFO", [&] { lfo = phazite::addModulator (*song, tracks[0], phazite::ModulatorType::lfo); },
            [&] (const phazite::SongChanges& changes) { names ({ lfo }, { tracks[0] }) (changes); });
        checkEdit (
            "Add Two",
            [&]
            {
                macro = phazite::addModulator (*song, tracks[2], phazite::ModulatorType::macro);
                REQUIRE (phazite::addModulator (*song, tracks[1], phazite::ModulatorType::random).isValid());
            },
            [&] (const phazite::SongChanges& changes)
            {
                CHECK (changes.changedModulators.named.size() == 2);
                CHECK (changes.modulatorChannels.named == sorted (Tracks { tracks[1], tracks[2] }));
                CHECK (changes.changedModulators.mayInclude (macro));
            });
        checkEdit ("Modulate", [&] { phazite::setModulation (*song, lfo, first, 0.5f); }, names ({ lfo }, { tracks[0] }));

        // A value set by hand, the first one too, and a macro turned: none named.
        phazite::test::setValueAsControl (*song, { phazite::DeviceID::fromRaw (lfo.getRaw()), "rate" }, 2.0f);
        phazite::test::setValueAsControl (*song, { phazite::DeviceID::fromRaw (macro.getRaw()), juce::String (macro.getRaw()) }, 0.5f);
        CHECK_FALSE (take().has_value());

        // On the master: its channel by its ID.
        const auto master = phazite::getMasterID (*song);
        checkEdit (
            "Add to Master", [&] { REQUIRE (phazite::addModulator (*song, master, phazite::ModulatorType::lfo).isValid()); },
            [&] (const phazite::SongChanges& changes)
            {
                CHECK (changes.changedModulators.named.size() == 1);
                CHECK (changes.modulatorChannels.named == Tracks { master });
            });
    }

    SUBCASE ("sections")
    {
        const auto names = [] (const Sections& expected)
        {
            return [expected] (const phazite::SongChanges& changes)
            {
                CHECK (changes.sections);
                CHECK_FALSE (changes.changedSections.any);
                CHECK (changes.changedSections.named == expected);
            };
        };

        checkEdit ("Rename", [&] { phazite::renameSection (*song, chorus, "Hook"); }, names ({ chorus }));
        checkEdit (
            "Colour Both",
            [&]
            {
                phazite::setSectionColour (*song, chorus, phazite::TrackColourKey::blue);
                phazite::setSectionColour (*song, verse, phazite::TrackColourKey::bluishGreen);
            },
            names (sorted (Sections { verse, chorus })));
        checkEdit (
            "Delete", [&] { phazite::deleteSection (*song, verse); },
            [&] (const phazite::SongChanges& changes) { CHECK (changes.changedSections.mayInclude (verse)); });
    }

    setSong (context, nullptr);
    context.removeListener (&view);
}

TEST_CASE ("Views hear a note edit, its Undo and its Redo as a change of its clip, every alias of it and their tracks, and of nothing "
           "else")
{
    // ProjectContext.h, SongChanges: clips "added, changed (their notes included)", with "the clips added, changed ... and the
    // tracks they were on". A lone clip on the third track; a clip on the first with an alias on the second.
    struct View : phazite::ProjectContext::Listener
    {
        void projectChanged() override {}
        void songChanged (const phazite::SongChanges& changes) override { heard.push_back (changes); }

        std::vector<phazite::SongChanges> heard;
    };

    using phazite::test::at;
    using phazite::test::lasting;
    using Clips = std::vector<phazite::ClipID>;
    using Tracks = std::vector<phazite::TrackID>;

    auto song = phazite::createSong();
    const auto tracks = phazite::ensureTracks (*song, 3);
    const auto lone = phazite::test::addMidiClip (*song, tracks[2], { at (0.0), at (4.0) });
    const auto clip = phazite::test::addMidiClip (*song, tracks[0], { at (0.0), at (4.0) });
    const auto aliases = phazite::copyClips (*song, { clip }, true);
    REQUIRE (aliases.size() == 1);
    const auto alias = aliases.front();
    phazite::moveClip (*song, alias, at (8.0), tracks[1]);
    const auto note = phazite::test::addMidiNote (*song, clip, 60, at (0.0), lasting (1.0), 100);
    const auto loneNote = phazite::test::addMidiNote (*song, lone, 60, at (0.0), lasting (1.0), 100);
    REQUIRE (note.isValid());
    REQUIRE (loneNote.isValid());
    song->getHistory().clear();

    phazite::ProjectContext context (phazite::test::getEngineContext());
    setSong (context, song.get());
    View view;
    context.addListener (&view);
    phazite::test::dispatchPendingMessages();
    view.heard.clear();

    const auto sortedClips = [] (Clips ids)
    {
        std::sort (ids.begin(), ids.end());
        return ids;
    };

    const auto sortedTracks = [] (Tracks ids)
    {
        std::sort (ids.begin(), ids.end());
        return ids;
    };

    // What the view hears of one turn of the message loop: the clips' group alone, naming these clips and their tracks.
    const auto hears = [&] (const juce::String& when, const Clips& clips, const Tracks& clipTracks)
    {
        INFO (when.toStdString());
        phazite::test::dispatchPendingMessages();
        REQUIRE (view.heard.size() == 1);
        const auto changes = std::exchange (view.heard, {}).front();
        CHECK (changes.clips);
        CHECK_FALSE (changes.tracks);
        CHECK_FALSE (changes.devices);
        CHECK_FALSE (changes.automation);
        CHECK_FALSE (changes.modulation);
        CHECK_FALSE (changes.sections);
        CHECK_FALSE (changes.chords);
        CHECK_FALSE (changes.tempo);
        CHECK_FALSE (changes.view);
        CHECK_FALSE (changes.notes);
        CHECK_FALSE (changes.midiLinks);
        CHECK_FALSE (changes.changedClips.any);
        CHECK (sortedClips (changes.changedClips.named) == sortedClips (clips));
        CHECK_FALSE (changes.clipTracks.any);
        CHECK (sortedTracks (changes.clipTracks.named) == sortedTracks (clipTracks));
        CHECK_FALSE (changes.deviceChannels.any);
        CHECK (changes.deviceChannels.named.empty());
    };

    // An edit as one undo step, heard; then its Undo and its Redo, each heard the same.
    const auto checkEdit = [&] (const juce::String& name, const std::function<void()>& edit, const Clips& clips, const Tracks& clipTracks)
    {
        {
            const phazite::UndoStep step (*song, name);
            edit();
        }

        hears (name, clips, clipTracks);
        phazite::undo (*song);
        hears ("Undo " + name, clips, clipTracks);
        phazite::redo (*song);
        hears ("Redo " + name, clips, clipTracks);
    };

    checkEdit ("Add Note", [&] { REQUIRE (phazite::addNote (*song, lone, 62, at (1.0), lasting (1.0), 100).isValid()); }, { lone },
               { tracks[2] });
    checkEdit ("Move Note", [&] { phazite::moveNote (*song, loneNote, at (2.0), 64); }, { lone }, { tracks[2] });
    checkEdit ("Add Control", [&] { phazite::addControl (*song, lone, at (1.0), phazite::ControlKind::controller, 1, 64, 1); }, { lone },
               { tracks[2] });
    checkEdit ("Delete Note", [&] { phazite::deleteNotes (*song, { loneNote }); }, { lone }, { tracks[2] });

    // In a clip with an alias, through either: both clips and both tracks.
    checkEdit ("Move Note", [&] { phazite::moveNote (*song, { alias, note.note }, at (9.0), 62); }, { clip, alias },
               { tracks[0], tracks[1] });
    checkEdit ("Add Note", [&] { REQUIRE (phazite::addNote (*song, clip, 67, at (2.0), lasting (1.0), 100).isValid()); }, { clip, alias },
               { tracks[0], tracks[1] });
    checkEdit ("Add Control", [&] { phazite::addControl (*song, alias, at (9.5), phazite::ControlKind::controller, 1, 64, 1); },
               { clip, alias }, { tracks[0], tracks[1] });
    checkEdit ("Delete Note", [&] { phazite::deleteNotes (*song, { note }); }, { clip, alias }, { tracks[0], tracks[1] });

    setSong (context, nullptr);
    context.removeListener (&view);
}

TEST_CASE ("Changes told carry the song's version they ended at, whatever a view told before them changed meanwhile")
{
    // A view keeps what it read by the song's version (ui/timeline/KeptSong.h: keepIfReadSince()): told of changes, it
    // takes their own version, not the song's as its turn comes, which a view told before it may have moved on.
    struct View : phazite::ProjectContext::Listener
    {
        explicit View (std::function<void()> whenTold = {})
            : told (std::move (whenTold))
        {
        }

        void projectChanged() override {}

        void songChanged (const phazite::SongChanges& changes) override
        {
            heard.push_back (changes);

            if (told != nullptr)
                std::exchange (told, nullptr)();
        }

        std::function<void()> told;
        std::vector<phazite::SongChanges> heard;
    };

    auto song = phazite::createSong();
    const auto track = phazite::getTrackIDs (*song).front();
    phazite::ProjectContext context (phazite::test::getEngineContext());
    setSong (context, song.get());

    // The first view renames the track as it is told, once; the second is told after it.
    View first ([&song, track] { phazite::renameTrack (*song, track, "Renamed"); });
    View second;
    context.addListener (&first);
    context.addListener (&second);

    const auto clip = phazite::insertMidiClip (*song, track, { phazite::test::at (0.0), phazite::test::at (4.0) }, nullptr);
    REQUIRE (clip.isValid());
    const auto afterClip = context.getSongVersion();
    phazite::test::dispatchPendingMessages();

    REQUIRE (second.heard.size() == 2);
    CHECK (second.heard[0].clips);
    CHECK (second.heard[0].version == afterClip); // not the version after the rename, which came meanwhile
    CHECK (context.getSongVersion() > afterClip);
    CHECK (second.heard[1].tracks); // the rename, told after
    CHECK (second.heard[1].version == context.getSongVersion());
    CHECK (first.heard[0].version == second.heard[0].version);

    context.removeListener (&second);
    context.removeListener (&first);
    setSong (context, nullptr);
}

TEST_CASE ("The changes not yet told are told at once when a view asks, each once; not while the history moves or views are told")
{
    // A view about to paint a frame asks (ui/timeline/TimelineEditor.h: showFrame()), so that the frame shows its own edit.
    struct View : phazite::ProjectContext::Listener
    {
        void projectChanged() override {}

        void songChanged (const phazite::SongChanges& changes) override
        {
            heard.push_back (changes);

            if (whileTold != nullptr)
                std::exchange (whileTold, nullptr)();
        }

        std::function<void()> whileTold;
        std::vector<phazite::SongChanges> heard;
    };

    // Asks at each change of the clips the song's values tell of: during an Undo too, as the history puts the clips back.
    struct Asker : phazite::SongValues::Listener
    {
        explicit Asker (phazite::ProjectContext& c)
            : context (c)
        {
        }

        void clipsChanged (const std::vector<phazite::SongValues::ClipChange>&, const std::vector<phazite::TrackID>&) override
        {
            asksWhileMoving += phazite::findSong (context)->getHistory().isMoving() ? 1 : 0;
            context.tellChangesNow();
        }

        phazite::ProjectContext& context;
        int asksWhileMoving = 0;
    };

    auto song = phazite::createSong();
    const auto track = phazite::getTrackIDs (*song).front();
    phazite::ProjectContext context (phazite::test::getEngineContext());
    setSong (context, song.get());
    View view;
    context.addListener (&view);
    phazite::test::dispatchPendingMessages();
    view.heard.clear();

    // Nothing to tell: nothing told.
    context.tellChangesNow();
    CHECK (view.heard.empty());

    // A clip added: told when asked, its clip named, at the song's version; the turn then has nothing left to tell.
    const auto clip = phazite::insertMidiClip (*song, track, { phazite::test::at (0.0), phazite::test::at (4.0) }, nullptr);
    REQUIRE (clip.isValid());
    CHECK (view.heard.empty());
    context.tellChangesNow();
    REQUIRE (view.heard.size() == 1);
    CHECK (view.heard[0].clips);
    CHECK (view.heard[0].changedClips.named == std::vector { clip });
    CHECK (view.heard[0].version == context.getSongVersion());
    phazite::test::dispatchPendingMessages();
    CHECK (view.heard.size() == 1);

    // A change a view makes as it is told, asked for at once there: it waits for the turn, told after.
    view.heard.clear();
    view.whileTold = [&song, &context, track]
    {
        phazite::renameTrack (*song, track, "Renamed");
        context.tellChangesNow();
    };
    phazite::setTempo (*song, 100.0);
    context.tellChangesNow();
    REQUIRE (view.heard.size() == 1);
    CHECK (view.heard[0].tempo);
    phazite::test::dispatchPendingMessages();
    REQUIRE (view.heard.size() == 2);
    CHECK (view.heard[1].tracks);

    // An Undo: asked as its clips are put back, nothing is told (its other areas need not be back yet); the turn tells it, once.
    {
        const phazite::UndoStep step (*song, "Add Clip");
        REQUIRE (phazite::insertMidiClip (*song, track, { phazite::test::at (8.0), phazite::test::at (12.0) }, nullptr).isValid());
    }

    phazite::test::dispatchPendingMessages();
    view.heard.clear();
    Asker asker (context);
    song->getValues()->addListener (&asker);
    phazite::undo (*song);
    song->getValues()->removeListener (&asker);
    CHECK (asker.asksWhileMoving > 0);
    CHECK (view.heard.empty());
    phazite::test::dispatchPendingMessages();
    REQUIRE (view.heard.size() == 1);
    CHECK (view.heard[0].clips);

    context.removeListener (&view);
    setSong (context, nullptr);
}

TEST_CASE ("Views hear the loop as it plays change: on, off, moved, punched into, and the song's end it follows")
{
    struct View : phazite::ProjectContext::Listener
    {
        void projectChanged() override {}
        void songChanged (const phazite::SongChanges& changes) override { heard.push_back (changes); }

        std::vector<phazite::SongChanges> heard;
    };

    auto song = phazite::createSong();
    const auto track = phazite::getTrackIDs (*song).front();
    phazite::ProjectContext context (phazite::test::getEngineContext());
    setSong (context, song.get());
    View view;
    context.addListener (&view);

    const auto heardLoop = [&view]
    {
        phazite::test::dispatchPendingMessages();
        auto loop = false;

        for (const auto& changes : std::exchange (view.heard, {}))
            loop = loop || changes.loop;

        return loop;
    };

    phazite::loopRange (context, { phazite::test::at (4.0), phazite::test::at (12.0) });
    CHECK (heardLoop());
    phazite::setPunchOn (context, true);
    CHECK (heardLoop());
    phazite::loopRange (context, { phazite::test::at (8.0), phazite::test::at (12.0) });
    CHECK (heardLoop());
    phazite::toggleLoop (context);
    CHECK (heardLoop());

    // Off, another range set aside (Escape puts one back in the middle of a drag), which the rulers show.
    phazite::setLoopState (context, { { phazite::test::at (16.0), phazite::test::at (20.0) }, false, false });
    CHECK (heardLoop());
    phazite::setLoopState (context, { { phazite::test::at (16.0), phazite::test::at (20.0) }, false, false });
    CHECK_FALSE (heardLoop());

    // Where playback starts is the song's own too, and no change of the loop: nothing told at all.
    phazite::setPlayStart (context, phazite::test::at (3.0));
    phazite::test::dispatchPendingMessages();
    CHECK (view.heard.empty());

    // Looping the whole song, a clip that makes it longer moves the loop's end.
    phazite::loopSong (context);
    CHECK (heardLoop());
    phazite::insertMidiClip (*song, track, { phazite::test::at (40.0), phazite::test::at (44.0) }, nullptr);
    CHECK (heardLoop());

    // The loop alone moves no version of the song: nothing a view keeps by the version depends on it, which stays the view's.
    const auto before = context.getSongVersion();
    phazite::loopRange (context, { phazite::test::at (16.0), phazite::test::at (20.0) });
    phazite::test::dispatchPendingMessages();
    REQUIRE (view.heard.size() == 1);
    CHECK (view.heard[0].isLoopAlone());
    CHECK (view.heard[0].version == before);
    CHECK (context.getSongVersion() == before);

    context.removeListener (&view);
    setSong (context, nullptr);
}

TEST_CASE ("Each group of the song's changes, set alone, is a change told, and the loop's alone is the loop alone")
{
    // Every member named, so that one added to SongChanges fails to compile here until it is named; each group is then set
    // alone below, so that any() and isLoopAlone() must name it.
    phazite::SongChanges changes;
    [[maybe_unused]] auto& [tracks, devices, clips, automation, modulation, sections, chords, tempo, view, notes, midiLinks, loop, version,
                            changedClips, clipTracks, deviceChannels, changedTracks, changedCurves, changedModulators, modulatorChannels,
                            changedSections] = changes;
    CHECK_FALSE (changes.any());

    for (auto* group :
         { &tracks, &devices, &clips, &automation, &modulation, &sections, &chords, &tempo, &view, &notes, &midiLinks, &loop })
    {
        *group = true;
        CHECK (changes.any());
        CHECK (changes.isLoopAlone() == (group == &loop));
        *group = false;
    }

    CHECK_FALSE (changes.any());
}
