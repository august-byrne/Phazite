// SPDX-License-Identifier: AGPL-3.0-or-later
#include "ApplyFromTree.h"
#include "HostedDevice.h"
#include "PlanCheck.h"
#include "TestClips.h"
#include "TestDeviceValues.h"
#include "TestEngine.h"
#include "TestHelpers.h"
#include "TestPlugin.h"
#include "TestSong.h"
#include "TestTracks.h"
#include "UiTestHelpers.h"
#include "devices/drums/DrumSampler.h"
#include "devices/eq/Equalizer.h"
#include "devices/sampler/Sampler.h"
#include "devices/synth/Synth.h"
#include "model/arrangement/Outlines.h"
#include "model/arrangement/internal/ClipRenders.h"
#include "model/arrangement/internal/Clips.h"
#include "model/arrangement/internal/Outlines.h"
#include "model/arrangement/internal/Sections.h"
#include "model/arrangement/internal/Selection.h"
#include "model/arrangement/internal/Tracks.h"
#include "model/base/internal/Schema.h"
#include "model/commands/CommandRegistry.h"
#include "model/commands/internal/Undo.h"
#include "model/devices/internal/SamplerSound.h"
#include "model/engine/AudioFiles.h"
#include "model/mixer/FreezeModel.h"
#include "model/mixer/MixerModel.h"
#include "model/mixer/internal/Mixer.h"
#include "model/project/ProjectContext.h"
#include "model/project/internal/Project.h"
#include "model/project/internal/ProjectContext.h"
#include "model/transport/internal/Loop.h"
#include "model/transport/internal/Metronome.h"
#include "model/transport/internal/Playhead.h"
#include "model/transport/internal/Tempo.h"
#include "model/versions/internal/ApplySong.h"
#include "player/engine/internal/EngineContext.h"
#include "player/mixer/Freezing.h"
#include "player/playback/internal/PlaybackSession.h"
#include "player/playback/internal/SongPlayer.h"
#include "player/plugins/ReloadedPlugins.h"
#include "player/plugins/internal/PluginInstances.h"
#include "player/plugins/internal/SandboxedInstance.h"
#include "player/transport/internal/Playback.h"
#include "sandbox/client/Helper.h"
#include "sandbox/client/RemoteInstance.h"

#include <algorithm>
#include <memory>
#include <optional>
#include <vector>

namespace
{
phazite::BeatPosition beats (double b)
{
    return phazite::BeatPosition::fromBeats (b);
}

// "start-end" in the song's seconds, which failure messages show readably.
juce::String describe (const phazite::Song& song, phazite::BeatRange range)
{
    return juce::String (phazite::toSeconds (song, range.getStart()), 3) + "-"
           + juce::String (phazite::toSeconds (song, range.getEnd()), 3);
}

// A song at 120 BPM in 4/4, so a beat is half a second and a bar 2 seconds, with two tracks and the loop's, selection's and
// sections' commands, open in a project context of its own, whose session plays it.
struct Song
{
    Song()
    {
        tracks = phazite::ensureTracks (*song, 2);
        setSong (context, song.get());
        phazite::addSelectionCommands (registry, selection, range, &context);
        phazite::addSectionCommands (registry, selection);
        phazite::addLoopCommands (registry, selection, range);
    }

    ~Song() { setSong (context, nullptr); }

    phazite::Song& getSong() const { return *song; }

    phazite::ClipID addClip (int track, double start, double end)
    {
        const auto clip = phazite::insertMidiClip (getSong(), tracks[(size_t) track], { beats (start), beats (end) }, nullptr);
        REQUIRE (clip.isValid());
        return clip;
    }

    juce::String getLoop() const { return describe (*song, phazite::getLoopBeats (*song)); }
    juce::String getSongLoop() const { return describe (*song, phazite::getSongLoopBeats (*song)); }
    bool isLooping() const { return phazite::isLoopOn (*song); }
    bool isTicked (const char* id) const { return registry.find (id)->isTicked(); }
    double getPlayheadSeconds() const { return phazite::toSeconds (*song, phazite::getPlayheadBeat (*song)); }
    double getPlayStartSeconds() const { return phazite::toSeconds (*song, phazite::getPlayStartBeat (*song)); }

    phazite::Song::Ptr song = phazite::createSong();
    std::vector<phazite::TrackID> tracks;
    phazite::ProjectContext context { phazite::test::getEngineContext() };
    phazite::Selection& selection = phazite::getSelection (context);
    phazite::RangeSelection& range = phazite::getRangeSelection (context);
    phazite::CommandRegistry registry;
};
} // namespace

TEST_CASE ("The song's loop runs to the end of the bar its last clip ends in")
{
    Song song;
    CHECK (song.getSongLoop() == "0.000-2.000"); // an empty song: a bar

    song.addClip (0, 0.0, 4.0);
    CHECK (song.getSongLoop() == "0.000-2.000"); // ends on the first bar line

    song.addClip (1, 2.0, 4.5);
    CHECK (song.getSongLoop() == "0.000-4.000"); // half a beat into the second bar

    song.addClip (0, 12.0, 17.0);
    CHECK (song.getSongLoop() == "0.000-10.000"); // a beat into the fifth bar

    // Bars last longer at a slower tempo: 4 seconds at 60 BPM.
    Song slow;
    phazite::setTempo (slow.getSong(), 60.0);
    slow.addClip (0, 0.0, 6.0);
    CHECK (slow.getSongLoop() == "0.000-8.000");
}

TEST_CASE ("The loop follows the song as clips are added, moved, trimmed and deleted")
{
    Song song;
    phazite::loopSong (song.getSong());
    CHECK (song.isLooping());
    CHECK (phazite::doesLoopFollowSong (song.getSong()));
    CHECK (song.getLoop() == "0.000-2.000");

    const auto clip = song.addClip (0, 0.0, 8.0);
    phazite::test::dispatchPendingMessages();
    CHECK (song.getLoop() == "0.000-4.000");

    // Placed past the end, as the owner did: the loop grows.
    phazite::moveClip (song.getSong(), clip, beats (12.0), phazite::getClipTrack (song.getSong(), clip));
    phazite::test::dispatchPendingMessages();
    CHECK (song.getLoop() == "0.000-10.000");

    phazite::trimClipEnd (song.getSong(), clip,
                          phazite::getClipRange (song.getSong(), clip).getStart() + phazite::BeatDuration::fromBeats (2.0));
    phazite::test::dispatchPendingMessages();
    CHECK (song.getLoop() == "0.000-8.000");

    phazite::deleteClips (song.getSong(), { clip }, false);
    phazite::test::dispatchPendingMessages();
    CHECK (song.getLoop() == "0.000-2.000");

    // A tempo change moves where bars end: at 240 BPM a bar is a second.
    song.addClip (1, 0.0, 6.0);
    phazite::test::dispatchPendingMessages();
    CHECK (song.getLoop() == "0.000-4.000");
    phazite::setTempo (song.getSong(), 240.0);
    phazite::test::dispatchPendingMessages();
    CHECK (song.getLoop() == song.getSongLoop());
    CHECK (song.getLoop() != "0.000-4.000");
}

TEST_CASE ("Looping a range on purpose stops the loop following the song, until the song is looped again")
{
    Song song;
    song.addClip (0, 0.0, 8.0);
    phazite::test::dispatchPendingMessages();
    CHECK (song.getLoop() == "0.000-4.000");

    phazite::loopBeats (song.getSong(), { beats (2.0), beats (6.0) });
    CHECK_FALSE (phazite::doesLoopFollowSong (song.getSong()));
    CHECK (song.isLooping());
    CHECK (song.getLoop() == "1.000-3.000");

    song.addClip (1, 16.0, 24.0);
    phazite::test::dispatchPendingMessages();
    CHECK (song.getLoop() == "1.000-3.000");

    // An empty range is no loop: nothing changes.
    phazite::loopBeats (song.getSong(), { beats (10.0), beats (10.0) });
    CHECK (song.getLoop() == "1.000-3.000");

    phazite::loopSong (song.getSong());
    CHECK (phazite::doesLoopFollowSong (song.getSong()));
    CHECK (song.getLoop() == "0.000-12.000");
}

TEST_CASE ("A ruler reads and sets the loop in beats")
{
    Song song;
    song.addClip (0, 0.0, 8.0);
    phazite::loopSong (song.getSong());

    const auto loop = phazite::getLoopBeatRange (song.getSong());
    REQUIRE (loop.has_value());
    CHECK (loop->first == doctest::Approx (0.0));
    CHECK (loop->second == doctest::Approx (8.0));

    phazite::loopBeatRange (song.getSong(), 2.0, 6.0); // a beat is half a second
    CHECK (song.getLoop() == "1.000-3.000");
    CHECK (song.isLooping());
    CHECK_FALSE (phazite::doesLoopFollowSong (song.getSong()));

    // Nothing for an empty or backwards range; before the song's start is its start.
    phazite::loopBeatRange (song.getSong(), 6.0, 6.0);
    phazite::loopBeatRange (song.getSong(), 6.0, 2.0);
    CHECK (song.getLoop() == "1.000-3.000");
    phazite::loopBeatRange (song.getSong(), -2.0, 2.0);
    CHECK (song.getLoop() == "0.000-1.000");

    phazite::toggleLoop (song.getSong());
    CHECK_FALSE (phazite::getLoopBeatRange (song.getSong()).has_value());
}

TEST_CASE ("The song keeps the loop, where playback starts and the metronome on their beats, without undo steps")
{
    namespace schema = phazite::schema;
    Song song;
    auto& state = song.getSong();
    state.getHistory().clear();

    // Beats 4 to 12 looped and playback starting at beat 6: at 120 BPM, 2 to 6 seconds and 3. None is an undo step.
    phazite::loopBeatRange (state, 4.0, 12.0);
    phazite::movePlayhead (state, beats (6.0));
    phazite::setMetronomeOn (state, true);
    const auto element = phazite::test::copyWholeSong (state); // as the file holds them
    CHECK ((bool) element[schema::loop]);
    CHECK ((double) element[schema::loopStart] == doctest::Approx (4.0));
    CHECK ((double) element[schema::loopEnd] == doctest::Approx (12.0));
    CHECK ((double) element[schema::playStart] == doctest::Approx (6.0));
    CHECK ((bool) element[schema::metronome]);
    CHECK (song.getLoop() == "2.000-6.000");
    CHECK (song.isLooping());
    CHECK (song.getPlayStartSeconds() == doctest::Approx (3.0));
    CHECK (phazite::isMetronomeOn (state));
    CHECK_FALSE (state.getHistory().canUndo());

    // They keep their beats when the tempo changes, when the change is undone, and when the time signature changes, which
    // leaves their times too (a beat is a quarter note in 6/8 too: half a second at 120 BPM).
    phazite::setTempo (state, 60.0);
    CHECK (song.getLoop() == "4.000-12.000");
    CHECK (song.getPlayStartSeconds() == doctest::Approx (6.0));
    phazite::undo (state);
    CHECK (song.getLoop() == "2.000-6.000");
    CHECK (song.getPlayStartSeconds() == doctest::Approx (3.0));
    phazite::setTimeSignature (state, { 6, 8 });
    CHECK (song.getLoop() == "2.000-6.000");
    CHECK (song.getPlayStartSeconds() == doctest::Approx (3.0));
    CHECK (phazite::isLoopOn (state));
    CHECK (phazite::isMetronomeOn (state));
}

TEST_CASE ("The loop's commands turn looping on and off, and loop a selection, sections or the song")
{
    Song song;
    song.addClip (0, 0.0, 8.0);
    phazite::test::dispatchPendingMessages();

    // Loop: on and off. The loop is the song's either way.
    CHECK_FALSE (song.isLooping());
    CHECK_FALSE (song.isTicked ("transport.loop"));
    REQUIRE (song.registry.invoke ("transport.loop"));
    CHECK (song.isLooping());
    CHECK (song.isTicked ("transport.loop"));
    CHECK (song.isTicked ("transport.loopSong"));
    CHECK (song.getLoop() == "0.000-4.000");
    REQUIRE (song.registry.invoke ("transport.loop"));
    CHECK_FALSE (song.isLooping());
    CHECK_FALSE (song.isTicked ("transport.loopSong"));

    // Loop Selection loops the time range selected, or with none, the song, as Ctrl+L does in Ableton Live.
    REQUIRE (song.registry.invoke ("transport.loopSelection"));
    CHECK (song.isLooping());
    CHECK (song.isTicked ("transport.loopSong"));
    song.range.set ({ beats (2.0), beats (6.0) }, { song.tracks[0] });
    REQUIRE (song.registry.invoke ("transport.loopSelection"));
    CHECK (song.isLooping());
    CHECK (song.getLoop() == "1.000-3.000");
    CHECK (song.isTicked ("transport.loop"));
    CHECK_FALSE (song.isTicked ("transport.loopSong"));

    REQUIRE (song.registry.invoke ("transport.loopSong"));
    CHECK (song.getLoop() == "0.000-4.000");
    CHECK (song.isTicked ("transport.loopSong"));

    // Loop Section: from the first selected section's start to the last one's end.
    CHECK_FALSE (song.registry.invoke ("section.loop"));
    const auto verse = phazite::insertSection (song.getSong(), phazite::BeatPosition::fromBeats (8.0),
                                               { .name = "Verse", .length = phazite::BeatDuration::fromBeats (8.0) });
    const auto chorus = phazite::insertSection (song.getSong(), phazite::BeatPosition::fromBeats (16.0),
                                                { .name = "Chorus", .length = phazite::BeatDuration::fromBeats (8.0) });
    REQUIRE (verse.isValid());
    REQUIRE (chorus.isValid());
    song.selection.selectOnly (verse);
    song.selection.addToSelection (chorus);
    REQUIRE (song.registry.invoke ("section.loop"));
    CHECK (song.getLoop() == "4.000-12.000");
    CHECK_FALSE (phazite::doesLoopFollowSong (song.getSong()));
}

TEST_CASE ("Playback starts where the playhead was last put, and stopping goes back there")
{
    Song song;
    auto* session = getSession (song.context);
    REQUIRE (session != nullptr);

    // A click in a ruler puts the playhead there, and playback starts there from now on.
    phazite::movePlayhead (song.getSong(), beats (8.0));
    CHECK (song.getPlayStartSeconds() == doctest::Approx (4.0));
    CHECK (song.getPlayheadSeconds() == doctest::Approx (4.0));

    // Playback took the playhead on; stopping puts it back, so that the part can be heard again.
    session->locate (beats (18.0));
    CHECK (song.getPlayheadSeconds() == doctest::Approx (9.0));
    phazite::stopAndReturn (song.getSong());
    CHECK (song.getPlayheadSeconds() == doctest::Approx (4.0));
    CHECK_FALSE (phazite::isSongPlaying (song.getSong()));
}

TEST_CASE ("Page Down and Page Up go from section to section, back to the start of the one the playhead is in first")
{
    Song song; // 120 BPM
    auto& state = song.getSong();
    phazite::addTransportCommands (song.registry, song.selection, phazite::getPlaybackHost (phazite::test::getEngineContext()));
    CHECK_FALSE (song.registry.invoke ("transport.nextSection")); // greyed out without sections
    CHECK_FALSE (song.registry.invoke ("transport.previousSection"));

    // From bar 3 to 7 and from bar 9 to 13, with nothing between them.
    for (const auto start : { 8.0, 32.0 })
        REQUIRE (phazite::insertSection (state, beats (start), { .length = phazite::BeatDuration::fromBeats (16.0) }).isValid());

    const auto steps = state.getHistory().getUndoNames().size();
    const auto go = [&] (const char* command)
    {
        REQUIRE (song.registry.invoke (command));
        CHECK (phazite::getPlayStartBeat (state) == phazite::getPlayheadBeat (state)); // playback starts there, as after a click
        return phazite::getPlayheadBeat (state).inBeats();
    };

    phazite::movePlayhead (state, beats (3.0));
    CHECK (go ("transport.nextSection") == doctest::Approx (8.0));
    CHECK (go ("transport.nextSection") == doctest::Approx (32.0));
    CHECK (go ("transport.nextSection") == doctest::Approx (32.0)); // the last one's start
    phazite::movePlayhead (state, beats (40.0));
    CHECK (go ("transport.previousSection") == doctest::Approx (32.0)); // the start of the one it is in
    CHECK (go ("transport.previousSection") == doctest::Approx (8.0));
    CHECK (go ("transport.previousSection") == doctest::Approx (0.0)); // before the first, the song's start
    CHECK (go ("transport.previousSection") == doctest::Approx (0.0));
    phazite::movePlayhead (state, beats (27.0)); // between them
    CHECK (go ("transport.previousSection") == doctest::Approx (8.0));

    // While it plays, one started less than a second ago (two beats) counts as where it is.
    auto* session = getSession (song.context);
    REQUIRE (session != nullptr);
    session->play();
    session->locate (beats (33.5));
    REQUIRE (song.registry.invoke ("transport.previousSection"));
    CHECK (phazite::getPlayStartBeat (state) == beats (8.0));
    session->locate (beats (36.0));
    REQUIRE (song.registry.invoke ("transport.previousSection"));
    CHECK (phazite::getPlayStartBeat (state) == beats (32.0));

    // At the song's start already, or as good as: it plays on.
    phazite::movePlayhead (state, beats (0.0));
    session->locate (beats (1.5));
    REQUIRE (song.registry.invoke ("transport.previousSection"));
    CHECK (phazite::getPlayheadBeat (state) > beats (1.0));
    phazite::stopPlaying (state);
    CHECK (state.getHistory().getUndoNames().size() == steps); // no undo step, as for any place of the playhead's
}

TEST_CASE ("Go to start and end")
{
    Song song;
    phazite::addTransportCommands (song.registry, song.selection, phazite::getPlaybackHost (phazite::test::getEngineContext()));
    song.addClip (0, 2.0, 6.0); // ends 3 seconds in, inside the second bar

    // Home and End put the playhead at the song's start or its end (the end of the bar its last clip ends in), and
    // playback starts there.
    phazite::goToEnd (song.getSong());
    CHECK (song.getPlayheadSeconds() == doctest::Approx (4.0));
    CHECK (song.getPlayStartSeconds() == doctest::Approx (4.0));

    phazite::goToStart (song.getSong());
    CHECK (song.getPlayheadSeconds() == doctest::Approx (0.0));
    CHECK (song.getPlayStartSeconds() == doctest::Approx (0.0));

    // Their commands act on the selection's song.
    REQUIRE (song.registry.invoke ("transport.goToEnd"));
    CHECK (song.getPlayheadSeconds() == doctest::Approx (4.0));
    REQUIRE (song.registry.invoke ("transport.goToStart"));
    CHECK (song.getPlayheadSeconds() == doctest::Approx (0.0));

    // Without one, every transport command is greyed out.
    song.selection.setSong (nullptr);

    for (const auto* id : { "transport.playStop", "transport.playPause", "transport.goToStart", "transport.goToEnd",
                            "transport.previousSection", "transport.nextSection" })
    {
        CAPTURE (id);
        CHECK_FALSE (song.registry.find (id)->isEnabled());
        CHECK_FALSE (song.registry.invoke (id));
    }
}

TEST_CASE ("The song ends with the bar its last clip ends in, and its sections don't make it longer")
{
    Song song;
    const auto songEnd = [&song] { return juce::String (phazite::toSeconds (song.getSong(), phazite::getSongEnd (song.getSong())), 3); };
    CHECK (songEnd() == "0.000");                // without clips it ends where it starts,
    CHECK (song.getSongLoop() == "0.000-2.000"); // though it loops its first bar

    // An outline runs on past what is in it so far: its sections end with its last bar; the song's end doesn't.
    REQUIRE (phazite::applyOutline (song.getSong(), "rock")); // 96 bars
    CHECK (phazite::getSectionsEnd (song.getSong()).inBeats() == doctest::Approx (384.0));
    CHECK (songEnd() == "0.000");
    CHECK (song.getSongLoop() == "0.000-2.000");

    const auto clip = song.addClip (1, 2.0, 4.5); // half a beat into the second bar
    CHECK (songEnd() == "4.000");
    CHECK (song.getSongLoop() == "0.000-4.000");

    phazite::toggleClipsMuted (song.getSong(), { clip }); // a muted clip counts
    CHECK (songEnd() == "4.000");

    phazite::setTimeSignature (song.getSong(), { 3, 4 }); // beat 4.5 is in the second bar of three beats
    CHECK (songEnd() == "3.000");
}

TEST_CASE ("Go to End goes to the song's end, not to the end of its sections")
{
    Song song;
    phazite::addTransportCommands (song.registry, song.selection, phazite::getPlaybackHost (phazite::test::getEngineContext()));
    REQUIRE (phazite::applyOutline (song.getSong(), "rock"));

    phazite::movePlayhead (song.getSong(), beats (20.0));
    REQUIRE (song.registry.invoke ("transport.goToEnd"));
    CHECK (song.getPlayheadSeconds() == doctest::Approx (0.0)); // no clips: the song's start

    song.addClip (0, 0.0, 8.0);
    song.addClip (1, 2.0, 12.5); // ends half a beat into the fourth bar
    REQUIRE (song.registry.invoke ("transport.goToEnd"));
    CHECK (song.getPlayheadSeconds() == doctest::Approx (8.0));
    CHECK (song.getPlayStartSeconds() == doctest::Approx (8.0)); // playback starts there
    CHECK (song.getSongLoop() == "0.000-8.000");                 // where the loop ends
}

TEST_CASE ("The loop's functions")
{
    Song song;
    song.addClip (0, 0.0, 6.0); // the song is two bars, 0-4 seconds

    // Looping goes on and off; on, the loop goes around the song again while it follows the song.
    CHECK_FALSE (phazite::isLoopOn (song.getSong()));
    phazite::toggleLoop (song.getSong());
    CHECK (phazite::isLoopOn (song.getSong()));
    CHECK (phazite::isLoopingSong (song.getSong()));
    CHECK (song.getLoop() == "0.000-4.000");
    phazite::toggleLoop (song.getSong());
    CHECK_FALSE (phazite::isLoopOn (song.getSong()));
    CHECK_FALSE (phazite::isLoopingSong (song.getSong()));

    // The selected range, or the song while none is selected.
    song.range.set ({ beats (2.0), beats (4.0) }, { song.tracks[0] });
    phazite::loopSelection (song.getSong(), song.range);
    CHECK (song.getLoop() == "1.000-2.000");
    CHECK (phazite::isLoopOn (song.getSong()));
    CHECK_FALSE (phazite::isLoopingSong (song.getSong()));

    song.range.clear();
    phazite::loopSelection (song.getSong(), song.range);
    CHECK (phazite::isLoopingSong (song.getSong()));
    CHECK (song.getLoop() == "0.000-4.000");

    // Around sections, from the earliest start to the latest end; without sections, the loop stays.
    const auto first = phazite::getSection (
        song.getSong(), phazite::insertSection (song.getSong(), {}, { .name = "A", .length = phazite::BeatDuration::fromBeats (4.0) }));
    const auto third =
        phazite::getSection (song.getSong(), phazite::insertSection (song.getSong(), phazite::BeatPosition::fromBeats (8.0),
                                                                     { .name = "C", .length = phazite::BeatDuration::fromBeats (4.0) }));
    REQUIRE (first.has_value());
    REQUIRE (third.has_value());
    phazite::loopSections (song.getSong(), { *third, *first });
    CHECK (song.getLoop() == "0.000-6.000");
    CHECK_FALSE (phazite::isLoopingSong (song.getSong()));
    phazite::loopSections (song.getSong(), {});
    CHECK (song.getLoop() == "0.000-6.000");
}

TEST_CASE ("Stopping just after notes begin leaves nothing of them sounding, and goes back to the play start")
{
    // As when Stop comes just as the loop goes round and its first notes begin: a drum hit, or a synth note with a long
    // release, at the song's start, played, then stopped as soon as it is heard.
    phazite::test::HostedDevice device;

    const auto leftAfterStop = [&] (const char* type, int note, double length, float release, float drive = 0.0f)
    {
        const auto song = phazite::createSong();
        const auto track = phazite::getTrackIDs (*song)[0];
        std::vector<std::pair<juce::String, float>> values;

        if (release > 0.0f)
            values.push_back ({ "env1Release", release }); // the synth's amp envelope's

        if (drive > 0.0f)
            values.push_back ({ "drive", drive });

        phazite::test::setOwnInstrument (*song, track, type, values);

        const auto clip = phazite::test::addMidiClip (*song, track, { beats (0.0), beats (8.0) }, "Note");
        phazite::test::addMidiNote (*song, clip, note, beats (0.0), phazite::BeatDuration::fromBeats (length), 110);
        phazite::ProjectContext context { phazite::test::getEngineContext() }; // which plays it through Phazite's engine
        setSong (context, song.get());
        phazite::test::dispatchPendingMessages(); // the song handed to the engine for its next block

        phazite::playOrStop (*song);
        auto heard = false;
        device.process (40,
                        [&heard] (const juce::AudioBuffer<float>& buffer, int)
                        {
                            heard = buffer.getMagnitude (0, buffer.getNumSamples()) > 0.05f;
                            return heard;
                        });
        REQUIRE (heard);

        // Space: the block after it lets the notes go, and fades out those that had only just begun.
        phazite::playOrStop (*song);
        auto left = 0.0f;
        device.process (40,
                        [&left] (const juce::AudioBuffer<float>& buffer, int block)
                        {
                            if (block >= 2)
                                left = std::max (left, buffer.getMagnitude (0, buffer.getNumSamples()));

                            return false;
                        });

        // Back at the play start, though playback stopped within 200 ms of starting.
        CHECK (phazite::test::dispatchMessagesUntil ([&song] { return phazite::getPlayheadBeat (*song) == phazite::BeatPosition(); }));
        setSong (context, nullptr);
        return left;
    };

    CHECK (leftAfterStop (phazite::devices::DrumSampler::typeID, 36, 0.25, 0.0f) < 1.0e-4f);
    CHECK (leftAfterStop (phazite::devices::Synth::typeID, 60, 4.0, 400.0f) < 1.0e-4f);

    // Driven, where the DC blocker on the synth's sum plays: what it still rings with fades out once the notes have (the
    // second review's finding 1, 2026-11-15: its fade after Stop is still needed there).
    CHECK (leftAfterStop (phazite::devices::Synth::typeID, 60, 4.0, 400.0f, 12.0f) < 1.0e-4f);
}

namespace
{
// A song of two tracks, each a Synth playing a clip of notes, its cutoff automated on the first.
struct TwoSynths
{
    TwoSynths()
    {
        tracks = phazite::ensureTracks (*song, 2);

        for (const auto track : tracks)
        {
            synths.push_back (phazite::test::addOwnDevice (*song, track, phazite::devices::Synth::typeID));
            const auto clip = phazite::test::addMidiClip (*song, track, { beats (0.0), beats (8.0) });
            phazite::test::addMidiNote (*song, clip, track == tracks[0] ? 60 : 67, phazite::test::at (0.0), phazite::test::lasting (4.0));
        }
    }

    phazite::Song::Ptr song = phazite::createSong();
    std::vector<phazite::TrackID> tracks;
    std::vector<phazite::DeviceID> synths;
};

juce::String comparePlans (phazite::SongPlayer& kept, phazite::Song& song)
{
    return phazite::test::describeKeptPlanDifferences (kept, song).joinIntoString ("\n");
}
} // namespace

TEST_CASE ("Two tracks moved past each other, a version applied whose tracks hold each other's contents, and a master given another "
           "ID by a version play as a whole compile of the song does, notes and devices")
{
    // Known bug 145's review: a track's notes and audio are kept by its ID, and the plan after an edit must be the one a whole
    // compile makes. Three edits, each checked so: two tracks moved past each other (their places swapped, their IDs kept); a
    // version applied whose two tracks hold each other's contents (the versions' pass matches tracks by ID in place, so the
    // tracks keep their IDs and their names, devices and clips move between them); and the master given another ID by a version
    // applied, the one ID a version sets in place (ApplySong.cpp: makeTracksLike()).
    TwoSynths two;
    auto& song = *two.song;
    phazite::SongPlayer kept (song);
    REQUIRE (comparePlans (kept, song).isEmpty());

    // Their places swapped.
    phazite::moveTracksAfter (song, { two.tracks[0] }, two.tracks[1]);
    REQUIRE (phazite::getTrackIDs (song) == std::vector { two.tracks[1], two.tracks[0] });
    auto differences = comparePlans (kept, song);
    CHECK_MESSAGE (differences.isEmpty(), differences.toStdString());

    // A version in which each track's contents are under the other's ID, applied: each track keeps its ID, and takes what the
    // other held, its notes and devices.
    auto version = phazite::test::copyWholeSong (song);
    auto first = phazite::test::findTrackIn (version, two.tracks[0]);
    auto second = phazite::test::findTrackIn (version, two.tracks[1]);
    REQUIRE (first.isValid());
    REQUIRE (second.isValid());
    first.setProperty (phazite::schema::trackID, (juce::int64) two.tracks[1].getRaw(), nullptr);
    second.setProperty (phazite::schema::trackID, (juce::int64) two.tracks[0].getRaw(), nullptr);

    {
        const phazite::UndoStep step (song, "Apply Version");
        phazite::makeSongLike (song, version);
    }

    REQUIRE (phazite::getDevices (song, two.tracks[0]) == std::vector { two.synths[1] });
    REQUIRE (phazite::getDevices (song, two.tracks[1]) == std::vector { two.synths[0] });
    differences = comparePlans (kept, song);
    CHECK_MESSAGE (differences.isEmpty(), differences.toStdString());

    // The master, with an effect, given another ID by a version applied.
    phazite::test::addOwnDevice (song, phazite::getMasterID (song), phazite::devices::Equalizer::typeID);
    REQUIRE (comparePlans (kept, song).isEmpty());
    const auto otherID = phazite::TrackID::fromRaw (song.makeID());
    version = phazite::test::copyWholeSong (song);
    auto master = phazite::test::findTrackIn (version, phazite::getMasterID (song));
    REQUIRE (master.hasType (phazite::schema::MASTER));
    master.setProperty (phazite::schema::trackID, (juce::int64) otherID.getRaw(), nullptr);

    {
        const phazite::UndoStep step (song, "Apply Version");
        phazite::makeSongLike (song, version);
    }

    REQUIRE (phazite::getMasterID (song) == otherID);
    differences = comparePlans (kept, song);
    CHECK_MESSAGE (differences.isEmpty(), differences.toStdString());
}

TEST_CASE ("A tempo change places every kept audio clip again, where the new tempo plays it, without asking about its file")
{
    // Known bug 124's review: a player keeps each track's audio from plan to plan, placed in seconds; a tempo change moves
    // it, and the file it plays is the same. Phazite's clock held: within a second of its last ask, the disk isn't asked
    // about the file again (trustFilesMilliseconds, model/engine/AudioFiles.h).
    const phazite::test::HeldClock clock;
    phazite::test::TemporaryFolder temp;
    const auto song = phazite::createSong();
    const auto track = phazite::ensureTracks (*song, 1).front();
    const auto hit = phazite::test::writeSound (temp.folder.getChildFile ("Hit.wav"), 0.5);

    for (const auto seconds : { 0.0, 2.0 }) // beats 0 and 4 at 120 BPM
        REQUIRE (phazite::test::addAudioClip (*song, track, "Hit", hit, seconds, 0.5).isValid());

    phazite::SongPlayer kept (*song);
    const auto startsIn = [track] (const phazite::engine::Plan& plan)
    {
        std::vector<std::int64_t> starts;

        for (const auto& strip : plan.strips)
            if (strip.id == (std::int64_t) track.getRaw())
                for (const auto& region : strip.audio)
                    starts.push_back (region.start);

        return starts;
    };

    CHECK (startsIn (*kept.compile (44100.0, 512, std::nullopt)) == std::vector<std::int64_t> { 0, 88200 });

    phazite::setTempo (*song, 60.0);
    const auto asked = phazite::SongPlayer::countFilesAsked();
    const auto plan = kept.compile (44100.0, 512, std::nullopt);
    CHECK (startsIn (*plan) == std::vector<std::int64_t> { 0, 176400 }); // beat 4 at 60 BPM
    CHECK (phazite::SongPlayer::countFilesAsked() == asked);
    const auto differences = comparePlans (kept, *song);
    CHECK_MESSAGE (differences.isEmpty(), differences.toStdString());
}

TEST_CASE ("A check of a kept plan against a whole compile sees one state of the disk: a clip's render that lands between the two "
           "compiles is in neither")
{
    // A reversed clip plays Phazite's render of its file, which a job makes in the background while the song is checked, and a
    // file that isn't there yet is asked about at every plan. The check's two compiles must see the disk alike, or a render
    // that lands between them is in one plan alone and the check reports a difference the player didn't make. Here the render
    // is made between them; and the next check finds it in both.
    phazite::test::TemporaryFolder temp;
    const auto song = phazite::createSong();
    song->setCacheFolder (temp.folder.getChildFile ("Cache"));
    const auto track = phazite::ensureTracks (*song, 1).front();
    const auto tone = phazite::test::writeSound (temp.folder.getChildFile ("Tone.wav"), 1.0);
    const auto clip = phazite::test::addAudioClip (*song, track, "Tone", tone, 0.0, 1.0);
    REQUIRE (clip.isValid());

    {
        const phazite::UndoStep step (*song, "Reverse");
        phazite::setClipReversed (*song, clip, true);
    }

    // Its render named for the file as the disk says now: an earlier test's file may have had its path within the second
    // (TemporaryFolder), whose identity would be trusted.
    phazite::askFileIdentity (tone);
    const auto render = phazite::getPlayedFile (*song, clip);
    REQUIRE (render != tone);
    REQUIRE_FALSE (render.existsAsFile());

    phazite::SongPlayer kept (*song);
    auto differences =
        phazite::test::describeKeptPlanDifferences (kept, *song, [&song] { CHECK (phazite::renderMissingClipAudio (*song)); });
    REQUIRE (render.existsAsFile());
    CHECK_MESSAGE (differences.isEmpty(), differences.joinIntoString ("\n").toStdString());

    // The next check finds it there in both, and plays it.
    differences = phazite::test::describeKeptPlanDifferences (kept, *song);
    CHECK_MESSAGE (differences.isEmpty(), differences.joinIntoString ("\n").toStdString());
    const auto plan = kept.compile (44100.0, 512, std::nullopt);
    const auto strip = std::find_if (plan->strips.begin(), plan->strips.end(),
                                     [track] (const auto& each) { return each.id == (std::int64_t) track.getRaw(); });
    REQUIRE (strip != plan->strips.end());
    CHECK (strip->audio.size() == 1);
}

namespace
{
// The plan the song's playback session's player compiles next, from what it kept, against a fresh player's whole compile:
// both with the song's plug-ins, at the engine's rate and block size, live without Low Latency, while the session lends them
// its plug-ins as to a render (lendToRender()), as an export does. A line for each difference, none where they play alike.
juce::String compareSessionPlan (phazite::test::TestSong& s)
{
    phazite::test::dispatchPendingMessages(); // the session's own plan for what changed, first
    auto* session = phazite::getSession (s.context);
    REQUIRE (session != nullptr);
    auto& song = *phazite::findSong (s.context);
    const auto& engine = phazite::getPlaybackHost (phazite::test::getEngineContext()).getEngine();
    const auto rate = engine.getSampleRate();
    const auto block = engine.getMaximumBlockSize();
    REQUIRE (rate > 0.0);
    juce::StringArray differences;
    session->lendToRender (true);

    {
        // The whole compile sees the disk as the first saw it (PlanCheck.h: describeKeptPlanDifferences()).
        const auto kept = session->getPlayer().compile (rate, block, phazite::SongPlayer::Live {});
        const phazite::HeldFileIdentities held;
        const auto whole = phazite::SongPlayer (song, &session->getPlugins()).compile (rate, block, phazite::SongPlayer::Live {});
        differences = phazite::test::describePlanDifferences (*kept, *whole);
    }

    session->lendToRender (false);
    return differences.joinIntoString ("\n");
}
} // namespace

TEST_CASE ("The player of a song's playback session plays as a fresh player's whole compile through knobs, sounds, switches, a "
           "plug-in reloaded, a freeze and a Save As")
{
    // Each part the session's player keeps from plan to plan is kept with the values it was compiled from
    // (player/playback/internal/SongPlayer.h), while the session takes values set by hand into what plays at once
    // (SongPlayer::takeDevice()) and loads sounds set in place there: after each step, its next plan against a whole compile.
    namespace dev = phazite::devices;
    const phazite::test::TestPlugin testPlugin;
    phazite::test::TestSong s;
    auto& song = *phazite::findSong (s.context);
    const auto check = [&s] (const char* after)
    {
        INFO (after);
        const auto differences = compareSessionPlan (s);
        CHECK_MESSAGE (differences.isEmpty(), differences.toStdString());
    };

    const auto synthTrack = s.firstTrack;
    const auto synth = s.setInstrument (synthTrack, dev::Synth::typeID);
    s.addNote (s.addMidiClip (synthTrack, 0.0, 8.0), 60, 0.0, 2.0);
    const auto samplerTrack = s.addTrack ("Sampler");
    const auto sampler = s.setInstrument (samplerTrack, dev::Sampler::typeID);
    s.addNote (s.addMidiClip (samplerTrack, 0.0, 8.0), 60, 0.0, 2.0);
    const auto plugin = phazite::test::TestPlugin::add (song, synthTrack);
    s.waitForPlugins();
    check ("the song made");

    // A knob turned, its Undo and Redo.
    s.setParameter (synth, "cutoff", 1200.0f);
    check ("a knob turned");
    phazite::undo (song);
    check ("a knob turned, undone");
    phazite::redo (song);
    check ("a knob turned, done again");

    // A sound set in place, and undone.
    const auto kick = phazite::test::writeSound (s.getSoundsFolder().getChildFile ("Kick.wav"), 0.2);

    {
        const phazite::UndoStep step (song, "Set Sample");
        REQUIRE (phazite::setSampleFile (song, sampler, kick));
    }

    check ("a sample set");
    phazite::undo (song);
    check ("a sample set, undone");

    // A device switched off and on.
    phazite::setDeviceOn (s.context, synth, false);
    check ("a device switched off");
    phazite::setDeviceOn (s.context, synth, true);
    check ("a device switched on");

    // The plug-in's gain automated, and the plug-in crashed and reloaded.
    s.addAutomation ({ plugin, phazite::test::TestPlugin::gainID },
                     { { phazite::test::at (0.0), 0.2f }, { phazite::test::at (4.0), 0.9f } });
    check ("a plug-in's parameter automated");
    auto* instance = phazite::findPluginInstance (song, plugin);
    REQUIRE (instance != nullptr);
    instance->getRemote().getHelper().kill();
    REQUIRE (phazite::test::dispatchMessagesUntil ([&] { return phazite::hasCrashed (song, plugin); }));
    auto reloaded = std::make_shared<std::optional<std::optional<juce::String>>>();
    phazite::reloadDevice (s.context, plugin, [reloaded] (std::optional<juce::String> problem) { *reloaded = problem; });
    REQUIRE (phazite::test::dispatchMessagesUntil ([reloaded] { return reloaded->has_value(); }));
    REQUIRE_FALSE (reloaded->value().has_value());
    check ("a plug-in reloaded");

    // The synth's track frozen and unfrozen.
    phazite::getSelection (s.context).selectOnly (synthTrack);
    s.renders.finished.clear();
    phazite::toggleFreeze (s.context, s.renders);
    REQUIRE (phazite::test::dispatchMessagesUntil ([&s] { return ! s.renders.finished.isEmpty(); }));
    REQUIRE (phazite::isFrozen (s.context, synthTrack));
    check ("a track frozen");
    phazite::unfreezeTrack (s.context, synthTrack);
    check ("a track unfrozen");

    // Saved as another project in another folder: its files found there.
    phazite::test::TemporaryFolder elsewhere;
    std::optional<juce::Result> moved;
    const auto copying = s.getProject().moveTo (elsewhere.folder, "Moved", [&moved] (const juce::Result& r) { moved = r; });
    REQUIRE (phazite::test::dispatchMessagesUntil ([&moved] { return moved.has_value(); }));
    REQUIRE (moved->wasOk());
    check ("a Save As");
}

TEST_CASE ("A plug-in's instance set anew, as it reloads and as its device comes back, is told apart by a serial it never had")
{
    // What plays a plug-in's automation keys its parameters' steps by the instance (SongPlayer.h: CurveOwner), which another
    // instance on the same device could take the place of at the same address: the serial tells them apart.
    const phazite::test::TestPlugin testPlugin;
    phazite::test::TestSong s;
    auto& song = *phazite::findSong (s.context);
    phazite::DeviceID plugin;

    {
        const phazite::UndoStep step (song, "Add Device");
        plugin = phazite::test::TestPlugin::add (song, s.firstTrack);
    }

    s.waitForPlugins();
    const auto first = phazite::getPluginSerial (song, plugin);
    CHECK (first != 0);

    // Crashed and reloaded in a new helper: the same instance, another remote.
    phazite::findPluginInstance (song, plugin)->getRemote().getHelper().kill();
    REQUIRE (phazite::test::dispatchMessagesUntil ([&] { return phazite::hasCrashed (song, plugin); }));
    auto reloaded = std::make_shared<bool> (false);
    phazite::reloadDevice (s.context, plugin, [reloaded] (std::optional<juce::String>) { *reloaded = true; });
    REQUIRE (phazite::test::dispatchMessagesUntil ([reloaded] { return *reloaded; }));
    const auto second = phazite::getPluginSerial (song, plugin);
    CHECK (second != first);

    // Taken away and brought back by Undo and Redo: opened anew.
    phazite::undo (song);
    phazite::test::dispatchPendingMessages();
    CHECK (phazite::getPluginSerial (song, plugin) == 0);
    phazite::redo (song);
    s.waitForPlugins();
    const auto third = phazite::getPluginSerial (song, plugin);
    CHECK (third != 0);
    CHECK (third != first);
    CHECK (third != second);
}
