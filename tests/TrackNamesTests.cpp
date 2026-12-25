// SPDX-License-Identifier: AGPL-3.0-or-later
// What a track without a name of its own is called (model/arrangement/internal/TrackNames.h; the owner, 2026-12-22): after the
// instrument on it, by the preset it was given, else its own name, until a name is typed.
#include "TestDeviceValues.h"
#include "TestHelpers.h"
#include "TestSong.h"
#include "TestTracks.h"
#include "UiTestHelpers.h"
#include "devices/drums/DrumSampler.h"
#include "devices/fm/FmSynth.h"
#include "devices/sampler/Sampler.h"
#include "devices/synth/Synth.h"
#include "model/arrangement/PlaylistModel.h"
#include "model/arrangement/internal/Import.h"
#include "model/arrangement/internal/TrackNames.h"
#include "model/arrangement/internal/Tracks.h"
#include "model/base/internal/DevicesValue.h"
#include "model/base/internal/Schema.h"
#include "model/base/internal/SongState.h"
#include "model/commands/internal/Undo.h"
#include "model/devices/internal/SamplerSound.h"
#include "model/mixer/ContainerModel.h"
#include "model/mixer/internal/Containers.h"
#include "model/mixer/internal/Mixer.h"
#include "model/presets/PresetModel.h"
#include "model/project/internal/ProjectContext.h"
#include "model/versions/internal/SongDiff.h"

#include <utility>
#include <vector>

namespace
{
using phazite::test::TestSong;

juce::File getPreset (const juce::String& path)
{
    const auto file = phazite::test::getFactoryPresetsFolder().getChildFile (path + phazite::presetExtension);
    REQUIRE (file.existsAsFile());
    return file;
}

phazite::Song& songOf (TestSong& song)
{
    return *phazite::findSong (song.context);
}

phazite::TrackValue valueOf (const phazite::Song& song, phazite::TrackID track)
{
    const auto* value = phazite::getTracksValue (song).tracks.find (track.getRaw());
    REQUIRE (value != nullptr);
    return *value;
}

// What the views are told of the tracks and the devices since it was made or last asked.
struct Told : private phazite::ProjectContext::Listener
{
    explicit Told (phazite::ProjectContext& c)
        : context (c)
    {
        context.addListener (this);
    }

    ~Told() override { context.removeListener (this); }

    // Whether the tracks' group was told, of any track.
    bool takeAnyTrack()
    {
        phazite::test::dispatchPendingMessages();
        return std::exchange (anyTrack, false);
    }

    void projectChanged() override {}
    void songChanged (const phazite::SongChanges& changes) override
    {
        anyTrack = anyTrack || (changes.tracks && changes.changedTracks.any);
    }

    phazite::ProjectContext& context;
    bool anyTrack = false;
};
} // namespace

TEST_CASE ("Tracks without a name are called by their instrument's sound, each unlike the others, in the order they were made")
{
    const auto id = [] (std::uint64_t raw) { return phazite::TrackID::fromRaw (raw); };
    const auto names = phazite::makeTrackNames ({ { id (9), {}, "Synth" },
                                                  { id (4), {}, "Synth" },
                                                  { id (5), "Lead", "Synth" }, // its own name
                                                  { id (6), {}, "FM" },
                                                  { id (7), {}, {} }, // no instrument
                                                  { id (8), "FM", {} },
                                                  { id (10), "Synth 2", {} } });
    const auto nameOf = [&] (std::uint64_t raw)
    {
        const auto* name = names.find (id (raw));
        return name != nullptr ? *name : juce::String ("-");
    };
    CHECK (nameOf (4) == juce::String ("Synth"));
    CHECK (nameOf (9) == juce::String ("Synth 3")); // a track is called Synth 2 already
    CHECK (nameOf (5) == juce::String ("-"));
    CHECK (nameOf (6) == juce::String ("FM 2"));
    CHECK (nameOf (7) == juce::String ("-"));
    CHECK (nameOf (8) == juce::String ("-"));
    CHECK (nameOf (11) == juce::String ("-"));
}

TEST_CASE ("A track without a name follows its instrument as it is swapped, given a preset, taken off and undone, and a typed name stays")
{
    TestSong s;
    auto& song = songOf (s);
    const auto first = phazite::addTrackAtEnd (s.context, false), second = phazite::addTrackAtEnd (s.context, false);
    const auto number = phazite::getTrackName (song, second);
    const auto nameOf = [&song] (phazite::TrackID track) { return phazite::getTrackName (song, track); };
    CHECK (number.startsWith ("Track "));

    const auto synth = s.setInstrument (second, phazite::devices::Synth::typeID);
    CHECK (nameOf (second) == juce::String ("Synth"));
    CHECK (nameOf (first).startsWith ("Track "));

    // A preset, and back.
    REQUIRE (phazite::loadPresetInto (s.context, synth, getPreset ("Synth/Bass/Acid Bass")));
    CHECK (nameOf (second) == juce::String ("Acid Bass"));
    phazite::undo (song);
    CHECK (nameOf (second) == juce::String ("Synth"));
    phazite::redo (song);
    CHECK (nameOf (second) == juce::String ("Acid Bass"));

    // A knob turned since is the same sound, its song's names not worked out again.
    const auto* kept = phazite::getTrackNames (song).names.data();
    s.setParameter (synth, "cutoff", 900.0f);
    CHECK (nameOf (second) == juce::String ("Acid Bass"));
    CHECK (phazite::getTrackNames (song).names.data() == kept);

    // Another instrument has no preset yet.
    s.setInstrument (second, phazite::devices::FmSynth::typeID);
    CHECK (nameOf (second) == juce::String ("FM"));

    // A name typed stays, whatever plays, until it is emptied.
    phazite::renameTrack (s.context, second, "Hook");
    s.setInstrument (second, phazite::devices::Synth::typeID);
    CHECK (nameOf (second) == juce::String ("Hook"));
    phazite::renameTrack (s.context, second, {});
    CHECK (nameOf (second) == juce::String ("Synth"));

    // Never saved: what the file holds of the track is no name.
    CHECK (phazite::test::copyTrack (song, second)[phazite::schema::trackName].toString().isEmpty());

    // Taken off, the track has its number again.
    phazite::removeDevice (song, phazite::getDevices (song, second).front());
    CHECK (nameOf (second) == number);
}

TEST_CASE ("Two tracks with one sound are numbered as they were made, moved or not, and an effect's preset names no track")
{
    TestSong s;
    auto& song = songOf (s);
    const auto a = phazite::addTrackAtEnd (s.context, false), b = phazite::addTrackAtEnd (s.context, false);
    s.setInstrument (b, phazite::devices::Synth::typeID);
    s.setInstrument (a, phazite::devices::Synth::typeID);
    const auto nameOf = [&song] (phazite::TrackID track) { return phazite::getTrackName (song, track); };
    CHECK (nameOf (a) == juce::String ("Synth"));
    CHECK (nameOf (b) == juce::String ("Synth 2"));

    // Moved above it.
    phazite::moveTracksTo (song, { b }, a, phazite::TrackDrop::before);
    REQUIRE (phazite::getTrackOrder (song).getPlace (b).index < phazite::getTrackOrder (song).getPlace (a).index);
    CHECK (nameOf (a) == juce::String ("Synth"));
    CHECK (nameOf (b) == juce::String ("Synth 2"));

    // An effect with a preset leaves it called as it was, and a track of effects alone by its number.
    const auto effect = s.addEffect (a, "phaziteCompressor");
    REQUIRE (phazite::loadPresetInto (s.context, effect, getPreset ("Compressor/Drums/Drum Bus Glue")));
    CHECK (nameOf (a) == juce::String ("Synth"));
}

TEST_CASE ("A track made for an instrument or a preset has no name of its own: it is called by the sound, coloured by what that says, and "
           "follows it")
{
    TestSong s;
    auto& song = songOf (s);
    REQUIRE (phazite::loadPreset (s.context, getPreset ("Synth/Bass/Acid Bass"), {}));
    const auto track = phazite::getAllPlaylistTracks (s.context).back();
    CHECK (phazite::getTrackName (song, track) == juce::String ("Acid Bass"));
    CHECK (valueOf (song, track).getOwnName().isEmpty());
    REQUIRE (phazite::getColourForName ("Acid Bass").has_value());
    CHECK (valueOf (song, track).colour == phazite::getColourForName ("Acid Bass"));
    s.setInstrument (track, phazite::devices::FmSynth::typeID);
    CHECK (phazite::getTrackName (song, track) == juce::String ("FM"));

    // An instrument alone, whose own name says what it is.
    const auto drums = phazite::getDeviceChannel (
        song, phazite::addDeviceTo (song, {}, s.findDeviceType (phazite::devices::DrumSampler::typeID), nullptr));
    CHECK (phazite::getTrackName (song, drums) == juce::String ("Drum Sampler"));
    CHECK (valueOf (song, drums).colour == phazite::getColourForName ("Drum Sampler"));
}

TEST_CASE ("A track whose instrument is a container is called by the first instrument in it, until the container is given a name")
{
    TestSong s;
    auto& song = songOf (s);
    const auto track = phazite::addTrackAtEnd (s.context, false);
    const auto container = phazite::addInstrumentContainer (s.context, track);
    REQUIRE (container.isValid());
    CHECK (phazite::getTrackName (song, track) == juce::String ("Container")); // nothing in it yet
    const auto chain = phazite::getChains (song, container).front();
    const auto inside = phazite::test::addOwnDeviceToChain (song, chain, phazite::devices::Synth::typeID);
    CHECK (phazite::getTrackName (song, track) == juce::String ("Synth"));
    REQUIRE (phazite::loadPresetInto (s.context, inside, getPreset ("Synth/Bass/Acid Bass")));
    CHECK (phazite::getTrackName (song, track) == juce::String ("Acid Bass"));
    phazite::setContainerName (song, container, "Layers");
    CHECK (phazite::getTrackName (song, track) == juce::String ("Layers"));

    // A number Phazite counts containers by is no name given; one too large to count by is, and reading it overflows nothing
    // (the nightly run's fuzzer, 2026-12-24: undefined behaviour, which only the sanitizers show).
    phazite::setContainerName (song, container, "Container 12");
    CHECK (phazite::getTrackName (song, track) == juce::String ("Acid Bass"));

    for (const juce::String name : { "Container 2147483648", "Container 99999999999999999999" })
    {
        phazite::setContainerName (song, container, name);
        CHECK (phazite::getTrackName (song, track) == name);
    }
}

TEST_CASE ("A sampler is called by the sample put on it, and by its own name with the one it comes with")
{
    TestSong s;
    auto& song = songOf (s);
    const auto track = phazite::addTrackAtEnd (s.context, false);
    const auto sampler = s.setInstrument (track, phazite::devices::Sampler::typeID);
    CHECK (phazite::getTrackName (song, track) == juce::String ("Sampler"));
    REQUIRE (phazite::setSampleFile (song, sampler, phazite::test::writeSound (s.getSoundsFolder().getChildFile ("Kalimba C4.wav"), 0.5)));
    CHECK (phazite::getTrackName (song, track) == juce::String ("Kalimba C4"));
    phazite::setFactorySample (song, sampler, 1);
    CHECK (phazite::getTrackName (song, track) == phazite::getSampleName (song, sampler));
    phazite::setFactorySample (song, sampler, 0);
    CHECK (phazite::getTrackName (song, track) == juce::String ("Sampler"));
}

TEST_CASE (
    "The views are told that tracks are called otherwise as an instrument comes, goes or has another sound, and not at a knob's turn "
    "nor an effect's preset")
{
    TestSong s;
    auto& song = songOf (s);
    const auto track = phazite::addTrackAtEnd (s.context, false);
    phazite::test::dispatchPendingMessages();
    Told told (s.context);

    const auto synth = s.setInstrument (track, phazite::devices::Synth::typeID);
    CHECK (told.takeAnyTrack());
    REQUIRE (phazite::loadPresetInto (s.context, synth, getPreset ("Synth/Bass/Acid Bass")));
    CHECK (told.takeAnyTrack());
    phazite::undo (song);
    CHECK (told.takeAnyTrack());
    s.setParameter (synth, "cutoff", 900.0f);
    CHECK_FALSE (told.takeAnyTrack());
    const auto effect = s.addEffect (track, "phaziteCompressor");
    REQUIRE (phazite::loadPresetInto (s.context, effect, getPreset ("Compressor/Drums/Drum Bus Glue")));
    CHECK_FALSE (told.takeAnyTrack());
    phazite::removeDevice (song, synth);
    CHECK (told.takeAnyTrack());
}

TEST_CASE ("The views are told that every track may be called otherwise as one of those called alike is renamed, taken out and undone, and "
           "as the chains of a container are put in another order")
{
    TestSong s;
    auto& song = songOf (s);
    const auto a = phazite::addTrackAtEnd (s.context, false), b = phazite::addTrackAtEnd (s.context, false);
    s.setInstrument (a, phazite::devices::Synth::typeID);
    s.setInstrument (b, phazite::devices::Synth::typeID);
    const auto nameOf = [&song] (phazite::TrackID track) { return phazite::getTrackName (song, track); };
    CHECK (nameOf (b) == juce::String ("Synth 2"));
    phazite::test::dispatchPendingMessages();
    Told told (s.context);

    phazite::renameTrack (s.context, a, "Lead");
    CHECK (nameOf (b) == juce::String ("Synth"));
    CHECK (told.takeAnyTrack());
    phazite::undo (song);
    CHECK (nameOf (b) == juce::String ("Synth 2"));
    CHECK (told.takeAnyTrack());
    phazite::deleteTracks (song, { a }, nullptr);
    CHECK (nameOf (b) == juce::String ("Synth"));
    CHECK (told.takeAnyTrack());

    // A container called by the first instrument in it.
    const auto layered = phazite::addTrackAtEnd (s.context, false);
    const auto container = phazite::addInstrumentContainer (s.context, layered);
    phazite::test::addOwnDeviceToChain (song, phazite::getChains (song, container).front(), phazite::devices::FmSynth::typeID);
    const auto second = phazite::addChain (s.context, container);
    phazite::test::addOwnDeviceToChain (song, second, phazite::devices::DrumSampler::typeID);
    CHECK (nameOf (layered) == juce::String ("FM"));
    told.takeAnyTrack();
    phazite::moveChain (song, second, 0);
    CHECK (nameOf (layered) == juce::String ("Drum Sampler"));
    CHECK (told.takeAnyTrack());
}

TEST_CASE ("A track's preset holds a name of its own alone, and one saved without a name is called by the preset")
{
    phazite::test::TemporaryFolder temp;
    TestSong s;
    auto& song = songOf (s);
    const auto track = phazite::addTrackAtEnd (s.context, false);
    s.setInstrument (track, phazite::devices::Synth::typeID);
    const auto nameLoaded = [&] (const juce::File& file)
    {
        REQUIRE (phazite::loadPreset (s.context, file, {}));
        return phazite::getTrackName (song, phazite::getAllPlaylistTracks (s.context).back());
    };

    const auto unnamed = temp.folder.getChildFile ("Glass Pad" + juce::String (phazite::presetExtension));
    REQUIRE (phazite::saveTrackPreset (s.context, track, unnamed));
    CHECK (nameLoaded (unnamed) == juce::String ("Glass Pad"));

    phazite::renameTrack (s.context, track, "Hook");
    const auto named = temp.folder.getChildFile ("Glass Pad 2" + juce::String (phazite::presetExtension));
    REQUIRE (phazite::saveTrackPreset (s.context, track, named));
    CHECK (nameLoaded (named) == juce::String ("Hook"));
}

TEST_CASE ("The sound's name is saved with the device, so that the song opens with its tracks called as they were")
{
    TestSong s;
    const auto track = phazite::addTrackAtEnd (s.context, false);
    const auto synth = s.setInstrument (track, phazite::devices::Synth::typeID);
    REQUIRE (phazite::loadPresetInto (s.context, synth, getPreset ("Synth/Bass/Acid Bass")));
    CHECK (phazite::test::copyDevice (songOf (s), synth)[phazite::schema::deviceSoundName].toString() == juce::String ("Acid Bass"));
    s.reopen();
    CHECK (phazite::getTrackName (songOf (s), track) == juce::String ("Acid Bass"));
}

TEST_CASE ("A version's changes call a track as its song does")
{
    TestSong s;
    auto& song = songOf (s);
    const auto track = phazite::addTrackAtEnd (s.context, false);
    const auto before = phazite::getSongState (song);
    s.setInstrument (track, phazite::devices::Synth::typeID);
    const auto after = phazite::getSongState (song);
    const auto nameIn = [] (const std::vector<phazite::SongChange>& changes)
    {
        juce::StringArray names;

        for (const auto& change : changes)
            names.add (change.name);

        return names;
    };
    CHECK (nameIn (phazite::findChanges (before, after)).contains ("Synth"));

    // Taken out, by the name it had.
    phazite::deleteTracks (song, { track }, nullptr);
    CHECK (nameIn (phazite::findChanges (after, phazite::getSongState (song))).contains ("Synth"));
}
