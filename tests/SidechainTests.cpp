// SPDX-License-Identifier: AGPL-3.0-or-later
// Sidechains (song/mixer/internal/Sidechain.h): which tracks a device can listen to, and why not the others, picking one as an
// undo step (a compressor as it was made starting to duck in it, a vocoder playing it as its carrier), Duck Under,
// forgetting a deleted source, the source's sound reaching the device as the song plays, a multiband's band ducking under
// it, and a device's sound waiting for a key that comes later than it.
#include "EnginePlayback.h"
#include "RenderHarness.h"
#include "SongCheck.h"
#include "TestClips.h"
#include "TestDeviceValues.h"
#include "TestDevices.h"
#include "TestEngine.h"
#include "TestHelpers.h"
#include "TestSong.h"
#include "TestSongTrees.h"
#include "TestTracks.h"
#include "UndoCheck.h"
#include "devices/drums/DrumSampler.h"
#include "devices/dynamics/Compressor.h"
#include "devices/dynamics/Multiband.h"
#include "devices/eq/Equalizer.h"
#include "devices/vocoder/Vocoder.h"
#include "engine/core/Engine.h"
#include "player/engine/internal/EngineContext.h"
#include "player/playback/internal/PlaybackHost.h"
#include "player/playback/internal/PlaybackSession.h"
#include "song/arrangement/internal/Tracks.h"
#include "song/automation/AutomationModel.h"
#include "song/base/internal/Schema.h"
#include "song/commands/internal/Undo.h"
#include "song/devices/internal/DrumKit.h"
#include "song/devices/internal/Parameters.h"
#include "song/mixer/MixerModel.h"
#include "song/mixer/internal/Buses.h"
#include "song/mixer/internal/Containers.h"
#include "song/mixer/internal/Mixer.h"
#include "song/mixer/internal/Sidechain.h"
#include "song/presets/internal/Presets.h"
#include "song/project/internal/Project.h"
#include "song/project/internal/ProjectContext.h"

#include <algorithm>
#include <cmath>
#include <string>

using phazite::DeviceID;
using phazite::TrackID;
using phazite::test::TestGain;
using phazite::test::TestSidechain;
using phazite::test::TestTone;

namespace
{
// A song with three tracks: Kick, Bass and Keys.
struct Song
{
    Song()
    {
        const auto tracks = phazite::ensureTracks (*song, 3);
        kick = tracks[0];
        bass = tracks[1];
        keys = tracks[2];
        phazite::setTrackName (*song, kick, "Kick");
        phazite::setTrackName (*song, bass, "Bass");
        phazite::setTrackName (*song, keys, "Keys");
    }

    // Adds a test device of that type to a track's chain.
    DeviceID add (TrackID track, const char* type) { return phazite::test::addTestDevice (*song, track, type); }

    // Adds Phazite's compressor at the end of a track's chain.
    DeviceID addCompressor (TrackID track)
    {
        const auto id = phazite::test::addOwnDevice (*song, track, phazite::devices::Compressor::typeID);
        REQUIRE (id.isValid());
        return id;
    }

    phazite::Song::Ptr song = phazite::createSong();
    TrackID kick, bass, keys;
};

// Renders the song's first two seconds through Phazite's engine, as they sound with its tracks muted or not, and returns
// their peak level.
float renderPeak (phazite::Song& song)
{
    const auto audio = phazite::renderWithOwnEngine (song, 2 * 44100, 44100.0, 512);
    return audio.getMagnitude (0, audio.getNumSamples());
}
} // namespace

TEST_CASE ("A device's sidechain can listen to any track whose sound doesn't come from the device's own")
{
    Song song;
    auto& model = *song.song;
    const auto ducker = song.add (song.bass, TestSidechain::typeID);
    CHECK (phazite::hasSidechain (model, ducker));
    CHECK_FALSE (phazite::hasSidechain (model, song.add (song.keys, TestGain::typeID)));
    CHECK (phazite::getSidechainSources (model, ducker) == std::vector<TrackID> { song.kick, song.keys });

    // A track the bass sends to, and a track with a device that listens to the bass, would make loops.
    const auto reverbTrack = phazite::insertTrack (model, {}, nullptr);
    REQUIRE (reverbTrack.isValid());
    REQUIRE (phazite::addSend (model, song.bass, reverbTrack, false).isValid());
    phazite::setSidechainSource (model, song.add (song.keys, TestSidechain::typeID), song.bass);
    CHECK (phazite::getSidechainSources (model, ducker) == std::vector<TrackID> { song.kick });

    // A device on a bus can listen to the tracks inside it, whose sound doesn't come from the bus, but the bass can't
    // listen to the bus's sound, which comes from the bass.
    const auto folder = phazite::groupIntoFolder (model, { song.bass }, nullptr);
    REQUIRE (folder.isValid());
    phazite::setMixedAsBus (model, folder, true);
    const auto onBus = song.add (folder, TestSidechain::typeID);
    CHECK (phazite::getSidechainSources (model, onBus) == std::vector<TrackID> { song.kick, song.bass, song.keys, reverbTrack });
}

TEST_CASE ("Picking a sidechain's source is one undo step, and deleting the source forgets it")
{
    namespace schema = phazite::schema;
    Song song;
    auto& model = *song.song;
    const auto ducker = song.add (song.bass, TestSidechain::typeID);
    auto& history = model.getHistory();
    CHECK_FALSE (phazite::getSidechainSource (model, ducker).isValid());

    phazite::setSidechainSource (model, ducker, song.kick);
    CHECK (phazite::getSidechainSource (model, ducker) == song.kick);
    CHECK (history.getUndoName() == juce::String ("Sidechain from Kick"));

    // Its own track would make a loop, so nothing changes.
    phazite::setSidechainSource (model, ducker, song.bass);
    CHECK (phazite::getSidechainSource (model, ducker) == song.kick);

    phazite::setSidechainSource (model, ducker, TrackID());
    CHECK_FALSE (phazite::getSidechainSource (model, ducker).isValid());
    CHECK (history.getUndoName() == juce::String ("Turn Sidechain Off"));
    phazite::undo (model);
    CHECK (phazite::getSidechainSource (model, ducker) == song.kick);

    // Deleting the kick turns the sidechain off in the same step; undoing it brings both back.
    {
        const phazite::UndoStep step (model, "Delete Kick");
        phazite::deleteTracks (model, { song.kick }, nullptr);
    }

    CHECK_FALSE (phazite::getSidechainSource (model, ducker).isValid());
    CHECK_FALSE (phazite::test::copyDevice (model, ducker).hasProperty (schema::deviceSidechain));

    phazite::undo (model);
    const auto restored = phazite::getSidechainSource (model, ducker);
    REQUIRE (restored.isValid());
    CHECK (phazite::getTrackName (model, restored) == juce::String ("Kick"));
}

TEST_CASE ("A device's sidechain is the song's, by the track's ID, which a song made from its state alone keeps")
{
    namespace schema = phazite::schema;
    Song song;
    auto& model = *song.song;
    const auto compressor = song.addCompressor (song.bass);
    phazite::setSidechainSource (model, compressor, song.kick);

    // The track it listens to, by its ID (Schema.h: deviceSidechain).
    const auto element = [&model, compressor] { return phazite::test::copyDevice (model, compressor); };
    CHECK ((juce::int64) element()[schema::deviceSidechain] == (juce::int64) song.kick.getRaw());

    // Made again from the song's state alone, it listens to the kick.
    {
        const auto copy = phazite::makeSong (phazite::test::copyWholeSong (model));
        REQUIRE (copy != nullptr);
        CHECK (phazite::getSidechainSource (*copy, compressor) == song.kick);
    }

    // Turned off, the song's goes.
    phazite::setSidechainSource (model, compressor, TrackID());
    CHECK_FALSE (element().hasProperty (schema::deviceSidechain));
    CHECK_FALSE (phazite::getSidechainSource (model, compressor).isValid());
}

TEST_CASE ("A sidechain's source reaches the device as the song plays, muted or not")
{
    Song song;
    auto& model = *song.song;

    // The kick plays a steady level, and the bass plays what its sidechain hears.
    song.add (song.kick, TestTone::typeID);
    using phazite::test::at, phazite::test::lasting;
    const auto clip = phazite::test::addMidiClip (model, song.kick, { at (0.0), at (4.0) }, "Notes");
    REQUIRE (clip.isValid());
    phazite::test::addMidiNote (model, clip, 60, at (0.0), lasting (4.0), 64);
    const auto ducker = song.add (song.bass, TestSidechain::typeID);

    const auto kickAlone = renderPeak (model); // the bass's sidechain hears nothing yet
    CHECK (kickAlone > 0.1f);

    phazite::setTrackMuted (model, song.kick, true);
    CHECK (renderPeak (model) < 1.0e-4f);

    // A muted kick still feeds the sidechain, the way a "ghost" kick ducks a bass.
    phazite::setSidechainSource (model, ducker, song.kick);
    CHECK (renderPeak (model) > 0.5f * kickAlone);
}

TEST_CASE ("A bus can be a sidechain's key, but not for a device on a track in it; a bus made a plain folder lets go of its listeners")
{
    namespace schema = phazite::schema;
    Song song;
    auto& model = *song.song;
    const auto drums = phazite::groupIntoFolder (model, { song.kick }, nullptr);
    REQUIRE (drums.isValid());
    phazite::setTrackName (model, drums, "Drums");
    phazite::setMixedAsBus (model, drums, true);

    // The bass can listen to the drums' bus, which mixes the kick; the kick can't, since the bus's sound comes from it.
    const auto ducker = song.add (song.bass, TestSidechain::typeID);
    CHECK (phazite::getSidechainSources (model, ducker) == std::vector<TrackID> { drums, song.kick, song.keys });
    const auto onKick = song.add (song.kick, TestSidechain::typeID);
    CHECK (phazite::getSidechainSources (model, onKick) == std::vector<TrackID> { song.bass, song.keys });

    const auto kickChoices = phazite::describeSidechainChoices (model, onKick);
    REQUIRE (kickChoices.size() == 3);
    CHECK (kickChoices[0].name == juce::String ("Drums"));
    CHECK (kickChoices[0].whyNot == juce::String ("its sound comes from Kick"));

    phazite::setSidechainSource (model, ducker, drums);
    CHECK (phazite::getSidechainSource (model, ducker) == drums);
    CHECK (model.getHistory().getUndoName() == juce::String ("Sidechain from Drums"));
    CHECK (phazite::describeSidechainSource (model, ducker).name == juce::String ("Drums"));

    // A plain folder only scales its tracks, with no sound of its own to hear: made one, the bus's listeners hear the sound
    // passing through them again, in the same step, and it is offered greyed, saying why.
    phazite::setMixedAsBus (model, drums, false);
    CHECK_FALSE (phazite::getSidechainSource (model, ducker).isValid());
    CHECK_FALSE (phazite::test::copyDevice (model, ducker).hasProperty (schema::deviceSidechain));
    CHECK (phazite::getSidechainSources (model, ducker) == std::vector<TrackID> { song.kick, song.keys });

    const auto choices = phazite::describeSidechainChoices (model, ducker);
    REQUIRE (choices.size() == 3);
    CHECK (choices[0].name == juce::String ("Drums"));
    CHECK (choices[0].whyNot == juce::String ("a plain folder: mix it as a bus to listen to it"));
    CHECK (phazite::duckUnder (model, song.keys, drums) == DeviceID());

    phazite::undo (model);
    CHECK (phazite::isBus (model, drums));
    CHECK (phazite::getSidechainSource (model, ducker) == drums);
}

TEST_CASE ("A change that would make a sidechain a loop turns it off in the same step: a track moved into the bus it listens to")
{
    Song song;
    auto& model = *song.song;
    const auto drums = phazite::groupIntoFolder (model, { song.kick }, nullptr);
    REQUIRE (drums.isValid());
    phazite::setMixedAsBus (model, drums, true);
    const auto ducker = song.add (song.bass, TestSidechain::typeID);
    phazite::setSidechainSource (model, ducker, drums);
    REQUIRE (phazite::getSidechainSource (model, ducker) == drums);

    // The bass into the drums' bus: the bus's sound would come from the bass, which listens to it.
    {
        const phazite::UndoStep step (model, "Move Track");
        phazite::moveTrackIntoFolder (model, song.bass, drums);
    }

    CHECK (phazite::getParentFolder (model, song.bass) == drums);
    CHECK_FALSE (phazite::getSidechainSource (model, ducker).isValid());
    phazite::undo (model);
    CHECK_FALSE (phazite::getParentFolder (model, song.bass).isValid());
    CHECK (phazite::getSidechainSource (model, ducker) == drums);

    // The bus ungrouped: what listened to it listens to none, its tracks staying.
    {
        const phazite::UndoStep step (model, "Ungroup");
        phazite::ungroupFolder (model, drums);
    }

    CHECK_FALSE (phazite::getSidechainSource (model, ducker).isValid());
    CHECK_FALSE (phazite::test::copyDevice (model, ducker).hasProperty (phazite::schema::deviceSidechain));
    phazite::undo (model);
    CHECK (phazite::getSidechainSource (model, ducker) == drums);

    // A send from the keys to the track their sidechain listens to.
    const auto reverb = phazite::insertTrack (model, {}, nullptr);
    REQUIRE (reverb.isValid());
    const auto onKeys = song.add (song.keys, TestSidechain::typeID);
    phazite::setSidechainSource (model, onKeys, reverb);
    REQUIRE (phazite::getSidechainSource (model, onKeys) == reverb);

    {
        const phazite::UndoStep step (model, "Add Send");
        REQUIRE (phazite::addSend (model, song.keys, reverb, false).isValid());
    }

    CHECK_FALSE (phazite::getSidechainSource (model, onKeys).isValid());
    CHECK (phazite::getSidechainSource (model, ducker) == drums); // no loop
    phazite::undo (model);
    CHECK (phazite::getSidechainSource (model, onKeys) == reverb);
}

TEST_CASE ("A bus's sound reaches a sidechain that listens to it as the song plays")
{
    Song song;
    auto& model = *song.song;
    const auto drums = phazite::groupIntoFolder (model, { song.kick }, nullptr);
    REQUIRE (drums.isValid());
    phazite::setMixedAsBus (model, drums, true);

    // The kick plays a steady level through its bus, and the bass plays what its sidechain hears: the bus's sound, lined up
    // with it, so that the two add up.
    song.add (song.kick, TestTone::typeID);
    using phazite::test::at, phazite::test::lasting;
    const auto clip = phazite::test::addMidiClip (model, song.kick, { at (0.0), at (4.0) }, "Notes");
    REQUIRE (clip.isValid());
    phazite::test::addMidiNote (model, clip, 60, at (0.0), lasting (4.0), 64);
    const auto ducker = song.add (song.bass, TestSidechain::typeID);

    const auto drumsAlone = renderPeak (model);
    CHECK (drumsAlone > 0.1f);

    phazite::setSidechainSource (model, ducker, drums);
    CHECK (renderPeak (model) == doctest::Approx (2.0f * drumsAlone).epsilon (0.01));
}

TEST_CASE ("A sidechain's choices name every track but the device's own, in their colours, and why one would make a loop")
{
    Song song;
    auto& model = *song.song;
    const auto ducker = song.add (song.bass, TestSidechain::typeID);
    phazite::setSidechainSource (model, song.add (song.keys, TestSidechain::typeID), song.bass); // the keys' sound comes from the bass

    const auto choices = phazite::describeSidechainChoices (model, ducker);
    REQUIRE (choices.size() == 2);
    CHECK (choices[0].name == juce::String ("Kick"));
    CHECK (choices[0].whyNot.isEmpty());
    CHECK (choices[1].name == juce::String ("Keys"));
    CHECK (choices[1].whyNot == juce::String ("its sound comes from Bass"));
    CHECK (choices[0].colour == phazite::getTrackColour (model, song.kick, 0));

    // As the mixer shows the device: what it listens to.
    CHECK_FALSE (phazite::describeSidechainSource (model, ducker).track.isValid());
    phazite::setSidechainSource (model, ducker, song.kick);
    CHECK (phazite::describeSidechainSource (model, ducker).name == juce::String ("Kick"));

    // A device with no sidechain has no choices.
    CHECK (phazite::describeSidechainChoices (model, song.add (song.keys, TestGain::typeID)).empty());
}

TEST_CASE ("A device in a container has a sidechain as on its channel: picked in one step, kept as it is grouped, moved to another "
           "chain, its chain duplicated and its container ungrouped")
{
    Song song;
    auto& model = *song.song;
    const auto ducker = song.add (song.bass, TestSidechain::typeID);
    phazite::setSidechainSource (model, ducker, song.kick);
    phazite::test::UndoCheck undo (model);

    // Grouped: on the same channel, it hears what it heard.
    DeviceID container;
    undo.check ("Group into Container",
                [&]
                {
                    const phazite::UndoStep step (model, "Group into Container");
                    container = phazite::groupIntoContainer (model, { ducker });
                });
    REQUIRE (container.isValid());
    REQUIRE (phazite::findContainerOf (model, ducker) == container);
    CHECK (phazite::hasSidechain (model, ducker));
    CHECK (phazite::getSidechainSource (model, ducker) == song.kick);

    // Picked anew inside, one step as outside; its own track refused, as outside.
    undo.check ("Sidechain from Keys", [&] { phazite::setSidechainSource (model, ducker, song.keys); });
    CHECK (model.getHistory().getUndoName() == juce::String ("Sidechain from Keys"));
    CHECK (phazite::getSidechainSource (model, ducker) == song.keys);
    CHECK (phazite::getSidechainSources (model, ducker) == std::vector<TrackID> { song.kick, song.keys });
    phazite::setSidechainSource (model, ducker, song.bass);
    CHECK (phazite::getSidechainSource (model, ducker) == song.keys);

    // Its chain duplicated: the copy hears what it hears.
    DeviceID copiedChain;
    undo.check ("Duplicate Chain",
                [&]
                {
                    const phazite::UndoStep step (model, "Duplicate Chain");
                    copiedChain = phazite::duplicateChain (model, phazite::getChains (model, container).front());
                });
    REQUIRE (copiedChain.isValid());
    const auto copies = phazite::getChainDevices (model, copiedChain);
    REQUIRE (copies.size() == 1);
    CHECK (copies.front() != ducker);
    CHECK (phazite::getSidechainSource (model, copies.front()) == song.keys);

    // Moved into the other chain, then its container, of one chain again, ungrouped: both on the bass's channel, hearing
    // the keys still.
    undo.check ("Move to Chain",
                [&]
                {
                    const phazite::UndoStep step (model, "Move to Chain");
                    REQUIRE (phazite::moveToChain (model, ducker, copiedChain) == ducker);
                });
    CHECK (phazite::findChainOf (model, ducker) == copiedChain);
    CHECK (phazite::getSidechainSource (model, ducker) == song.keys);

    undo.check ("Remove Chain",
                [&]
                {
                    const phazite::UndoStep step (model, "Remove Chain");
                    phazite::removeChain (model, phazite::getChains (model, container).front());
                });
    REQUIRE (phazite::canUngroupContainer (model, container));
    undo.check ("Ungroup",
                [&]
                {
                    const phazite::UndoStep step (model, "Ungroup");
                    phazite::ungroupContainer (model, container);
                });
    CHECK_FALSE (phazite::findContainerOf (model, ducker).isValid());
    CHECK (phazite::getSidechainSource (model, ducker) == song.keys);
    CHECK (phazite::getSidechainSource (model, copies.front()) == song.keys);
    undo.walkBackAndForth();
}

TEST_CASE ("A track duplicated with a device in a container that listens to a key: its copy listens to the same key, as a "
           "channel device's copy does, or to the key's copy where a folder holding both is duplicated")
{
    // The bass with two devices listening to the kick, one on its channel and one in a container (Mixer.cpp:
    // copyChannelDevices(), which names a copied key by its copy and keeps any other).
    Song song;
    auto& model = *song.song;
    const auto onChannel = song.add (song.bass, TestSidechain::typeID);
    const auto inside = song.add (song.bass, TestSidechain::typeID);
    phazite::setSidechainSource (model, onChannel, song.kick);
    phazite::setSidechainSource (model, inside, song.kick);
    DeviceID container;
    {
        const phazite::UndoStep step (model, "Group into Container");
        container = phazite::groupIntoContainer (model, { inside });
    }
    REQUIRE (container.isValid());
    phazite::test::UndoCheck undo (model);

    // A copy's two listeners: the one on its channel, and the one in its container's chain.
    const auto listenersOf = [&model] (TrackID copy)
    {
        const auto devices = phazite::getDevices (model, copy);
        REQUIRE (devices.size() == 2);
        const auto chains = phazite::getChains (model, devices[1]);
        REQUIRE (chains.size() == 1);
        const auto inChain = phazite::getChainDevices (model, chains.front());
        REQUIRE (inChain.size() == 1);
        return std::pair { phazite::getSidechainSource (model, devices[0]), phazite::getSidechainSource (model, inChain.front()) };
    };

    // The bass alone: both copies listen to the kick, as their originals do.
    std::vector<TrackID> copies;
    undo.check ("Duplicate Track",
                [&]
                {
                    const phazite::UndoStep step (model, "Duplicate Track");
                    copies = phazite::duplicateTracks (model, { song.bass }, nullptr);
                });
    REQUIRE (copies.size() == 1);
    CHECK (listenersOf (copies.front()) == std::pair { song.kick, song.kick });
    CHECK (listenersOf (song.bass) == std::pair { song.kick, song.kick });

    // The kick and the bass side by side: each is copied alone, after its original, so both of the bass's copy listen to
    // the kick, as before.
    undo.check ("Duplicate Tracks",
                [&]
                {
                    const phazite::UndoStep step (model, "Duplicate Tracks");
                    copies = phazite::duplicateTracks (model, { song.kick, song.bass }, nullptr);
                });
    REQUIRE (copies.size() == 2);
    CHECK (listenersOf (copies[1]) == std::pair { song.kick, song.kick });

    // A folder holding both, copied whole: both of the bass's copy listen to the kick's copy inside the folder's copy.
    TrackID folder;
    undo.check ("Group into Folder",
                [&]
                {
                    const phazite::UndoStep step (model, "Group into Folder");
                    folder = phazite::groupIntoFolder (model, { song.kick, song.bass }, nullptr);
                });
    REQUIRE (folder.isValid());
    undo.check ("Duplicate Track",
                [&]
                {
                    const phazite::UndoStep step (model, "Duplicate Track");
                    copies = phazite::duplicateTracks (model, { folder }, nullptr);
                });
    REQUIRE (copies.size() == 1);
    const auto inCopy = phazite::getTracksInFolder (model, copies.front());
    REQUIRE (inCopy.size() == 2);
    CHECK (inCopy[0] != song.kick);
    CHECK (listenersOf (inCopy[1]) == std::pair { inCopy[0], inCopy[0] });
    CHECK (listenersOf (song.bass) == std::pair { song.kick, song.kick });
    phazite::test::checkSong (model);
    undo.walkBackAndForth();
}

TEST_CASE ("A device that listens to a key, in a container or on its channel, taken to another song by a preset of it, of its "
           "container or of its track, listens to nothing there, though a track there has the key's ID")
{
    // A preset is how a device or a track goes from one project to another (the clipboard holds clips and notes, and another
    // project empties it): it holds no sidechain (Presets.cpp: describeDevice()), which names a track of its song by its ID.
    Song song;
    auto& model = *song.song;
    const auto onChannel = song.addCompressor (song.bass);
    const auto inside = song.addCompressor (song.bass);
    phazite::setSidechainSource (model, onChannel, song.kick);
    phazite::setSidechainSource (model, inside, song.kick);
    DeviceID container;
    {
        const phazite::UndoStep step (model, "Group into Container");
        container = phazite::groupIntoContainer (model, { inside });
    }
    REQUIRE (container.isValid());
    REQUIRE (phazite::getSidechainSource (model, inside) == song.kick);

    const auto devicePreset = phazite::makeDevicePreset (model, onChannel);
    const auto containerPreset = phazite::makeDevicePreset (model, container);
    const auto trackPreset = phazite::makeTrackPreset (model, song.bass);
    REQUIRE_FALSE (devicePreset.isVoid());
    REQUIRE_FALSE (containerPreset.isVoid());
    REQUIRE_FALSE (trackPreset.isVoid());

    // Another song, made as this one was: its kick has the same ID, which a sidechain carried over would name.
    Song other;
    auto& otherModel = *other.song;
    REQUIRE (other.kick == song.kick);
    phazite::test::UndoCheck undo (otherModel);

    // The devices a container holds in its chains.
    const auto chainDevicesOf = [&otherModel] (DeviceID made)
    {
        std::vector<DeviceID> devices;

        for (const auto chain : phazite::getChains (otherModel, made))
            for (const auto device : phazite::getChainDevices (otherModel, chain))
                devices.push_back (device);

        return devices;
    };

    // The channel device's preset, and the container's, on the other song's bass.
    DeviceID fromDevice, fromContainer;
    undo.check ("Add Device",
                [&]
                {
                    const phazite::UndoStep step (otherModel, "Add Device");
                    fromDevice = phazite::addDeviceFromPreset (otherModel, {}, other.bass, devicePreset, nullptr);
                    fromContainer = phazite::addDeviceFromPreset (otherModel, {}, other.bass, containerPreset, nullptr);
                });
    REQUIRE (fromDevice.isValid());
    REQUIRE (fromContainer.isValid());
    CHECK_FALSE (phazite::getSidechainSource (otherModel, fromDevice).isValid());
    const auto inContainer = chainDevicesOf (fromContainer);
    REQUIRE (inContainer.size() == 1);
    CHECK_FALSE (phazite::getSidechainSource (otherModel, inContainer.front()).isValid());

    // The track's preset: a new track with both, neither listening to anything.
    TrackID added;
    undo.check ("Add Track",
                [&]
                {
                    const phazite::UndoStep step (otherModel, "Add Track");
                    added = phazite::addTrackFromPreset (otherModel, {}, other.keys, trackPreset, nullptr);
                });
    REQUIRE (added.isValid());
    const auto devices = phazite::getDevices (otherModel, added);
    REQUIRE (devices.size() == 2);
    CHECK_FALSE (phazite::getSidechainSource (otherModel, devices[0]).isValid());
    const auto inAddedContainer = chainDevicesOf (devices[1]);
    REQUIRE (inAddedContainer.size() == 1);
    CHECK_FALSE (phazite::getSidechainSource (otherModel, inAddedContainer.front()).isValid());
    phazite::test::checkSong (otherModel);
    undo.walkBackAndForth();

    // The song the presets came from keeps its own two listening to its kick.
    CHECK (phazite::getSidechainSource (model, onChannel) == song.kick);
    CHECK (phazite::getSidechainSource (model, inside) == song.kick);
}

TEST_CASE ("A sidechain of a device in a container makes and refuses loops as one on its channel, and is turned off in the step "
           "that would make one")
{
    namespace schema = phazite::schema;
    Song song;
    auto& model = *song.song;

    // The keys' device, in a container, listens to the bass: the keys' sound comes from the bass, which the bass's own
    // device, in a container too, can't listen to.
    const auto onKeys = song.add (song.keys, TestSidechain::typeID);
    const auto ducker = song.add (song.bass, TestSidechain::typeID);

    for (const auto device : { onKeys, ducker })
    {
        const phazite::UndoStep step (model, "Group into Container");
        REQUIRE (phazite::groupIntoContainer (model, { device }).isValid());
    }

    phazite::setSidechainSource (model, onKeys, song.bass);
    REQUIRE (phazite::getSidechainSource (model, onKeys) == song.bass);
    CHECK (phazite::getSidechainSources (model, ducker) == std::vector<TrackID> { song.kick });
    const auto choices = phazite::describeSidechainChoices (model, ducker);
    REQUIRE (choices.size() == 2);
    CHECK (choices[1].name == juce::String ("Keys"));
    CHECK (choices[1].whyNot == juce::String ("its sound comes from Bass"));
    phazite::setSidechainSource (model, ducker, song.keys);
    CHECK_FALSE (phazite::getSidechainSource (model, ducker).isValid());

    // A bus listened to from inside a container: the bass moved into it turns the sidechain off in that step.
    const auto drums = phazite::groupIntoFolder (model, { song.kick }, nullptr);
    REQUIRE (drums.isValid());
    phazite::setMixedAsBus (model, drums, true);
    phazite::setSidechainSource (model, ducker, drums);
    REQUIRE (phazite::getSidechainSource (model, ducker) == drums);
    phazite::test::UndoCheck undo (model);
    undo.check ("Move Track",
                [&]
                {
                    const phazite::UndoStep step (model, "Move Track");
                    phazite::moveTrackIntoFolder (model, song.bass, drums);
                });
    CHECK_FALSE (phazite::getSidechainSource (model, ducker).isValid());
    CHECK_FALSE (phazite::test::copyDevice (model, ducker).hasProperty (schema::deviceSidechain));
    phazite::undo (model);
    REQUIRE (phazite::getSidechainSource (model, ducker) == drums);

    // The bus made a plain folder lets go of it; the bus deleted too.
    undo.check ("Mix as Bus", [&] { phazite::setMixedAsBus (model, drums, false); });
    CHECK_FALSE (phazite::getSidechainSource (model, ducker).isValid());
    phazite::undo (model);
    REQUIRE (phazite::getSidechainSource (model, ducker) == drums);
    undo.check ("Delete Track",
                [&]
                {
                    const phazite::UndoStep step (model, "Delete Track");
                    phazite::deleteTracks (model, { drums }, nullptr);
                });
    CHECK_FALSE (phazite::getSidechainSource (model, ducker).isValid());
    phazite::undo (model);
    REQUIRE (phazite::getSidechainSource (model, ducker) == drums);

    // A send from the keys to a track that the keys' device in its container listens to.
    const auto reverb = phazite::insertTrack (model, {}, nullptr);
    REQUIRE (reverb.isValid());
    phazite::setSidechainSource (model, onKeys, reverb);
    REQUIRE (phazite::getSidechainSource (model, onKeys) == reverb);
    undo.check ("Add Send",
                [&]
                {
                    const phazite::UndoStep step (model, "Add Send");
                    REQUIRE (phazite::addSend (model, song.keys, reverb, false).isValid());
                });
    CHECK_FALSE (phazite::getSidechainSource (model, onKeys).isValid());
    CHECK (phazite::getSidechainSource (model, ducker) == drums);
    undo.walkBackAndForth();
}

TEST_CASE ("A song opened keeps the sidechain of a device in a container, and cuts a loop made through one")
{
    namespace schema = phazite::schema;
    Song song;
    auto& model = *song.song;
    const auto ducker = song.add (song.bass, TestSidechain::typeID);
    {
        const phazite::UndoStep step (model, "Group into Container");
        REQUIRE (phazite::groupIntoContainer (model, { ducker }).isValid());
    }
    phazite::setSidechainSource (model, ducker, song.keys);

    {
        const auto opened = phazite::makeSong (phazite::test::copyWholeSong (model));
        REQUIRE (opened != nullptr);
        CHECK (phazite::getSidechainSource (*opened, ducker) == song.keys);
        phazite::test::checkSong (*opened);
    }

    // A device on the keys listening to the bass, written into the file as another program could: the bass's device in its
    // container hears the keys, whose sound would then come from the bass. The loader cuts the loop at the first of the two
    // in the song's order, the bass's, as the model would.
    const auto onKeys = song.add (song.keys, TestSidechain::typeID);
    const auto opened = phazite::makeSong (phazite::test::copyWholeSongWithDeviceEdited (
        model, onKeys,
        [&song] (juce::ValueTree& device) { device.setProperty (schema::deviceSidechain, (juce::int64) song.bass.getRaw(), nullptr); }));
    REQUIRE (opened != nullptr);
    CHECK_FALSE (phazite::getSidechainSource (*opened, ducker).isValid());
    CHECK (phazite::getSidechainSource (*opened, onKeys) == song.bass);
    phazite::test::checkSong (*opened);
}

TEST_CASE ("Phazite's compressor ducks under the key chosen for it, set up to duck if still as it was made, in the same undo step")
{
    using phazite::devices::Compressor;
    Song song;
    auto& model = *song.song;
    const auto valueOf = [&model] (DeviceID device, const char* id)
    { return phazite::getValueSetByHand (model, phazite::ParameterRef { device, id }); };
    const auto duckMode = (float) Compressor::Mode::duck, compressMode = (float) Compressor::Mode::compress;

    // On the bass, from the kick: it pumps, from -14 dB, 14 dB down, in 1 ms, held 120 ms from the hit and back in a straight
    // line over 80 ms; the key whole, as the kick plays no drum sampler; its curve as it was, for when it compresses.
    const auto compressor = song.addCompressor (song.bass);
    model.getHistory().clear();
    phazite::setSidechainSource (model, compressor, song.kick);
    CHECK (valueOf (compressor, "mode") == doctest::Approx (duckMode));

    for (const auto& [id, expected] : { std::pair ("threshold", -14.0f), std::pair ("depth", 14.0f), std::pair ("attack", 1.0f),
                                        std::pair ("hold", 120.0f), std::pair ("release", 80.0f), std::pair ("releaseCurve", 0.0f),
                                        std::pair ("keyLowCut", 20.0f), std::pair ("keyHighCut", 20000.0f) })
    {
        CAPTURE (id);
        CHECK (valueOf (compressor, id) == doctest::Approx (expected));
    }

    CHECK (valueOf (compressor, "point2X") == doctest::Approx (phazite::devices::curves::axisForDecibels (-18.0f)).epsilon (1.0e-5));
    CHECK (model.getHistory().getUndoName() == juce::String ("Sidechain from Kick"));

    // One step: undo puts back the source, the mode and the settings.
    phazite::undo (model);
    CHECK_FALSE (phazite::getSidechainSource (model, compressor).isValid());
    CHECK (valueOf (compressor, "mode") == doctest::Approx (compressMode));
    CHECK (valueOf (compressor, "attack") == doctest::Approx (10.0f));
    CHECK (valueOf (compressor, "release") == doctest::Approx (120.0f));

    // Its Duck tab clicked first, as its editor's key picker is on Duck's page: still set up to duck as the key is chosen.
    {
        const phazite::UndoStep step (model, "Change Mode");
        phazite::setValueSetByHand (model, phazite::ParameterRef { compressor, "mode" }, duckMode);
    }

    phazite::setSidechainSource (model, compressor, song.kick);
    CHECK (valueOf (compressor, "attack") == doctest::Approx (1.0f));
    phazite::undo (model);
    phazite::undo (model);

    // A compressor already set its own way keeps its settings and its mode: compressing, it compresses as the key says (a
    // keyed compressor). One undo step either way, exact.
    {
        const phazite::UndoStep step (model, "Change Attack");
        phazite::setValueSetByHand (model, phazite::ParameterRef { compressor, "attack" }, 2.0f);
    }

    {
        phazite::test::UndoCheck undo (model);
        undo.check ("Sidechain from Kick", [&] { phazite::setSidechainSource (model, compressor, song.kick); });
    }

    CHECK (phazite::getSidechainSource (model, compressor) == song.kick);
    CHECK (valueOf (compressor, "mode") == doctest::Approx (compressMode));
    CHECK (valueOf (compressor, "attack") == doctest::Approx (2.0f));
    CHECK (valueOf (compressor, "release") == doctest::Approx (120.0f));
    CHECK (phazite::hearsSidechain (model, compressor)); // keyed

    // Listening to none again, it hears its own sound, as it was set.
    phazite::setSidechainSource (model, compressor, {});
    CHECK (valueOf (compressor, "mode") == doctest::Approx (compressMode));

    // As made, the step that sets it to duck is exact too.
    {
        const auto asMade = song.addCompressor (song.keys);
        phazite::test::UndoCheck undo (model);
        undo.check ("Sidechain from Kick", [&] { phazite::setSidechainSource (model, asMade, song.kick); });
        CHECK (valueOf (asMade, "mode") == doctest::Approx (duckMode));
    }

    // A source that plays a drum sampler: only its kick's body, from 60 to 150 Hz, so that the kick ducks the keys, its long boom
    // doesn't hold them down, and the snare, clap and hats don't.
    phazite::test::setOwnInstrument (model, song.kick, phazite::devices::DrumSampler::typeID);
    const auto onKeys = song.addCompressor (song.keys);
    phazite::setSidechainSource (model, onKeys, song.kick);
    CHECK (valueOf (onKeys, "keyLowCut") == doctest::Approx (60.0f));
    CHECK (valueOf (onKeys, "keyHighCut") == doctest::Approx (150.0f));
}

TEST_CASE ("Phazite's compressor hears its key while it compresses or ducks: shaping transients, the mixer shows no key, which it keeps")
{
    using phazite::devices::Compressor;
    phazite::test::TestSong song;
    const auto bass = song.firstTrack;
    song.rename (bass, "Bass");
    const auto kick = song.addTrack ("Kick");
    const auto compressor = phazite::duckUnder (song.context, bass, kick);
    REQUIRE (compressor.isValid());

    // A context's listener, which the mixer's strips are, told what changed.
    struct Changes : phazite::ProjectContext::Listener
    {
        void projectChanged() override {}
        void songChanged (const phazite::SongChanges& changes) override { devices = devices || changes.devices; }
        bool devices = false;
    } changes;

    song.context.addListener (&changes);
    const juce::ScopeGuard stopListening { [&song, &changes] { song.context.removeListener (&changes); } };
    phazite::test::dispatchPendingMessages();
    changes.devices = false;

    const auto slot = [&song, bass]
    {
        const auto effects = phazite::getEffects (song.context, bass);
        REQUIRE (effects.size() == 1);
        return effects.front();
    };
    const auto linked = [&song]
    {
        const auto connections = phazite::getConnections (song.context);
        return std::any_of (connections.begin(), connections.end(),
                            [] (const phazite::Connection& c) { return c.kind == phazite::Connection::Kind::sidechain; });
    };

    // Ducking: its slot names the kick and has its colour, and the mixer links the two.
    CHECK (slot().sidechain.track == kick);
    CHECK (linked());

    // Compressing, keyed by the kick: both still.
    song.setParameter (compressor, "mode", (float) Compressor::Mode::compress);
    phazite::test::dispatchPendingMessages();
    CHECK (slot().sidechain.track == kick);
    CHECK (linked());

    // Shaping transients, which hear its own sound: neither, its key kept; a change the mixer hears of, as one of its
    // devices'.
    changes.devices = false;
    song.setParameter (compressor, "mode", (float) Compressor::Mode::transient);
    phazite::test::dispatchPendingMessages();
    CHECK (changes.devices);
    CHECK_FALSE (slot().sidechain.track.isValid());
    CHECK (slot().hasSidechain);
    CHECK_FALSE (linked());
    CHECK (phazite::getSidechainSource (song.context, compressor) == kick);

    // Ducking again: both, under the same kick.
    changes.devices = false;
    song.setParameter (compressor, "mode", (float) Compressor::Mode::duck);
    phazite::test::dispatchPendingMessages();
    CHECK (changes.devices);
    CHECK (slot().sidechain.track == kick);
    CHECK (linked());
}

TEST_CASE ("Phazite's vocoder plays the track its sidechain listens to as its carrier, chosen in the same undo step")
{
    // The track picked by the vocoder's carrier (its editor's picker) is heard at once, whatever carrier it had: no second step.
    Song song;
    auto& model = *song.song;
    const auto vocoder = phazite::test::addOwnDevice (model, song.bass, phazite::devices::Vocoder::typeID);
    REQUIRE (vocoder.isValid());
    const auto carrier = [&model, vocoder]
    { return juce::roundToInt (phazite::getValueSetByHand (model, phazite::ParameterRef { vocoder, "carrier" })); };
    REQUIRE (carrier() == (int) phazite::devices::Vocoder::Carrier::buzz);
    model.getHistory().clear();

    phazite::setSidechainSource (model, vocoder, song.keys);
    CHECK (phazite::getSidechainSource (model, vocoder) == song.keys);
    CHECK (carrier() == (int) phazite::devices::Vocoder::Carrier::track);
    CHECK (model.getHistory().getUndoName() == juce::String ("Sidechain from Keys"));

    // One step: undo puts back the buzz with the source. Listening to none again leaves its carrier as it is.
    phazite::undo (model);
    CHECK_FALSE (phazite::getSidechainSource (model, vocoder).isValid());
    CHECK (carrier() == (int) phazite::devices::Vocoder::Carrier::buzz);
    phazite::setSidechainSource (model, vocoder, song.keys);
    phazite::setSidechainSource (model, vocoder, {});
    CHECK (carrier() == (int) phazite::devices::Vocoder::Carrier::track);
}

TEST_CASE ("Phazite's multiband, as it was made, starts ducking its lows when its sidechain is first chosen, in the same undo step")
{
    using phazite::devices::Multiband;
    Song song;
    auto& model = *song.song;
    const auto valueOf = [&model] (DeviceID device, const char* id)
    { return phazite::getValueSetByHand (model, phazite::ParameterRef { device, id }); };
    const auto multiband = phazite::test::addOwnDevice (model, song.bass, Multiband::typeID);
    REQUIRE (multiband.isValid());
    model.getHistory().clear();
    phazite::setSidechainSource (model, multiband, song.kick);

    // Its low band hears the key, as the preset Low Duck's (SidechainPresetTests compares the two): as it came under -18 dB, 11 dB
    // down over -14 dB. The other bands as they were, every band at first a limiter at 0 dB, which a kick under full scale never
    // reaches.
    using phazite::devices::curves::axisForDecibels;
    CHECK (valueOf (multiband, "lowKey") == doctest::Approx (1.0f));
    CHECK (valueOf (multiband, "lowPoints") == doctest::Approx (4.0f));
    CHECK (valueOf (multiband, "lowPoint2X") == doctest::Approx (axisForDecibels (-18.0f)));
    CHECK (valueOf (multiband, "lowPoint2Y") == doctest::Approx (axisForDecibels (-18.0f)));
    CHECK (valueOf (multiband, "lowPoint3X") == doctest::Approx (axisForDecibels (-14.0f)));
    CHECK (valueOf (multiband, "lowPoint3Y") == doctest::Approx (axisForDecibels (-25.0f)));
    CHECK (valueOf (multiband, "lowAttack") == doctest::Approx (3.0f));
    CHECK (valueOf (multiband, "lowRelease2") == doctest::Approx (80.0f));
    CHECK (valueOf (multiband, "midKey") == doctest::Approx (0.0f));
    CHECK (valueOf (multiband, "masterKey") == doctest::Approx (0.0f));
    CHECK (valueOf (multiband, "midPoint2X") == doctest::Approx (phazite::devices::curves::axisForDecibels (0.0f)));
    CHECK (model.getHistory().getUndoName() == juce::String ("Sidechain from Kick"));

    // One step: undo puts back both the source and the settings.
    phazite::undo (model);
    CHECK_FALSE (phazite::getSidechainSource (model, multiband).isValid());
    CHECK (valueOf (multiband, "lowKey") == doctest::Approx (0.0f));
    CHECK (valueOf (multiband, "lowAttack") == doctest::Approx (10.0f));

    // A multiband already set its own way keeps its settings.
    {
        const phazite::UndoStep step (model, "Change Mid Key");
        phazite::setValueSetByHand (model, phazite::ParameterRef { multiband, "midKey" }, 1.0f);
    }

    phazite::setSidechainSource (model, multiband, song.kick);
    CHECK (valueOf (multiband, "lowKey") == doctest::Approx (0.0f));
    CHECK (valueOf (multiband, "midKey") == doctest::Approx (1.0f));
}

TEST_CASE ("Duck Under puts a compressor on a track, ducking under another, as one undo step")
{
    Song song;
    auto& model = *song.song;
    model.getHistory().clear();
    const auto compressor = phazite::duckUnder (model, song.bass, song.kick);
    REQUIRE (compressor.isValid());
    CHECK (phazite::getDeviceChannel (model, compressor) == song.bass);
    CHECK (phazite::getSidechainSource (model, compressor) == song.kick);
    CHECK (phazite::getValueSetByHand (model, phazite::ParameterRef { compressor, "mode" })
           == doctest::Approx ((float) phazite::devices::Compressor::Mode::duck)); // its Duck mode, as it is set up to duck
    CHECK (phazite::getValueSetByHand (model, phazite::ParameterRef { compressor, "attack" }) == doctest::Approx (1.0f));
    CHECK (phazite::hearsSidechain (model, compressor));
    CHECK (model.getHistory().getUndoName() == juce::String ("Duck Bass Under Kick"));

    phazite::undo (model);
    CHECK (phazite::getDevices (model, song.bass).empty());

    // Not under its own sound, nor under a track whose sound comes from it.
    CHECK_FALSE (phazite::duckUnder (model, song.bass, song.bass).isValid());
    phazite::setSidechainSource (model, song.add (song.keys, TestSidechain::typeID), song.bass);
    CHECK_FALSE (phazite::duckUnder (model, song.bass, song.keys).isValid());

    // Under a bus, all its tracks at once: the menu offered one, and choosing it did nothing.
    const auto drums = phazite::groupIntoFolder (model, { song.kick }, nullptr);
    phazite::setMixedAsBus (model, drums, true);
    const auto underBus = phazite::duckUnder (model, song.bass, drums);
    REQUIRE (underBus.isValid());
    CHECK (phazite::getSidechainSource (model, underBus) == drums);
}

TEST_CASE ("A multiband's band whose Key is on ducks under another track through its sidechain; its other bands don't")
{
    using phazite::devices::Multiband;
    phazite::test::TestSong song;
    song.setTempo (120.0);
    const auto bass = song.firstTrack;
    song.rename (bass, "Bass");
    const auto kick = song.addTrack ("Kick");

    // The kick, a loud low tone, muted (its sidechain still hears it); the bass, a quiet tone in its multiband's low band.
    const auto sounds = song.getSoundsFolder();
    song.addAudioClip (kick, phazite::test::writeSound (sounds.getChildFile ("Kick.wav"), 4.0, 80.0, 0.9f), 0.0);
    song.addAudioClip (bass, phazite::test::writeSound (sounds.getChildFile ("Bass.wav"), 4.0, 60.0, 0.03f), 0.0);
    phazite::setTrackMuted (*phazite::findSong (song.context), kick, true);
    const auto multiband = song.addEffect (bass, Multiband::typeID);

    // Its low and mid bands limit at -12 dB: the bass, at -30 dB, passes them, and a band that hears the kick ducks.
    for (const auto* band : { "low", "mid" })
    {
        const auto prefix = juce::String (band);
        const auto place = phazite::devices::curves::axisForDecibels (-12.0f);
        song.setParameter (multiband, prefix + "Point2X", place);
        song.setParameter (multiband, prefix + "Point2Y", place);
        song.setParameter (multiband, prefix + "Point3Y", place);
    }

    phazite::setSidechainSource (song.context, multiband, kick);
    REQUIRE (phazite::getSidechainSource (song.context, multiband) == kick);

    // What plays over a second, from the song's start, past the multiband's latency and attack: the bass's level.
    const auto play = [&song]
    {
        phazite::test::EnginePlayback playback;
        phazite::test::EnginePlayback::waitForFiles();
        song.run ("transport.playStop");
        playback.play (0.5);
        const auto played = playback.play (1.0);
        song.run ("transport.playStop");
        return juce::Decibels::gainToDecibels (played.getRMSLevel (0, 0, played.getNumSamples()));
    };

    // The bass as it came: a sine's RMS 3 dB under its peak at -30 dB, from a mono file 3 dB down on each side.
    const auto alone = play();
    CHECK (alone == doctest::Approx (-36.5f).epsilon (0.03));

    // The low band's Key on: the bass ducks under the kick, as far as the kick is over -12 dB, about 11 dB.
    song.setParameter (multiband, "lowKey", 1.0f);
    CHECK (play() < alone - 8.0f);

    // The mid band's instead: the bass, in the low band, plays as it did.
    song.setParameter (multiband, "lowKey", 0.0f);
    song.setParameter (multiband, "midKey", 1.0f);
    CHECK (play() == doctest::Approx (alone).epsilon (0.02));
}

TEST_CASE ("Phazite's compressor's sound comes as late as its look-ahead while it ducks, and only as late as its drive while it compresses")
{
    // Its latency follows its mode, which makes it anew in a new plan (player/playback/internal/SongPlayer.h), so that the
    // engine lines the other tracks up with it (devices/dynamics/Compressor.h: duckLookaheadSeconds; compressing, the few
    // samples its drive plays the sound late by, far under what Low Latency leaves out).
    phazite::test::TestSong song;
    auto& context = song.context;
    auto& model = *phazite::findSong (context);
    phazite::addEffect (context, song.firstTrack, song.findDeviceType (phazite::devices::Compressor::typeID));
    REQUIRE (phazite::getEffects (context, song.firstTrack).size() == 1);
    const auto compressor = phazite::getEffects (context, song.firstTrack)[0].id;
    const auto latency = [&context, &song] { return phazite::getEffects (context, song.firstTrack)[0].latencySeconds; };
    const auto setMode = [&model, compressor] (phazite::devices::Compressor::Mode mode)
    {
        const phazite::UndoStep step (model, "Change Mode");
        phazite::setValueSetByHand (model, phazite::ParameterRef { compressor, "mode" }, (float) mode);
    };

    const auto isDrivesAlone = [&latency] { return latency() > 0.0 && latency() < 0.0005; };
    phazite::test::dispatchPendingMessages();
    CHECK (isDrivesAlone());

    setMode (phazite::devices::Compressor::Mode::duck);
    REQUIRE (phazite::test::dispatchMessagesUntil ([&latency] { return latency() > 0.005; }));
    CHECK (latency() == doctest::Approx (phazite::devices::Compressor::duckLookaheadSeconds).epsilon (0.01));

    setMode (phazite::devices::Compressor::Mode::compress);
    REQUIRE (phazite::test::dispatchMessagesUntil (isDrivesAlone));
}

TEST_CASE ("Phazite's compressor's latency follows its Look-Ahead set by hand, and Low Latency leaves it out past a millisecond")
{
    // Compressing, its sound comes as late as its drive and its look-ahead, which makes it anew as the value set by hand
    // changes; while Low Latency is on, one that comes more than a millisecond late is left out, as a ducking one is
    // (player/playback/internal/PlaybackHost.h), and one under it plays on.
    phazite::test::TestSong song;
    auto& context = song.context;
    auto& model = *phazite::findSong (context);
    phazite::addEffect (context, song.firstTrack, song.findDeviceType (phazite::devices::Compressor::typeID));
    const auto compressor = phazite::getEffects (context, song.firstTrack)[0].id;
    const auto latency = [&context, &song] { return phazite::getEffects (context, song.firstTrack)[0].latencySeconds; };
    const auto setLookahead = [&model, compressor] (float milliseconds)
    {
        const phazite::UndoStep step (model, "Change Look-Ahead");
        phazite::setValueSetByHand (model, phazite::ParameterRef { compressor, "lookahead" }, milliseconds);
    };

    phazite::test::dispatchPendingMessages();
    const auto driven = latency();
    REQUIRE (driven > 0.0);
    REQUIRE (driven < 0.0005);

    setLookahead (5.0f);
    REQUIRE (phazite::test::dispatchMessagesUntil ([&latency] { return latency() > 0.004; }));
    CHECK (latency() == doctest::Approx (driven + 0.005).epsilon (0.01));

    auto& host = phazite::getPlaybackHost (phazite::test::getEngineContext());
    const juce::ScopeGuard lowLatencyOff { [&host] { host.setLowLatency (false); } };
    host.setLowLatency (true);
    CHECK (juce::exactlyEqual (latency(), 0.0));

    setLookahead (0.5f);
    REQUIRE (phazite::test::dispatchMessagesUntil ([&latency] { return latency() > 0.0 && latency() < 0.001; }));
    CHECK (latency() == doctest::Approx (driven + 0.0005).epsilon (0.05));
}

TEST_CASE ("A drag of a compressor's Look-Ahead makes it anew once, as the drag ends, not at each of its steps")
{
    // Its latency follows the Look-Ahead set by hand, and a new latency is a device made anew in a new plan, which starts it
    // again from silence, its reduction lost: a sweep of the knob was hundreds of them. While a gesture drags it, the plan
    // waits for the gesture's end; meanwhile it plays the value within the latency it has.
    phazite::test::TestSong song;
    auto& context = song.context;
    phazite::addEffect (context, song.firstTrack, song.findDeviceType (phazite::devices::Compressor::typeID));
    const auto compressor = phazite::getEffects (context, song.firstTrack)[0].id;
    const auto latency = [&context, &song] { return phazite::getEffects (context, song.firstTrack)[0].latencySeconds; };
    phazite::test::dispatchPendingMessages();
    const auto driven = latency();
    REQUIRE (driven > 0.0);
    REQUIRE (driven < 0.0005);

    // Set by hand to 1 ms first, a step of its own: made anew for it.
    auto handle = phazite::getParameter (context, { compressor, "lookahead" });
    handle.beginGesture();
    handle.setValue (1.0f);
    handle.endGesture();
    REQUIRE (phazite::test::dispatchMessagesUntil ([&] { return latency() > driven + 0.0009; }));
    const auto atOne = latency();

    // Then dragged on to 6 ms, twenty steps: the same device, made for 1 ms, plays on until the drag ends.
    handle.beginGesture();

    for (int step = 1; step <= 20; ++step)
    {
        handle.setValue (1.0f + 0.25f * (float) step);
        phazite::test::dispatchPendingMessages();
        CHECK (latency() == doctest::Approx (atOne));
    }

    handle.endGesture();
    REQUIRE (phazite::test::dispatchMessagesUntil ([&latency] { return latency() > 0.005; }));
    CHECK (latency() == doctest::Approx (driven + 0.006).epsilon (0.01));
}

TEST_CASE ("A compressor whose Mix was turned isn't as it was made: choosing a key keeps its mode")
{
    using phazite::devices::Compressor;
    Song song;
    auto& model = *song.song;
    const auto compressor = song.addCompressor (song.bass);

    {
        const phazite::UndoStep step (model, "Change Mix");
        phazite::setMix (model, compressor, 0.5f);
    }

    phazite::setSidechainSource (model, compressor, song.kick);
    CHECK (phazite::getValueSetByHand (model, phazite::ParameterRef { compressor, "mode" })
           == doctest::Approx ((float) Compressor::Mode::compress));
    CHECK (phazite::getMix (model, compressor) == doctest::Approx (0.5f));
}

TEST_CASE ("A sidechain's key reaches its device while the device's track is soloed, a bus's too, whose tracks send nothing meanwhile")
{
    // The owner, 2026-11-13 (known bug 18): a sub ducking under the Drums bus stopped ducking while it was soloed. A track
    // soloed out plays on for a sidechain that listens to it, and a track in a bus that is a key plays on into the bus, which
    // its own solo silences after the key is taken; neither sends to another meanwhile.
    Song song;
    auto& model = *song.song;
    using phazite::test::at, phazite::test::lasting;
    song.add (song.kick, TestTone::typeID);
    const auto clip = phazite::test::addMidiClip (model, song.kick, { at (0.0), at (4.0) }, "Notes");
    REQUIRE (clip.isValid());
    phazite::test::addMidiNote (model, clip, 60, at (0.0), lasting (4.0), 64);
    const auto ducker = song.add (song.bass, TestSidechain::typeID); // plays what its sidechain hears
    const auto kickAlone = renderPeak (model);
    REQUIRE (kickAlone > 0.1f);

    SUBCASE ("A track as the key")
    {
        phazite::setSidechainSource (model, ducker, song.kick);
        phazite::setTrackSoloed (model, song.bass, true);
        CHECK (renderPeak (model) == doctest::Approx (kickAlone).epsilon (0.01)); // the bass alone, playing its key
    }

    SUBCASE ("A bus as the key, with a track in it that sends to two others")
    {
        const auto drums = phazite::groupIntoFolder (model, { song.kick }, nullptr);
        REQUIRE (drums.isValid());
        phazite::setMixedAsBus (model, drums, true);
        phazite::DeviceID beforeFader;

        for (const auto preFader : { false, true })
        {
            const auto send = phazite::addSend (model, song.kick, phazite::test::addTrackNamed (model, "Reverb"), preFader);
            REQUIRE (send.isValid());
            phazite::setSendLevel (model, send, 0.0f);

            if (preFader)
                beforeFader = send;
        }

        phazite::setSidechainSource (model, ducker, drums);
        CHECK (renderPeak (model) > 2.0f * kickAlone); // the bus, the bass playing its key and the two others

        // Soloed, the bass alone: its key still comes, and neither the bus nor what the kick sends to is heard.
        phazite::setTrackSoloed (model, song.bass, true);
        CHECK (renderPeak (model) == doctest::Approx (kickAlone).epsilon (0.01));

        // Muted, the kick is heard nowhere through the bus, its key and its send after the fader silent too, as the bus's
        // sound is; but its send before the fader goes on (mute silences a track's output only: the owner's decision,
        // roadmap S4.8), so what it goes to plays it until that send comes after the fader.
        phazite::setTrackSoloed (model, song.bass, false);
        phazite::setTrackMuted (model, song.kick, true);
        CHECK (renderPeak (model) > 0.1f);
        phazite::setPreFader (model, beforeFader, false);
        CHECK (renderPeak (model) < 1.0e-4f);
    }
}

TEST_CASE ("Soloing a track in a bus that is a key plays it alone; a muted bus still feeds its key, and a track muted in it doesn't")
{
    // The owner, 2026-11-13: after known bug 18's fix, soloing a drum in the Drums bus still played the bus's other drums,
    // which played on for the bus's key while the bus, holding the soloed drum, was heard. They play on for the key only while
    // the bus isn't heard.
    Song song;
    auto& model = *song.song;
    using phazite::test::at, phazite::test::lasting;

    // Two drums in a bus, each a steady level, the second half the first's; and the bass playing what its sidechain hears.
    for (const auto& [track, velocity] : { std::pair { song.kick, 64 }, std::pair { song.keys, 32 } })
    {
        song.add (track, TestTone::typeID);
        const auto clip = phazite::test::addMidiClip (model, track, { at (0.0), at (4.0) }, "Notes");
        REQUIRE (clip.isValid());
        phazite::test::addMidiNote (model, clip, 60, at (0.0), lasting (4.0), velocity);
    }

    const auto drums = phazite::groupIntoFolder (model, { song.kick, song.keys }, nullptr);
    REQUIRE (drums.isValid());
    phazite::setMixedAsBus (model, drums, true);
    const auto ducker = song.add (song.bass, TestSidechain::typeID);
    phazite::setSidechainSource (model, ducker, drums);
    const auto all = renderPeak (model); // the bus, and the bass playing it again as loud
    REQUIRE (all > 0.1f);

    // A drum soloed plays alone, through its bus: the other drum and the bass silent.
    phazite::setTrackSoloed (model, song.kick, true);
    const auto kickAlone = renderPeak (model);
    phazite::setTrackSoloed (model, song.kick, false);
    phazite::setTrackSoloed (model, song.keys, true);
    const auto snareAlone = renderPeak (model);
    phazite::setTrackSoloed (model, song.keys, false);
    CHECK (kickAlone == doctest::Approx (2.0f * snareAlone).epsilon (0.01));
    CHECK (kickAlone + snareAlone == doctest::Approx (all / 2.0f).epsilon (0.01));

    // The bass soloed: its key is the whole bus, which isn't heard (known bug 18).
    phazite::setTrackSoloed (model, song.bass, true);
    CHECK (renderPeak (model) == doctest::Approx (all / 2.0f).epsilon (0.01));
    phazite::setTrackSoloed (model, song.bass, false);

    // The bus muted still feeds its key, as a muted track does: a "ghost" bus, the bass alone heard.
    phazite::setTrackMuted (model, drums, true);
    CHECK (renderPeak (model) == doctest::Approx (all / 2.0f).epsilon (0.01));
    phazite::setTrackMuted (model, drums, false);

    // A drum muted in it leaves the bus's sound, and so its key, soloed out or not.
    phazite::setTrackMuted (model, song.kick, true);
    CHECK (renderPeak (model) == doctest::Approx (all / 3.0f).epsilon (0.01));
    phazite::setTrackSoloed (model, song.bass, true);
    CHECK (renderPeak (model) == doctest::Approx (all / 6.0f).epsilon (0.01));
}

TEST_CASE ("A drum pad on a track of its own in a bus that is a key feeds the key unless its sampler's track or a folder of it is muted")
{
    // A pad's track goes with its sampler's track, whose mute covers it as a folder's covers its tracks
    // (song/devices/internal/DrumKit.h): muted so, it is muted before the bus, and feeds the bus's key no more than a track
    // muted in the bus does, while the bass is soloed or the bus muted.
    Song song;
    auto& model = *song.song;
    using phazite::test::at, phazite::test::lasting;
    const auto sampler = phazite::test::setOwnInstrument (model, song.keys, phazite::devices::DrumSampler::typeID);
    REQUIRE (sampler.isValid());
    const auto clip = phazite::test::addMidiClip (model, song.keys, { at (0.0), at (4.0) }, "Beat");
    REQUIRE (clip.isValid());
    phazite::test::addMidiNote (model, clip, 36, at (0.0), lasting (0.25), 127);

    // The kick on a track of its own in the Drums bus, which the bass's sidechain listens to; the kit in a folder of its own.
    const auto kickPad = phazite::givePadItsOwnTrack (model, sampler, 36);
    REQUIRE (kickPad.isValid());
    const auto drums = phazite::groupIntoFolder (model, { kickPad }, nullptr);
    REQUIRE (drums.isValid());
    phazite::setMixedAsBus (model, drums, true);
    const auto kit = phazite::groupIntoFolder (model, { song.keys }, nullptr);
    REQUIRE (kit.isValid());
    const auto ducker = song.add (song.bass, TestSidechain::typeID);
    phazite::setSidechainSource (model, ducker, drums);
    const auto all = renderPeak (model); // the bus, and the bass playing it again as loud
    REQUIRE (all > 0.1f);

    // The bass soloed, or the bus muted: the kick plays on for the key, the bass alone heard.
    phazite::setTrackSoloed (model, song.bass, true);
    CHECK (renderPeak (model) == doctest::Approx (all / 2.0f).epsilon (0.01));
    phazite::setTrackSoloed (model, song.bass, false);
    phazite::setTrackMuted (model, drums, true);
    CHECK (renderPeak (model) == doctest::Approx (all / 2.0f).epsilon (0.01));
    phazite::setTrackMuted (model, drums, false);

    // The kit's folder muted, the kick with it: heard nowhere, nor in the key, also with the bass soloed or the bus muted.
    phazite::setTrackMuted (model, kit, true);
    CHECK (renderPeak (model) < 1.0e-4f);
    phazite::setTrackSoloed (model, song.bass, true);
    CHECK (renderPeak (model) < 1.0e-4f);
    phazite::setTrackSoloed (model, song.bass, false);
    phazite::setTrackMuted (model, drums, true);
    CHECK (renderPeak (model) < 1.0e-4f);
}

TEST_CASE ("A soloed track hears what is sent to it, from tracks its solo silences, but not from muted ones")
{
    // Soloing a track others send to, to hear an effect alone, played silence: every track the solo silenced had its sends
    // cut. A soloed return hears what arrives through sends, as in Ableton Live, Logic Pro and Cubase; the tracks' own
    // sound isn't heard, nor what they send to tracks that aren't soloed.
    Song song;
    auto& model = *song.song;
    using phazite::test::at, phazite::test::lasting;
    song.add (song.kick, TestTone::typeID);
    const auto clip = phazite::test::addMidiClip (model, song.kick, { at (0.0), at (4.0) }, "Notes");
    REQUIRE (clip.isValid());
    phazite::test::addMidiNote (model, clip, 60, at (0.0), lasting (4.0), 64);
    const auto kickAlone = renderPeak (model);
    REQUIRE (kickAlone > 0.1f);

    const auto reverb = phazite::test::addTrackNamed (model, "Reverb");
    const auto delay = phazite::test::addTrackNamed (model, "Delay");
    REQUIRE (reverb.isValid());
    REQUIRE (delay.isValid());
    const auto toReverb = phazite::addSend (model, song.kick, reverb, false);
    const auto toDelay = phazite::addSend (model, song.kick, delay, false);
    REQUIRE (toReverb.isValid());
    REQUIRE (toDelay.isValid());
    phazite::setSendLevel (model, toReverb, 0.0f);
    phazite::setSendLevel (model, toDelay, 0.0f);
    CHECK (renderPeak (model) == doctest::Approx (3.0f * kickAlone).epsilon (0.01)); // the kick and both sent-to tracks

    for (const auto preFader : { false, true })
    {
        CAPTURE (preFader);
        phazite::setPreFader (model, toReverb, preFader);

        // The reverb soloed: what the kick sends to it, alone.
        phazite::setTrackSoloed (model, reverb, true);
        CHECK (renderPeak (model) == doctest::Approx (kickAlone).epsilon (0.01));

        // The kick soloed too: itself, and what it sends to both, which no solo silences.
        phazite::setTrackSoloed (model, song.kick, true);
        CHECK (renderPeak (model) == doctest::Approx (3.0f * kickAlone).epsilon (0.01));
        phazite::setTrackSoloed (model, song.kick, false);

        // Muted, the kick sends nothing, to a soloed track either.
        phazite::setTrackMuted (model, song.kick, true);
        CHECK (renderPeak (model) < 1.0e-4f);
        phazite::setTrackMuted (model, song.kick, false);
        phazite::setTrackSoloed (model, reverb, false);
    }

    // Another track soloed: the kick is heard nowhere, as before.
    phazite::setTrackSoloed (model, song.bass, true);
    CHECK (renderPeak (model) < 1.0e-4f);
}

namespace
{
// A key that comes later than the sound it ducks, the owner's report: a kick (Test Tone, a sixteenth on every beat from beat
// 1, or none) through Phazite's EQ with every band off, at Minimum or Linear phase, keying Phazite's compressor set to duck
// on a bass (Test Frequency's steady level of 0.5, which shows the duck's gain sample by sample). The kick is muted, so that
// the bass alone is heard, its sidechain still hearing the kick. A linear-phase EQ with every band off is a delay alone: its
// latency (4,096 samples at 48 kHz) and nothing else.
struct LateKey
{
    explicit LateKey (bool linear, double tempo = 120.0, bool kicks = true)
    {
        using phazite::devices::Equalizer;
        song.setTempo (tempo);
        auto& model = *phazite::findSong (song.context);
        kick = song.firstTrack;
        phazite::test::addTestDevice (model, kick, TestTone::typeID);

        if (kicks)
        {
            const auto clip = song.addMidiClip (kick, 0.0, 32.0);

            for (int beat = 1; beat < 32; ++beat)
                song.addNote (clip, 36, beat, 0.25);
        }

        eq = song.addEffect (kick, Equalizer::typeID);

        for (int band = 0; band < Equalizer::numBands; ++band)
        {
            const auto on = Equalizer::info.parameters[(size_t) Equalizer::getParameterIndex (band, Equalizer::on)].id;
            song.setParameter (eq, juce::String (std::string (on)), 0.0f);
        }

        setLinear (linear);
        phazite::setTrackMuted (model, kick, true);
        bass = song.addTrack ("Bass");
        const auto level = phazite::test::addTestDevice (model, bass, phazite::test::TestFrequency::typeID);
        song.setParameter (level, "frequency", 10000.0f);
        compressor = phazite::duckUnder (song.context, bass, kick);
        REQUIRE (compressor.isValid());
        phazite::test::dispatchPendingMessages();
    }

    void setLinear (bool linear) { song.setParameter (eq, "phase", linear ? 1.0f : 0.0f); }

    // Rendered from its start, as an export renders it (ahead by its delay compensation, so that it starts on time).
    juce::AudioBuffer<float> render (double seconds)
    {
        phazite::test::dispatchPendingMessages();
        return phazite::renderWithOwnEngine (*phazite::findSong (song.context), (int) (seconds * 48000.0), 48000.0, 256);
    }

    phazite::test::TestSong song;
    TrackID kick, bass;
    DeviceID eq, compressor;
};

// Where the first duck of a render or a play starts: the first sample from a sample on where the bass falls under nine
// tenths of its level there; or -1.
int findDuck (const juce::AudioBuffer<float>& audio, int from)
{
    const auto steady = std::abs (audio.getSample (0, from));

    for (int i = from; i < audio.getNumSamples(); ++i)
        if (std::abs (audio.getSample (0, i)) < 0.9f * steady)
            return i;

    return -1;
}
} // namespace

TEST_CASE ("A sidechain's key that comes later than the device's own sound is waited for: a duck stays on its kick through a "
           "linear-phase EQ")
{
    // The owner's report: Linear phase on a kick's EQ made what it keyed pump in a weird, clicky way. Its 4,096 samples of
    // latency made the key reach the compressor that late, the bass's own sound being on time: the duck came 85 ms after its
    // kick. Now the bass's sound waits for its key (engine::Plan::Device::inputDelay), and the whole song comes out as much
    // later, which a render plays ahead of: rendered with the kick's EQ at Minimum and at Linear, the bass is the same.
    LateKey minimum (false), linear (true);
    const auto atMinimum = minimum.render (3.0), atLinear = linear.render (3.0);
    const auto difference = phazite::test::getDifference (atLinear, atMinimum, 48000.0);
    CAPTURE (difference.seconds);
    CHECK (difference.peakDb <= -100.0f); // none

    // The duck on the first kick, at beat 1 (sample 24,000), in both: the compressor's look-ahead ducks just ahead of it.
    const auto duck = findDuck (atMinimum, 12000), lateDuck = findDuck (atLinear, 12000);
    REQUIRE (duck > 12000);
    CHECK (duck < 24000 + 480);
    CHECK (lateDuck - duck == 0);
}

TEST_CASE ("A sidechain's key that comes later is waited for live too, played a block at a time at every condition")
{
    // Played live, the song comes out as late as its delay compensation: what the bass played with the kick's EQ at Linear is
    // what it played at Minimum, that much later.
    phazite::test::atEveryCondition (
        [] (const phazite::test::PlaybackCondition& condition)
        {
            using phazite::test::EnginePlayback;
            const auto play = [&condition] (bool linear, int& latency)
            {
                LateKey late (linear, condition.getTempo());
                EnginePlayback playback (condition, EnginePlayback::Input::silence, EnginePlayback::Timing::asRender);
                phazite::test::dispatchPendingMessages();
                const auto* plan = phazite::getPlaybackHost (phazite::test::getEngineContext()).getEngine().getPlan();
                REQUIRE (plan != nullptr);
                latency = phazite::engine::Engine::getOutputLatency (*plan);
                late.song.run ("transport.playStop");
                auto audio = playback.play (6.0 * 60.0 / condition.getTempo());
                late.song.run ("transport.playStop");
                return audio;
            };

            auto atMinimum = 0, atLinear = 0;
            const auto minimum = play (false, atMinimum), linear = play (true, atLinear);
            const auto later = atLinear - atMinimum;
            CAPTURE (later);
            REQUIRE (later > 1000);

            // From half a beat on (after the start, where what plays fades in), to the end of what both played.
            const auto from = (int) (0.5 * condition.getBeatSamples()) + atLinear;
            auto largest = 0.0f;

            for (int i = from; i < linear.getNumSamples(); ++i)
                largest = std::max (largest, std::abs (linear.getSample (0, i) - minimum.getSample (0, i - later)));

            CHECK (largest < 1.0e-5f);
            const auto duck = findDuck (minimum, from - later);
            REQUIRE (duck > 0);
            CHECK (findDuck (linear, from) - duck == later);
        });
}

TEST_CASE ("A key's EQ switched to Linear while the song plays realigns it with one dip and no click, the bass waiting from its past")
{
    // As a device with latency that joins a playing song (EnginePlaybackTests.cpp): what goes out fades out and in across the
    // new plan, and the bass's sound, which now waits 4,096 samples for its key, is read from what came in before (a device
    // with a sidechain keeps a ring of its own live, waiting or not), not from silence: no gap and no step. The kick plays
    // nothing here, so that the bass's level stays as it is but for the dip.
    phazite::test::atEveryCondition (
        [] (const phazite::test::PlaybackCondition& condition)
        {
            using phazite::test::EnginePlayback;
            LateKey late (false, condition.getTempo(), false);
            EnginePlayback playback (condition, EnginePlayback::Input::silence, EnginePlayback::Timing::asRender);
            late.song.run ("transport.playStop");
            const auto before = playback.play (0.5);
            const auto level = std::abs (before.getSample (0, before.getNumSamples() - 1));
            REQUIRE (level > 0.1f);
            late.setLinear (true);
            const auto after = playback.play (1.0);
            late.song.run ("transport.playStop");
            const auto* plan = phazite::getPlaybackHost (phazite::test::getEngineContext()).getEngine().getPlan();
            REQUIRE (plan != nullptr);
            REQUIRE (phazite::engine::Engine::getOutputLatency (*plan) > 1000);

            // No step larger than the dip's own (a 3 ms fade), no longer under half its level than the dip's two fades (a
            // wait read from silence would be a hole as long as the wait), and the bass heard at its level again.
            auto largest = std::abs (after.getSample (0, 0) - before.getSample (0, before.getNumSamples() - 1));
            auto lowest = level;
            auto under = 0, longestUnder = 0;

            for (int i = 1; i < after.getNumSamples(); ++i)
            {
                largest = std::max (largest, std::abs (after.getSample (0, i) - after.getSample (0, i - 1)));
                lowest = std::min (lowest, std::abs (after.getSample (0, i)));
                under = std::abs (after.getSample (0, i)) < 0.5f * level ? under + 1 : 0;
                longestUnder = std::max (longestUnder, under);
            }

            const auto fadeSamples = phazite::engine::Engine::fadeSeconds * condition.getSampleRate();
            const auto fadeStep = level / (float) fadeSamples;
            CAPTURE (largest);
            CAPTURE (longestUnder);
            CHECK (largest <= 1.5f * fadeStep);
            CHECK (lowest < 0.1f * level); // it dipped
            CHECK (longestUnder < (int) (3.0 * fadeSamples));
            CHECK (std::abs (after.getSample (0, after.getNumSamples() - 1)) == doctest::Approx (level).epsilon (0.01));
        });
}

TEST_CASE ("A device in a container's chain that waits for its key keeps the container's chains lined up")
{
    // Keys plays a note at beat 1 (Test Tone) into a container of two chains: the first Test Sidechain, which plays its key in
    // place of what comes in, the kick, whose note at beat 1 comes 1,000 samples late (Test Latency) and is muted; the second
    // empty, passing what comes in. The first waits 1,000 samples for its key, and the second is lined up with it: rendered,
    // both sound from beat 1's sample together, and not the keys first. Its sidechain is written into the song's file here,
    // as another program could write it, and the song opened from it.
    phazite::test::TestSong song;
    auto& model = *phazite::findSong (song.context);
    const auto kick = song.firstTrack;
    phazite::test::addTestDevice (model, kick, TestTone::typeID);
    const auto latency = phazite::test::addTestDevice (model, kick, phazite::test::TestLatency::typeID);
    song.setParameter (latency, "samples", 1000.0f);
    song.addNote (song.addMidiClip (kick, 0.0, 4.0), 60, 1.0, 0.25);
    phazite::setTrackMuted (model, kick, true);

    const auto keys = song.addTrack ("Keys");
    phazite::test::addTestDevice (model, keys, TestTone::typeID);
    song.addNote (song.addMidiClip (keys, 0.0, 4.0), 60, 1.0, 0.25);
    const auto container = phazite::addContainer (model, keys);
    REQUIRE (container.isValid());
    REQUIRE (phazite::addChain (model, container).isValid());
    const auto chains = phazite::getChains (model, container);
    REQUIRE (chains.size() == 2);
    phazite::test::registerTestDevices();
    const auto listener = phazite::test::addOwnDeviceToChain (model, chains[0], TestSidechain::typeID);

    song.openSong (phazite::test::copyWholeSongWithDeviceEdited (
        model, listener,
        [kick] (juce::ValueTree& device) { device.setProperty (phazite::schema::deviceSidechain, (juce::int64) kick.getRaw(), nullptr); }));
    auto& opened = *phazite::findSong (song.context);
    REQUIRE (phazite::getChainDevices (opened, chains[0]) == std::vector { listener });
    REQUIRE ((juce::int64) phazite::test::copyDevice (opened, listener)[phazite::schema::deviceSidechain] == (juce::int64) kick.getRaw());

    phazite::test::dispatchPendingMessages();
    const auto audio = phazite::renderWithOwnEngine (opened, 48000, 48000.0, 256);
    const auto beat1 = 24000;
    const auto both = audio.getSample (0, beat1 + 2000);
    CHECK (std::abs (audio.getSample (0, beat1 - 1)) < 1.0e-6f);
    CHECK (both > 0.5f);
    CHECK (audio.getSample (0, beat1) == doctest::Approx (both).epsilon (1.0e-4));
    CHECK (audio.getSample (0, beat1 + 500) == doctest::Approx (both).epsilon (1.0e-4));
}

TEST_CASE ("A key deep in a container, in its first chain or its second, is lined up with its device's own sound to the "
           "sample, played live at every condition")
{
    // Kick: Test Tone through Test Latency of 200 samples, muted, a note at beat 1. Keys: Test Tone, a note at beat 1, into a
    // container of two chains: the first Test Latency of 300 samples, the second of 1,000, which the first is lined up with;
    // after one of them, Test Sidechain hearing the kick, chosen through the model, which plays its key in place of what
    // comes in: the key, 200 samples late, held back to meet its chain's own sound (100 more in the first, 800 in the
    // second, whose key comes through the container's later channels as the first's does). Both notes come out together,
    // on beat 1's sample as late as the song's delay compensation: the first sample heard is both at their level, as it is
    // a little later (one alone would be half of it), and the one before it is silent.
    phazite::test::atEveryCondition (
        [] (const phazite::test::PlaybackCondition& condition)
        {
            for (const auto inChain : { 0, 1 })
            {
                CAPTURE (inChain);
                using phazite::test::EnginePlayback;
                using phazite::test::TestLatency;
                phazite::test::TestSong song;
                song.setTempo (condition.getTempo());
                auto& model = *phazite::findSong (song.context);
                const auto kick = song.firstTrack;
                phazite::test::addTestDevice (model, kick, TestTone::typeID);
                song.setParameter (phazite::test::addTestDevice (model, kick, TestLatency::typeID), "samples", 200.0f);
                song.addNote (song.addMidiClip (kick, 0.0, 4.0), 60, 1.0, 1.0);
                phazite::setTrackMuted (model, kick, true);

                const auto keys = song.addTrack ("Keys");
                phazite::test::addTestDevice (model, keys, TestTone::typeID);
                song.addNote (song.addMidiClip (keys, 0.0, 4.0), 60, 1.0, 1.0);
                phazite::test::registerTestDevices();
                DeviceID listener;
                {
                    const phazite::UndoStep step (model, "Add Container");
                    const auto container = phazite::addContainer (model, keys);
                    REQUIRE (container.isValid());
                    REQUIRE (phazite::addChain (model, container).isValid());
                    const auto chains = phazite::getChains (model, container);
                    REQUIRE (chains.size() == 2);
                    const auto first = phazite::test::addOwnDeviceToChain (model, chains[0], TestLatency::typeID);
                    const auto second = phazite::test::addOwnDeviceToChain (model, chains[1], TestLatency::typeID);
                    listener = phazite::test::addOwnDeviceToChain (model, chains[(size_t) inChain], TestSidechain::typeID);
                    REQUIRE (first.isValid());
                    REQUIRE (second.isValid());
                    REQUIRE (listener.isValid());
                    song.setParameter (first, "samples", 300.0f);
                    song.setParameter (second, "samples", 1000.0f);
                }

                phazite::setSidechainSource (song.context, listener, kick);
                REQUIRE (phazite::getSidechainSource (song.context, listener) == kick);
                EnginePlayback playback (condition, EnginePlayback::Input::silence, EnginePlayback::Timing::asRender);
                phazite::test::dispatchPendingMessages();
                const auto* plan = phazite::getPlaybackHost (phazite::test::getEngineContext()).getEngine().getPlan();
                REQUIRE (plan != nullptr);
                const auto latency = phazite::engine::Engine::getOutputLatency (*plan);
                CHECK (latency == 1000);
                song.run ("transport.playStop");
                const auto audio = playback.play (2.5 * 60.0 / condition.getTempo());
                song.run ("transport.playStop");

                auto heard = 0;

                while (heard < audio.getNumSamples() && std::abs (audio.getSample (0, heard)) < 1.0e-6f)
                    ++heard;

                // Beat 1's sample, as late as the delay compensation (which sample a note between two lands on isn't this
                // test's).
                REQUIRE (heard + 500 < audio.getNumSamples());
                const auto beat1 = heard - latency;
                CHECK ((beat1 == condition.getFirstSampleOf (1) || beat1 == condition.getNearestSampleTo (1)));
                const auto both = audio.getSample (0, heard + 500);
                CHECK (both > 0.5f);
                CHECK (audio.getSample (0, heard) == doctest::Approx (both).epsilon (1.0e-4));
            }
        });
}

TEST_CASE ("An instrument whose sidechain comes later than its strip plays as before, its key lined up where it can be")
{
    // An instrument takes notes, which aren't held back: its sound isn't made to wait for its key, which comes as late as it
    // comes. Test Tone on Keys with a sidechain (written into the song's file: a test instrument has none to offer) on a kick
    // 1,000 samples late; Keys' note at beat 1 sounds at beat 1, rendered, and its strip doesn't wait.
    phazite::test::TestSong song;
    auto& model = *phazite::findSong (song.context);
    const auto kick = song.firstTrack;
    phazite::test::addTestDevice (model, kick, TestTone::typeID);
    const auto latency = phazite::test::addTestDevice (model, kick, phazite::test::TestLatency::typeID);
    song.setParameter (latency, "samples", 1000.0f);
    phazite::setTrackMuted (model, kick, true);

    const auto keys = song.addTrack ("Keys");
    const auto instrument = phazite::test::addTestDevice (model, keys, TestTone::typeID);
    song.addNote (song.addMidiClip (keys, 0.0, 4.0), 60, 1.0, 0.25);
    song.openSong (phazite::test::copyWholeSongWithDeviceEdited (
        model, instrument,
        [kick] (juce::ValueTree& device) { device.setProperty (phazite::schema::deviceSidechain, (juce::int64) kick.getRaw(), nullptr); }));
    auto& opened = *phazite::findSong (song.context);
    REQUIRE (phazite::getInstrument (opened, keys) == instrument);
    phazite::test::dispatchPendingMessages();

    const auto* plan = phazite::getPlaybackHost (phazite::test::getEngineContext()).getEngine().getPlan();
    REQUIRE (plan != nullptr);
    const auto strip = std::find_if (plan->strips.begin(), plan->strips.end(),
                                     [&keys] (const auto& each) { return each.id == (std::int64_t) keys.getRaw(); });
    REQUIRE (strip != plan->strips.end());
    REQUIRE_FALSE (strip->devices.empty());
    CHECK (strip->devices.front().sidechain >= 0);
    CHECK (strip->devices.front().inputDelay == nullptr);
    CHECK (strip->latency == 0);

    const auto audio = phazite::renderWithOwnEngine (opened, 48000, 48000.0, 256);
    CHECK (std::abs (audio.getSample (0, 24000 - 1)) < 1.0e-6f);
    CHECK (audio.getSample (0, 24000) > 0.1f);
}

namespace
{
// The largest step from one sample to the next of a steady level, how many samples fall under half of it, and the longest
// run of those.
struct Steadiness
{
    float largestStep = 0.0f;
    int under = 0, longestUnder = 0;
};

Steadiness measureSteadiness (const juce::AudioBuffer<float>& before, const juce::AudioBuffer<float>& after, float level)
{
    Steadiness found;
    auto last = before.getSample (0, before.getNumSamples() - 1);
    auto run = 0;

    for (int i = 0; i < after.getNumSamples(); ++i)
    {
        const auto sample = after.getSample (0, i);
        found.largestStep = std::max (found.largestStep, std::abs (sample - last));
        last = sample;

        if (std::abs (sample) < 0.5f * level)
        {
            ++found.under;
            found.longestUnder = std::max (found.longestUnder, ++run);
        }
        else
        {
            run = 0;
        }
    }

    return found;
}
} // namespace

// A sidechain given to a device while the song plays, and taken away, with its key on time (nothing to wait for): the
// device's own sound goes on as it was. What holds it back for a later key (Plan::Device::inputDelay) is the strip's own
// sound, never a path that comes, which would fade in from silence, or leaves, which would fade out alone and come back in
// a step.
TEST_CASE ("A sidechain set and taken away while the song plays leaves the device's own sound as it was")
{
    using phazite::test::EnginePlayback;
    phazite::test::TestSong song;
    auto& model = *phazite::findSong (song.context);
    const auto kick = song.firstTrack;
    phazite::test::addTestDevice (model, kick, TestTone::typeID);
    phazite::setTrackMuted (model, kick, true);
    const auto bass = song.addTrack ("Bass");
    const auto source = phazite::test::addTestDevice (model, bass, phazite::test::TestFrequency::typeID);
    song.setParameter (source, "frequency", 10000.0f);
    const auto gain = phazite::test::addTestDevice (model, bass, phazite::test::TestKeyedGain::typeID);
    phazite::test::dispatchPendingMessages();

    EnginePlayback playback (EnginePlayback::Input::silence, EnginePlayback::Timing::asRender);
    song.run ("transport.playStop");
    const auto before = playback.play (0.5);
    const auto level = std::abs (before.getSample (0, before.getNumSamples() - 1));
    REQUIRE (level > 0.1f);

    phazite::setSidechainSource (model, gain, kick);
    REQUIRE (phazite::getSidechainSource (model, gain) == kick);
    const auto keyed = playback.play (0.5);
    const auto setting = measureSteadiness (before, keyed, level);
    CAPTURE (setting.largestStep);
    CAPTURE (setting.longestUnder);
    CHECK (setting.under == 0);
    CHECK (setting.largestStep < 0.01f * level);

    phazite::setSidechainSource (model, gain, {});
    const auto unkeyed = playback.play (0.5);
    const auto taking = measureSteadiness (keyed, unkeyed, level);
    CAPTURE (taking.largestStep);
    CAPTURE (taking.longestUnder);
    CHECK (taking.under == 0);
    CHECK (taking.largestStep < 0.01f * level);
    song.run ("transport.playStop");
}

// The same with a key that comes 1,000 samples late (Test Latency on the kick): the song realigns (one dip of what goes
// out, 3 ms out and 3 ms in), and the device's own sound, which has no past to wait from yet (only a device that has a
// sidechain keeps one), is silent for as long as its new wait and fades in then, as a path made longer than its past is: no
// step, and no longer than the wait and the fades.
TEST_CASE ("A late sidechain set while the song plays realigns without a step, its device's sound back after the wait")
{
    using phazite::test::EnginePlayback;
    phazite::test::TestSong song;
    auto& model = *phazite::findSong (song.context);
    const auto kick = song.firstTrack;
    phazite::test::addTestDevice (model, kick, TestTone::typeID);
    const auto latency = phazite::test::addTestDevice (model, kick, phazite::test::TestLatency::typeID);
    song.setParameter (latency, "samples", 1000.0f);
    phazite::setTrackMuted (model, kick, true);
    const auto bass = song.addTrack ("Bass");
    const auto source = phazite::test::addTestDevice (model, bass, phazite::test::TestFrequency::typeID);
    song.setParameter (source, "frequency", 10000.0f);
    const auto gain = phazite::test::addTestDevice (model, bass, phazite::test::TestKeyedGain::typeID);
    phazite::test::dispatchPendingMessages();

    EnginePlayback playback (EnginePlayback::Input::silence, EnginePlayback::Timing::asRender);
    song.run ("transport.playStop");
    const auto before = playback.play (0.5);
    const auto level = std::abs (before.getSample (0, before.getNumSamples() - 1));
    REQUIRE (level > 0.1f);

    phazite::setSidechainSource (model, gain, kick);
    REQUIRE (phazite::getSidechainSource (model, gain) == kick);
    const auto keyed = playback.play (0.5);
    const auto setting = measureSteadiness (before, keyed, level);
    CAPTURE (setting.largestStep);
    CAPTURE (setting.longestUnder);
    const auto fadeSamples = (int) (phazite::engine::Engine::fadeSeconds * 48000.0);
    CHECK (setting.largestStep < 1.5f * level / (float) fadeSamples); // the fades' own steps: no click
    CHECK (setting.longestUnder > 0);
    CHECK (setting.longestUnder < 1000 + 3 * fadeSamples);
    CHECK (std::abs (keyed.getSample (0, keyed.getNumSamples() - 1)) == doctest::Approx (level).epsilon (0.01));
    song.run ("transport.playStop");
}

// A wait that goes while the song plays (its key's track deleted, in a song of the two tracks alone: the master's latency
// falls as much as the listening strip's, so no path's delay changes): the listening device's sound comes 1,000 samples
// earlier from the next plan on, which the song realigns for with its dip, rather than jump there in a step (nothing
// else says the compensation moved). With the sidechain taken away the same.
TEST_CASE ("A wait that goes with its key's track or its sidechain realigns the song with a dip, not a jump")
{
    using phazite::test::EnginePlayback;

    for (const auto deletesKey : { true, false })
    {
        CAPTURE (deletesKey);
        phazite::test::TestSong song;
        auto& model = *phazite::findSong (song.context);
        const auto kick = song.firstTrack;
        phazite::test::addTestDevice (model, kick, TestTone::typeID);
        const auto latency = phazite::test::addTestDevice (model, kick, phazite::test::TestLatency::typeID);
        song.setParameter (latency, "samples", 1000.0f);
        phazite::setTrackMuted (model, kick, true);
        const auto bass = song.addTrack ("Bass");
        const auto source = phazite::test::addTestDevice (model, bass, phazite::test::TestFrequency::typeID);
        song.setParameter (source, "frequency", 10000.0f);
        const auto gain = phazite::test::addTestDevice (model, bass, phazite::test::TestKeyedGain::typeID);
        phazite::setSidechainSource (model, gain, kick);
        REQUIRE (phazite::getSidechainSource (model, gain) == kick);
        phazite::test::dispatchPendingMessages();

        EnginePlayback playback (EnginePlayback::Input::silence, EnginePlayback::Timing::asRender);
        song.run ("transport.playStop");
        const auto before = playback.play (0.5);
        const auto level = std::abs (before.getSample (0, before.getNumSamples() - 1));
        REQUIRE (level > 0.1f);
        const auto alignment = phazite::getPlaybackHost (phazite::test::getEngineContext()).getEngine().getPlan()->alignment;

        if (deletesKey)
            phazite::deleteTracks (model, { kick }, nullptr);
        else
            phazite::setSidechainSource (model, gain, {});

        const auto after = playback.play (0.5);
        const auto* plan = phazite::getPlaybackHost (phazite::test::getEngineContext()).getEngine().getPlan();
        REQUIRE (plan != nullptr);
        CHECK (plan->alignment != alignment);

        const auto going = measureSteadiness (before, after, level);
        const auto fadeSamples = (int) (phazite::engine::Engine::fadeSeconds * 48000.0);
        CAPTURE (going.largestStep);
        CAPTURE (going.longestUnder);
        CHECK (going.largestStep < 1.5f * level / (float) fadeSamples);
        CHECK (going.under > 0); // the dip
        CHECK (going.longestUnder < 3 * fadeSamples);
        CHECK (std::abs (after.getSample (0, after.getNumSamples() - 1)) == doctest::Approx (level).epsilon (0.01));
        song.run ("transport.playStop");
    }
}
