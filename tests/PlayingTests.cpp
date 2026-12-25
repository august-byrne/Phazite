// SPDX-License-Identifier: AGPL-3.0-or-later
// What editing asks of what plays a song, and tells it (src/model/base/internal/Playing.h): of a song that nobody plays, of one
// that a stand-in plays, and of one that a project's playback session plays.
#include "TestDeviceValues.h"
#include "TestHelpers.h"
#include "devices/synth/Synth.h"
#include "model/arrangement/internal/Tracks.h"
#include "model/base/Beats.h"
#include "model/base/ParameterRef.h"
#include "model/base/Song.h"
#include "model/base/internal/Playing.h"
#include "model/devices/internal/Parameters.h"
#include "model/midi/internal/MidiLinks.h"
#include "model/playback/internal/PlaybackSession.h"
#include "model/project/ProjectContext.h"
#include "model/project/internal/Project.h"
#include "model/project/internal/ProjectContext.h"
#include "model/transport/internal/LiveTrack.h"
#include "model/transport/internal/Playhead.h"

#include <optional>
#include <vector>

namespace
{
using phazite::BeatPosition;
using phazite::DeviceID;
using phazite::getCurrentValue;
using phazite::getLiveMidiTrack;
using phazite::getPlayheadBeat;
using phazite::getPlayStartBeat;
using phazite::isRecording;
using phazite::isRendering;
using phazite::isSongPlaying;
using phazite::movePlayhead;
using phazite::ParameterRef;
using phazite::ProjectContext;
using phazite::Song;
using phazite::TrackID;

BeatPosition beat (double beats)
{
    return BeatPosition::fromBeats (beats);
}

// Plays a song, for all that editing can tell: it answers as the test sets it, and keeps what it is told.
class PlayingStandIn final : public phazite::Playing
{
public:
    explicit PlayingStandIn (Song& s)
        : song (s)
    {
        song.setPlaying (this);
    }

    ~PlayingStandIn() override { song.setPlaying (nullptr); }

    bool isPlaying() const override { return plays; }
    BeatPosition getPlayhead() const override { return playhead; }
    bool isRecording() const override { return records; }
    bool isRendering() const override { return renders; }

    std::optional<float> getPlayedValue (const ParameterRef& parameter, bool withModulation) const override
    {
        return parameter == moved ? std::optional (withModulation ? modulated : automated) : std::nullopt;
    }

    double getLatencySeconds (DeviceID) const override { return 0.0; }
    TrackID getLiveTrack() const override { return liveTrack; }
    void movePlayhead (BeatPosition position) override { moves.push_back (position); }
    void play() override { plays = true; }
    bool playNotes (TrackID, const std::vector<int>&, int, int) override { return false; }
    void stopNotes (TrackID) override {}
    void playPad (DeviceID, int) override {}
    void setMidiLearning (bool starts) override { learning.push_back (starts ? "starts" : "ends"); }
    void followMidiLinks() override { learning.push_back (juce::String ((int) phazite::getMidiLinks (song).size()) + " linked"); }
    void setBounceBeside (const juce::File&, const phazite::TempoMapValue&) override {}
    void clearBounceBeside() override {}
    void hearBounce (bool) override {}

    bool plays = false, records = false, renders = false;
    BeatPosition playhead;
    TrackID liveTrack;
    std::vector<BeatPosition> moves;

    ParameterRef moved; // the one parameter that something moves, and what it plays, without its modulation and with it
    float automated = 0.0f, modulated = 0.0f;

    std::vector<juce::String> learning; // what it was told of MIDI learning and the links, in order

private:
    Song& song;

    JUCE_DECLARE_NON_COPYABLE (PlayingStandIn)
};
} // namespace

TEST_CASE ("A song that nobody plays is stopped, its playhead where playback starts")
{
    const auto song = phazite::createSong();
    CHECK (song->getPlaying() == nullptr);
    CHECK_FALSE (isSongPlaying (*song));
    CHECK_FALSE (isRecording (*song));
    CHECK_FALSE (isRendering (*song));
    CHECK_FALSE (getLiveMidiTrack (*song).isValid());
    CHECK (getPlayheadBeat (*song) == beat (0.0));

    movePlayhead (*song, beat (6.0));
    CHECK (getPlayStartBeat (*song) == beat (6.0));
    CHECK (getPlayheadBeat (*song) == beat (6.0));
}

TEST_CASE ("Editing asks what plays the song, and tells it, through the one set on the song")
{
    const auto song = phazite::createSong();
    const auto track = phazite::getTrackIDs (*song).front();
    const auto folder = phazite::addTrackAtEnd (*song, true, nullptr);

    {
        PlayingStandIn playing (*song);
        CHECK (song->getPlaying() == &playing);
        CHECK_FALSE (isSongPlaying (*song));
        CHECK_FALSE (isRecording (*song));

        playing.plays = true;
        CHECK (isSongPlaying (*song));
        CHECK_FALSE (isRecording (*song));
        playing.records = true;
        CHECK (isRecording (*song));
        CHECK_FALSE (isRendering (*song));
        playing.renders = true;
        CHECK (isRendering (*song));
        playing.playhead = beat (3.5);
        CHECK (getPlayheadBeat (*song) == beat (3.5));

        // Where playback starts is the song's, set whatever plays it; the playhead goes there as what plays it moves it.
        movePlayhead (*song, beat (8.0));
        CHECK (getPlayStartBeat (*song) == beat (8.0));
        CHECK (getPlayheadBeat (*song) == beat (3.5));
        REQUIRE (playing.moves.size() == 1);
        CHECK (playing.moves.front() == beat (8.0));

        // The track that live MIDI is sent to, if it is one that live MIDI can play.
        CHECK_FALSE (getLiveMidiTrack (*song).isValid());
        playing.liveTrack = track;
        CHECK (getLiveMidiTrack (*song) == track);
        playing.liveTrack = folder;
        CHECK_FALSE (getLiveMidiTrack (*song).isValid());
    }

    CHECK (song->getPlaying() == nullptr);
    CHECK_FALSE (isSongPlaying (*song));
    CHECK (getPlayheadBeat (*song) == beat (8.0));
}

TEST_CASE ("A parameter's value is what it played last where something moves it, and else what was set by hand")
{
    const auto song = phazite::createSong();
    const auto synth = phazite::test::setOwnInstrument (*song, phazite::getTrackIDs (*song).front(), phazite::devices::Synth::typeID);
    const ParameterRef cutoff { synth, "cutoff" }, resonance { synth, "resonance" };
    phazite::test::setValueAsControl (*song, cutoff, 2000.0f);
    phazite::test::setValueAsControl (*song, resonance, 0.5f);
    CHECK (getCurrentValue (*song, cutoff, true) == doctest::Approx (2000.0f)); // nobody plays it

    {
        PlayingStandIn playing (*song);
        CHECK (getCurrentValue (*song, cutoff, true) == doctest::Approx (2000.0f)); // nothing moves it

        playing.moved = cutoff;
        playing.automated = 500.0f;
        playing.modulated = 750.0f;
        CHECK (getCurrentValue (*song, cutoff, true) == doctest::Approx (750.0f));
        CHECK (getCurrentValue (*song, cutoff, false) == doctest::Approx (500.0f));
        CHECK (getCurrentValue (*song, resonance, true) == doctest::Approx (0.5f));
        CHECK (phazite::getValueSetByHand (*song, cutoff) == doctest::Approx (2000.0f));
    }

    CHECK (getCurrentValue (*song, cutoff, true) == doctest::Approx (2000.0f));
}

TEST_CASE ("What plays the song hears that a parameter learns, and follows the link made before learning ends")
{
    const auto song = phazite::createSong();
    const auto synth = phazite::test::setOwnInstrument (*song, phazite::getTrackIDs (*song).front(), phazite::devices::Synth::typeID);
    const ParameterRef cutoff { synth, "cutoff" }, resonance { synth, "resonance" };
    phazite::MidiLinker linker (*song);

    // With nobody to play the song, a controller is linked all the same.
    linker.startLearning (cutoff);
    linker.take ({ 2, 74 }, 64);
    CHECK_FALSE (linker.getLearning().has_value());
    CHECK (phazite::findLinkedParameter (*song, { 2, 74 }) == cutoff);

    PlayingStandIn playing (*song);
    linker.startLearning (resonance);
    CHECK (playing.learning == std::vector<juce::String> { "starts" });
    linker.take ({ 2, 75 }, 64);
    CHECK (playing.learning == std::vector<juce::String> { "starts", "2 linked", "ends" });

    // Learning that ends without a link follows none: it can end in a listener's call.
    linker.startLearning (cutoff);
    linker.cancelLearning();
    CHECK (playing.learning == std::vector<juce::String> { "starts", "2 linked", "ends", "starts", "ends" });
}

TEST_CASE ("A project's session plays its song from its making until it goes")
{
    const auto song = phazite::createSong(), other = phazite::createSong();

    {
        ProjectContext context { phazite::test::getEngineContext() };
        setSong (context, song.get());
        CHECK (song->getPlaying() != nullptr);
        CHECK (other->getPlaying() == nullptr);

        setSong (context, other.get());
        CHECK (song->getPlaying() == nullptr);
        CHECK (other->getPlaying() != nullptr);

        setSong (context, nullptr);
        CHECK (other->getPlaying() == nullptr);

        setSong (context, song.get());
        CHECK (song->getPlaying() != nullptr);
    }

    CHECK (song->getPlaying() == nullptr); // gone with the context
}

TEST_CASE ("A project that the engine doesn't play is stopped, its playhead where playback starts")
{
    const auto first = phazite::createSong(), second = phazite::createSong();
    ProjectContext firstContext { phazite::test::getEngineContext() }, secondContext { phazite::test::getEngineContext() };
    setSong (firstContext, first.get());
    movePlayhead (*first, beat (4.0));
    CHECK (getPlayheadBeat (*first).inBeats() == doctest::Approx (4.0));

    setSong (secondContext, second.get()); // which the engine plays from now on
    REQUIRE (phazite::findPlayingSession (*second) != nullptr);
    REQUIRE (phazite::findPlayingSession (*first) == nullptr);
    REQUIRE (first->getPlaying() != nullptr);
    movePlayhead (*second, beat (2.0));
    phazite::getSession (secondContext)->play();
    CHECK (isSongPlaying (*second));
    CHECK_FALSE (isSongPlaying (*first));
    CHECK (getPlayheadBeat (*first) == beat (4.0));
    phazite::getSession (secondContext)->stop();

    // Its playhead put elsewhere, it plays from there once it plays, and the engine's playhead stays the other project's.
    movePlayhead (*second, beat (2.0));
    movePlayhead (*first, beat (12.0));
    CHECK (getPlayheadBeat (*first) == beat (12.0));
    CHECK (getPlayheadBeat (*second).inBeats() == doctest::Approx (2.0));

    // No note of it is heard either, and what a render has is asked of each for itself.
    CHECK_FALSE (first->getPlaying()->playNotes (phazite::getTrackIDs (*first).front(), { 60 }, 100, 1));
    phazite::getSession (secondContext)->lendToRender (true);
    CHECK (isRendering (*second));
    CHECK_FALSE (isRendering (*first));
    phazite::getSession (secondContext)->lendToRender (false);
    CHECK_FALSE (isRendering (*second));

    setSong (secondContext, nullptr);
    setSong (firstContext, nullptr);
}
