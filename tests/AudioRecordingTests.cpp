// SPDX-License-Identifier: AGPL-3.0-or-later
// Recording audio (src/player/transport/RecordingModel.h, internal/AudioRecorder.h, internal/Take.h; roadmap step 3.4): a
// track's input, how it is heard and armed, and takes recorded through Phazite's engine, whose device's output comes back
// into its input a block later, as a cable from an audio interface's output to its input would bring it: the metronome's
// clicks, recorded, show where Phazite puts what comes in.
#include "EnginePlayback.h"
#include "RealTimePlayback.h"
#include "TestAudioDevice.h"
#include "TestClips.h"
#include "TestDeviceValues.h"
#include "TestEngine.h"
#include "TestHelpers.h"
#include "TestSong.h"
#include "UiTestHelpers.h"
#include "UndoCheck.h"
#include "model/arrangement/ClipTakes.h"
#include "model/arrangement/PlaylistModel.h"
#include "model/arrangement/TimelineModel.h"
#include "model/arrangement/internal/AudioClips.h"
#include "model/arrangement/internal/Clips.h"
#include "model/arrangement/internal/Tracks.h"
#include "model/automation/AutomationModel.h"
#include "model/base/internal/Schema.h"
#include "model/commands/internal/Undo.h"
#include "model/engine/AudioFiles.h"
#include "model/mixer/MixerModel.h"
#include "model/mixer/internal/Mixer.h"
#include "model/project/ProjectContext.h"
#include "model/project/internal/Project.h"
#include "model/project/internal/ProjectContext.h"
#include "model/transport/TransportModel.h"
#include "model/transport/internal/Loop.h"
#include "model/transport/internal/Metronome.h"
#include "model/transport/internal/Playhead.h"
#include "model/transport/internal/Tempo.h"
#include "player/engine/internal/AudioIO.h"
#include "player/engine/internal/EngineContext.h"
#include "player/playback/internal/PlaybackHost.h"
#include "player/playback/internal/PlaybackSession.h"
#include "player/transport/RecordingModel.h"
#include "player/transport/internal/AudioRecorder.h"
#include "player/transport/internal/Playback.h"
#include "player/transport/internal/Recording.h"
#include "player/transport/internal/Take.h"

#include <algorithm>
#include <array>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace
{
using phazite::test::RealTimePlayback;

// Where the clicks start: each first sample that isn't silent after a quiet stretch. The metronome's clicks start on their
// beats, and the silence between them comes back in, and into the file, as silence.
std::vector<juce::int64> findClicks (const std::vector<float>& song, double rate)
{
    std::vector<juce::int64> clicks;
    const auto quiet = (juce::int64) (0.05 * rate);
    juce::int64 lastLoud = -quiet;

    for (size_t i = 0; i < song.size(); ++i)
    {
        if (std::abs (song[i]) > 1.0e-6f)
        {
            if ((juce::int64) i - lastLoud >= quiet)
                clicks.push_back ((juce::int64) i);

            lastLoud = (juce::int64) i;
        }
    }

    return clicks;
}

} // namespace

TEST_CASE ("A track's input lists the device's inputs, alone and in pairs, is one undo step, and is heard while armed")
{
    phazite::ProjectContext context { phazite::test::getEngineContext() };
    auto song = phazite::createSong();
    const RealTimePlayback playback; // a device with two inputs
    setSong (context, song.get());
    const auto track = phazite::getTrackIDs (*song).front();

    const auto inputs = phazite::getAudioInputs (context);
    REQUIRE (inputs.size() == 3);
    CHECK (inputs[0].name == juce::String ("In 1"));
    CHECK (inputs[1].name == juce::String ("In 2"));
    CHECK (inputs[2].name == juce::String ("In 1+2"));
    CHECK (inputs[2].numChannels == 2);

    // Without an input, a track can't be armed.
    CHECK (phazite::canRecordAudio (context, track));
    CHECK (phazite::getTrackInput (context, track).isEmpty());
    phazite::setArmed (context, track, true);
    CHECK_FALSE (phazite::isArmed (context, track));

    phazite::setTrackInput (context, track, "1+2");
    CHECK (phazite::getTrackInput (context, track) == juce::String ("1+2"));
    CHECK (phazite::getLastInput (context) == juce::String ("1+2"));
    CHECK (song->getHistory().getUndoName() == juce::String ("Change Input"));
    phazite::setArmed (context, track, true);
    CHECK (phazite::isArmed (context, track));
    CHECK (phazite::getArmedTracks (context) == std::vector { track });
    CHECK (phazite::getInputMonitoring (context, track) == phazite::InputMonitoring::whileArmed);
    phazite::setInputMonitoring (context, track, phazite::InputMonitoring::never);
    CHECK (phazite::getInputMonitoring (context, track) == phazite::InputMonitoring::never);
    CHECK (song->getHistory().getUndoName() == juce::String ("Change Input Monitoring"));

    // Undoing the input leaves the track without one, and disarmed; arming is no undo step and isn't saved.
    phazite::undo (*song);
    phazite::undo (*song);
    CHECK (phazite::getTrackInput (context, track).isEmpty());
    CHECK_FALSE (phazite::isArmed (context, track));
    CHECK_FALSE (phazite::test::copyWholeSong (*song).toXmlString().contains ("armed")); // the song whole, as it is saved

    // A track with an instrument plays what is played on MIDI instead.
    phazite::setTrackInput (context, track, "1");
    phazite::test::setOwnInstrument (*song, track, "phaziteSynth");
    CHECK_FALSE (phazite::canRecordAudio (context, track));
    phazite::setArmed (context, track, true);
    CHECK_FALSE (phazite::isArmed (context, track));
    setSong (context, nullptr);
}

//==============================================================================
// Takes driven a block at a time (EnginePlayback.h): the device's outputs come back into its inputs a block later, which it
// reports as its inputs' delay, so that the metronome's clicks, recorded, land where they played, to the sample.
namespace
{
using phazite::test::EnginePlayback;
using phazite::test::TestSong;

// A song at 120 BPM with the metronome on, whose recordings go into its project's Audio folder, its first track
// recording input 1, unheard (its sound would come back into its input), armed.
struct EngineStudio
{
    EngineStudio()
    {
        song.setTempo (120.0);
        song.setSwitch ("transport.metronome", true);
        song.setSwitch ("transport.countIn", false);
        phazite::setTrackInput (song.context, song.firstTrack, "1");
        phazite::setInputMonitoring (song.context, song.firstTrack, phazite::InputMonitoring::never);
        phazite::setArmed (song.context, song.firstTrack, true);
        REQUIRE (phazite::isArmed (song.context, song.firstTrack));
        song.context.getSongHistory()->clear();
    }

    bool isRecording() const { return song.commands.find ("transport.record")->isTicked(); }

    // Records for so long, from where playback starts or the song is.
    void record (double seconds)
    {
        song.run ("transport.record");
        REQUIRE (isRecording());
        playback.play (seconds);
        song.run ("transport.record");
        CHECK_FALSE (isRecording());
    }

    // Where the clicks start in the song as Phazite's engine renders it, from its start.
    std::vector<juce::int64> renderClicks (double seconds)
    {
        const auto audio = phazite::renderWithOwnEngine (*phazite::findSong (song.context), (int) (seconds * EnginePlayback::sampleRate),
                                                         EnginePlayback::sampleRate, EnginePlayback::blockSize);
        return findClicks ({ audio.getReadPointer (0), audio.getReadPointer (0) + audio.getNumSamples() }, EnginePlayback::sampleRate);
    }

    TestSong song;
    EnginePlayback playback { EnginePlayback::Input::loopback };
};

// The clicks' first sample that isn't silent, on a beat (EnginePlayback::sampleRate): a click starts at no level.
juce::int64 clickOn (double beat)
{
    return (juce::int64) std::llround (beat * 24000.0) + 1;
}
} // namespace

TEST_CASE (
    "How loud an armed track's input comes in is that of its channel, or of its pair's two, whatever its devices, fader and switches")
{
    EngineStudio studio;
    auto& context = studio.song.context;
    auto& song = *phazite::findSong (context);
    const auto track = studio.song.firstTrack;
    auto level = phazite::getInputLevel (context, track);

    // A block in which each input has a level of its own, and what the track's input measures of it.
    const auto play = [&level] (float first, float second)
    {
        phazite::test::dispatchPendingMessages();
        const std::vector<float> one (EnginePlayback::blockSize, first), two (EnginePlayback::blockSize, second);
        const float* in[] = { one.data(), two.data() };
        juce::AudioBuffer<float> out (2, EnginePlayback::blockSize);
        level.refresh();
        juce::ignoreUnused (level.getAndClearLevel (0), level.getAndClearLevel (1)); // what came before
        phazite::getPlaybackHost (phazite::test::getEngineContext())
            .getEngine()
            .process (in, 2, out.getArrayOfWritePointers(), 2, EnginePlayback::blockSize);
        return std::array { level.getAndClearLevel (0), level.getAndClearLevel (1) };
    };
    const auto inDecibels = [] (float gain) { return doctest::Approx (juce::Decibels::gainToDecibels (gain)); };

    CHECK (level.isMeasuring());
    CHECK (play (0.5f, 0.25f)[0] == inDecibels (0.5f));
    CHECK (level.getNumChannels() == 1);

    // Heard, turned down and muted: what comes in is as loud.
    phazite::setInputMonitoring (context, track, phazite::InputMonitoring::whileArmed);
    phazite::setChannelVolume (song, track, -40.0f);
    phazite::toggleMute (context, track);
    CHECK (play (0.5f, 0.25f)[0] == inDecibels (0.5f));

    // Another input of its, and a pair, while it stays armed; and the highest of either.
    phazite::setTrackInput (context, track, "2");
    REQUIRE (phazite::isArmed (context, track));
    CHECK (play (0.5f, 0.25f)[0] == inDecibels (0.25f));
    phazite::setTrackInput (context, track, "1+2");
    REQUIRE (phazite::isArmed (context, track));
    const auto pair = play (0.125f, 0.25f);
    CHECK (level.getNumChannels() == 2);
    CHECK (pair[0] == inDecibels (0.125f));
    CHECK (pair[1] == inDecibels (0.25f));
    CHECK (level.getHighestLevel() == inDecibels (0.5f));

    // An input that the device doesn't have, alone or as a pair's second: nothing to measure.
    for (const auto* input : { "3", "2+3" })
    {
        CAPTURE (std::string (input));
        phazite::setTrackInput (context, track, input);
        phazite::test::dispatchPendingMessages();
        CHECK (phazite::isArmed (context, track));
        CHECK_FALSE (level.isMeasuring());
    }

    // Nor while the track isn't armed.
    phazite::setTrackInput (context, track, "1");
    CHECK (level.isMeasuring());
    phazite::setArmed (context, track, false);
    CHECK_FALSE (level.isMeasuring());
    CHECK (level.getNumChannels() == 0);
}

TEST_CASE ("What comes into an armed track's input while recording becomes a clip there, to the sample")
{
    EngineStudio studio;
    phazite::movePlayhead (studio.song.context, phazite::BeatPosition::fromBeats (0.5)); // between beats
    studio.record (2.2);
    CHECK (studio.song.context.getSongHistory()->getUndoName() == juce::String ("Record"));

    const auto clips = phazite::getClips (studio.song.context, studio.song.firstTrack);
    REQUIRE (clips.size() == 1);
    CHECK (clips[0].kind == phazite::ClipType::audio);
    CHECK (clips[0].range.getStart().inBeats() == doctest::Approx (0.5));
    CHECK (clips[0].range.getLength().inBeats() == doctest::Approx (4.4 - 256.0 / 24000.0)); // a block less: it came in late

    // Each click where it played, the first beat after the start too: the input's delay is known, and so is where the
    // take started.
    const auto clicks = studio.renderClicks (2.6);
    REQUIRE (clicks.size() == 4);

    for (size_t i = 0; i < clicks.size(); ++i)
    {
        CAPTURE (i);
        CHECK (clicks[i] == clickOn ((double) i + 1.0));
    }

    // Undone, it is gone.
    phazite::undo (*phazite::findSong (studio.song.context));
    CHECK (phazite::getClips (studio.song.context, studio.song.firstTrack).empty());
}

TEST_CASE ("A take on a track named as Windows reserves a name, CON, goes into a file Windows can make")
{
    // Windows makes no file named CON (or CON.wav): it is a device's name there, whatever follows the dot.
    EngineStudio studio;
    auto& song = *phazite::findSong (studio.song.context);
    phazite::renameTrack (song, studio.song.firstTrack, "CON");
    studio.record (1.0);

    const auto clips = phazite::getClips (studio.song.context, studio.song.firstTrack);
    REQUIRE (clips.size() == 1);
    const auto take = phazite::getRecordingsFolder (song).getChildFile ("CON_ Take 1.wav");
    CHECK (take.existsAsFile());
    CHECK (take.getSize() > 0);
}

TEST_CASE ("A take started while the song plays lands as one started from a stop does")
{
    EngineStudio studio;
    studio.song.run ("transport.playStop");
    studio.playback.play (0.3); // into the first beat
    studio.record (1.2);

    const auto clips = phazite::getClips (studio.song.context, studio.song.firstTrack);
    REQUIRE (clips.size() == 1);
    CHECK (clips[0].range.getStart().inBeats() == doctest::Approx (0.6)); // where the song was as recording started

    const auto clicks = studio.renderClicks (1.6);
    REQUIRE (clicks.size() == 2);
    CHECK (clicks[0] == clickOn (1.0));
    CHECK (clicks[1] == clickOn (2.0));
}

TEST_CASE ("The playhead moved while recording audio: what came in before is kept, and recording goes on from the new place")
{
    // Until 2026-11-13 the jump ended the take in the engine while Record stayed lit: nothing after it was recorded.
    EngineStudio studio;
    studio.song.run ("transport.record");
    REQUIRE (studio.isRecording());
    studio.playback.play (1.2); // to beat 2.4
    phazite::movePlayhead (studio.song.context, phazite::BeatPosition::fromBeats (8.5));
    CHECK (studio.isRecording());
    studio.playback.play (1.2); // to beat 10.9
    CHECK (studio.isRecording());
    studio.song.run ("transport.record");
    CHECK_FALSE (studio.isRecording());

    // A clip for each stretch, the second from where the playhead was put.
    const auto clips = phazite::getClips (studio.song.context, studio.song.firstTrack);
    REQUIRE (clips.size() == 2);
    CHECK (clips[0].kind == phazite::ClipType::audio);
    CHECK (clips[0].range.getStart().inBeats() == doctest::Approx (0.0));
    CHECK (clips[0].range.getLength().inBeats() == doctest::Approx (2.4 - 256.0 / 24000.0)); // a block less: it came in late
    CHECK (clips[1].kind == phazite::ClipType::audio);
    CHECK (clips[1].range.getStart().inBeats() == doctest::Approx (8.5));
    // And less what plays as the jump fades out what sounded before it (engine::Engine::fadeSeconds).
    CHECK (clips[1].range.getLength().inBeats() == doctest::Approx (2.4 - (256.0 + 144.0) / 24000.0));

    // The metronome's clicks, recorded, each where it played: beats 0 to 2, then 9 and 10.
    const auto clicks = studio.renderClicks (5.6);
    REQUIRE (clicks.size() == 5);

    for (size_t i = 0; i < clicks.size(); ++i)
    {
        CAPTURE (i);
        CHECK (clicks[i] == clickOn (i < 3 ? (double) i : (double) i + 6.0));
    }
}

TEST_CASE ("The playhead moved while recording: the next take starts where it lands, however long finishing the one before takes")
{
    // Known bug 38: the next take was given to the engine only once the one before was finished (its clips placed, a new plan
    // compiled), so what the audio thread played meanwhile, from where the playhead landed, wasn't recorded. Here a tenth of a
    // second plays while the take before is finished, as the audio thread plays on while the message thread works.
    EngineStudio studio;
    auto& context = studio.song.context;
    studio.song.run ("transport.record");
    REQUIRE (studio.isRecording());
    studio.playback.play (1.2); // to beat 2.4

    auto* session = phazite::getSession (context);
    REQUIRE (session != nullptr);
    session->locateWhileRecording (phazite::BeatPosition::fromBeats (8.5),
                                   [&studio] (std::unique_ptr<phazite::Take> take)
                                   {
                                       studio.playback.play (0.1);
                                       const phazite::UndoStep step (*phazite::findSong (studio.song.context), "Record");
                                       take->finish();
                                   });
    CHECK (studio.isRecording());
    studio.playback.play (1.1); // to beat 10.9
    studio.song.run ("transport.record");

    // The second clip from where the playhead landed, all that played after it: 2.4 beats, less the jump's fade out and the
    // block its sound came in late.
    const auto clips = phazite::getClips (context, studio.song.firstTrack);
    REQUIRE (clips.size() == 2);
    CHECK (clips[0].range.getStart().inBeats() == doctest::Approx (0.0));
    CHECK (clips[0].range.getLength().inBeats() == doctest::Approx (2.4 - 256.0 / 24000.0));
    CHECK (clips[1].range.getStart().inBeats() == doctest::Approx (8.5));
    CHECK (clips[1].range.getLength().inBeats() == doctest::Approx (2.4 - (256.0 + 144.0) / 24000.0));

    // The clicks of beats 9 and 10 where they played, the first within the tenth of a second the take before took.
    const auto clicks = studio.renderClicks (5.6);
    REQUIRE (clicks.size() == 5);
    CHECK (clicks[3] == clickOn (9.0));
    CHECK (clicks[4] == clickOn (10.0));
}

TEST_CASE ("The playhead moved while recording: the next take starts where it lands though the engine takes the jump at once")
{
    // A reviewer, of known bug 38's fix: the next take, made after the jump was asked for, came too late for an audio thread
    // that took the jump at once (within a block and the fade), and started wherever the playhead was by then. Here a tenth of
    // a second plays as soon as the jump is asked for, before anything else is done.
    EngineStudio studio;
    auto& context = studio.song.context;
    studio.song.run ("transport.record");
    REQUIRE (studio.isRecording());
    studio.playback.play (1.2); // to beat 2.4

    auto* session = phazite::getSession (context);
    REQUIRE (session != nullptr);
    session->onJumpAsked = [&studio] { studio.playback.play (0.1); };
    phazite::movePlayhead (context, phazite::BeatPosition::fromBeats (8.5));
    session->onJumpAsked = nullptr;
    CHECK (studio.isRecording());
    studio.playback.play (1.1); // to beat 10.9
    studio.song.run ("transport.record");

    const auto clips = phazite::getClips (context, studio.song.firstTrack);
    REQUIRE (clips.size() == 2);
    CHECK (clips[1].range.getStart().inBeats() == doctest::Approx (8.5));
    CHECK (clips[1].range.getLength().inBeats() == doctest::Approx (2.4 - (256.0 + 144.0) / 24000.0));
}

TEST_CASE ("A take after a jump that can't make its files says so")
{
    // A reviewer, of known bug 94's fix: the notice was held back after a jump, and with nothing else to record, recording
    // just ended. Here the project's Audio folder is a file, where nothing can be made.
    EngineStudio studio;
    auto& context = studio.song.context;
    auto& song = *phazite::findSong (context);
    juce::StringArray problems;
    phazite::setProblemReporter (context, [&problems] (const juce::String& title, const juce::String& message)
                                 { problems.add (title + ": " + message); });

    studio.song.run ("transport.record");
    REQUIRE (studio.isRecording());
    studio.playback.play (1.0);

    phazite::test::TemporaryFolder elsewhere;
    REQUIRE (elsewhere.folder.getChildFile ("Audio").replaceWithText ("in the way"));
    const auto file = song.getFile();
    song.setFile (elsewhere.folder.getChildFile ("Elsewhere.phazite"));
    phazite::movePlayhead (context, phazite::BeatPosition::fromBeats (8.0));
    song.setFile (file);

    CHECK_FALSE (studio.isRecording()); // nothing else records
    REQUIRE (problems.size() == 1);
    CHECK (problems[0].startsWith ("Phazite can't record an input: "));
    CHECK (problems[0].contains ("isn't recorded from where the playhead was moved"));
}

TEST_CASE ("A take starts only once the song is given for the audio device's rate")
{
    // A reviewer, of known bug 95's fix: a take started between the device starting at a new rate and the song given for it
    // (the message loop's next turn) took the rate from the engine and the tempo from the plan for the old rate, and placed
    // what it recorded wrongly; and it wasn't stopped, having started on the new device. Record gives the song first
    // (PlaybackSession::startTake()), so it is the take after a jump that could.
    EngineStudio studio;
    auto& context = studio.song.context;
    studio.song.run ("transport.record");
    REQUIRE (studio.isRecording());
    studio.playback.play (1.0);

    auto& host = phazite::getPlaybackHost (phazite::test::getEngineContext());
    host.getEngine().prepare (44100.0, EnginePlayback::blockSize); // the plan is still the 48 kHz one
    phazite::movePlayhead (context, phazite::BeatPosition::fromBeats (8.0));
    CHECK_FALSE (studio.isRecording());

    // What was recorded before, kept as it was recorded.
    const auto clips = phazite::getClips (context, studio.song.firstTrack);
    REQUIRE (clips.size() == 1);
    CHECK (clips[0].range.getLength().inBeats() == doctest::Approx (2.0 - 256.0 / 24000.0));
    host.prepare (EnginePlayback::sampleRate, EnginePlayback::blockSize, 2, EnginePlayback::blockSize);
}

TEST_CASE ("An audio device that starts again at the same rate during a take ends the take there too")
{
    // The device started again with another buffer, and other delays: what came after would be placed by the delays the
    // take started with (the owner's decision, 2026-11-15: any restart ends the take, with a notice).
    EngineStudio studio;
    auto& context = studio.song.context;
    juce::StringArray problems;
    phazite::setProblemReporter (context, [&problems] (const juce::String& title, const juce::String& message)
                                 { problems.add (title + ": " + message); });

    studio.song.run ("transport.record");
    REQUIRE (studio.isRecording());
    studio.playback.play (1.0);

    auto& host = phazite::getPlaybackHost (phazite::test::getEngineContext());
    host.prepare (EnginePlayback::sampleRate, 512, 2, 512);
    CHECK_FALSE (studio.isRecording());
    CHECK (phazite::getClips (context, studio.song.firstTrack).size() == 1);
    REQUIRE (problems.size() == 1);
    CHECK (problems[0].startsWith ("Recording stopped: The audio device started again (its buffer or its delays may have changed)"));
    host.prepare (EnginePlayback::sampleRate, EnginePlayback::blockSize, 2, EnginePlayback::blockSize);
}

TEST_CASE ("A write that fails while a control is held keeps the take, a Record step of its own, through the drag's Escape")
{
    // A reviewer, of known bug 94's fix: the stop that came by itself finished the take inside the control's drag, whose
    // Escape took the take's clip back with the drag, nothing to redo, its file left behind.
    EngineStudio studio;
    auto& context = studio.song.context;
    const auto track = studio.song.firstTrack;
    studio.song.run ("transport.record");
    REQUIRE (studio.isRecording());
    studio.playback.play (1.0);
    auto* take = phazite::getSession (context)->getTake();
    REQUIRE (take != nullptr);
    const auto span = phazite::BeatRange (phazite::BeatPosition::fromBeats (1.0), phazite::BeatPosition::fromBeats (1.25));
    REQUIRE (phazite::test::dispatchMessagesUntil ([&] { return phazite::getRecordingLevels (context, track, span, 1)[0] > 0.0f; }));

    auto volume = phazite::getVolume (context, track);
    const auto before = volume.getValue();
    volume.beginGesture();
    volume.setValue (0.3f);
    take->fillDrive();
    studio.playback.play (1.0);
    REQUIRE (phazite::test::dispatchMessagesUntil ([&studio] { return ! studio.isRecording(); }));

    volume.cancelGesture();
    CHECK (volume.getValue() == doctest::Approx (before));
    auto& song = *phazite::findSong (context);
    const auto clips = phazite::getClips (context, track);
    REQUIRE (clips.size() == 1);
    const auto file = phazite::getClipFile (song, clips[0].id);
    CHECK (file.existsAsFile());
    CHECK (context.getSongHistory()->getUndoName() == juce::String ("Record"));

    // Undo takes back the take alone.
    phazite::undo (song);
    CHECK (phazite::getClips (context, track).empty());
    CHECK (volume.getValue() == doctest::Approx (before));
}

TEST_CASE (
    "A take stopped while a control is held stays in the playlist, with its levels, until its clip takes its place as the mouse goes up")
{
    // Known bug 176: the clip shown while recording needed the engine's recording, which the take let go of as it ended, so a
    // take stopped during a drag vanished from the playlist until the drag ended and its clip was placed.
    EngineStudio studio;
    auto& context = studio.song.context;
    const auto track = studio.song.firstTrack;
    studio.song.run ("transport.record");
    REQUIRE (studio.isRecording());
    studio.playback.play (1.0); // to beat 2
    const auto span = phazite::BeatRange (phazite::BeatPosition::fromBeats (1.0), phazite::BeatPosition::fromBeats (1.25));
    REQUIRE (phazite::test::dispatchMessagesUntil ([&] { return phazite::getRecordingLevels (context, track, span, 1)[0] > 0.0f; }));
    const auto recording = phazite::getRecordingsInProgress (context);
    REQUIRE (recording.size() == 1);

    auto volume = phazite::getVolume (context, track);
    volume.beginGesture();
    volume.setValue (0.3f);
    studio.song.run ("transport.record"); // Stop, by its key, while the fader is held
    CHECK_FALSE (studio.isRecording());
    CHECK (phazite::getClips (context, track).empty()); // its clip waits for the drag's end

    // Shown as it was when it stopped, with what came in.
    const auto shown = phazite::getRecordingsInProgress (context);
    REQUIRE (shown.size() == 1);
    CHECK (shown[0].track == track);
    CHECK (shown[0].source == phazite::RecordSource::input);
    CHECK (shown[0].range.getStart() == recording[0].range.getStart());
    CHECK (shown[0].range.getEnd() >= recording[0].range.getEnd());
    CHECK (phazite::getRecordingLevels (context, track, span, 1)[0] > 0.0f);

    // The mouse up: its clip in its place, and nothing shown as recording any more.
    volume.endGesture();
    const auto clips = phazite::getClips (context, track);
    REQUIRE (clips.size() == 1);
    CHECK (clips[0].range.getStart().inBeats() == doctest::Approx (shown[0].range.getStart().inBeats()).epsilon (0.01));
    CHECK (phazite::getRecordingsInProgress (context).empty());
    CHECK (phazite::getRecordingLevels (context, track, span, 1)[0] == 0.0f);
}

TEST_CASE ("A write that fails during a take, as on a full drive, stops recording and keeps what was written, and Phazite says so")
{
    // Known bug 94: the take's writer ignored what its writes returned and counted the frames as written, so the clip made for
    // the file covered frames it didn't have, heard as silence, and nobody was told. Pro Tools and Logic Pro stop recording with
    // an alert when the drive is full.
    EngineStudio studio;
    auto& context = studio.song.context;
    const auto track = studio.song.firstTrack;
    juce::StringArray problems;
    phazite::setProblemReporter (context, [&problems] (const juce::String& title, const juce::String& message)
                                 { problems.add (title + ": " + message); });

    studio.song.run ("transport.record");
    REQUIRE (studio.isRecording());
    studio.playback.play (1.0); // to beat 2
    auto* take = phazite::getSession (context)->getTake();
    REQUIRE (take != nullptr);

    // Written as far as beat 1's click, then the drive is full.
    const auto span = phazite::BeatRange (phazite::BeatPosition::fromBeats (1.0), phazite::BeatPosition::fromBeats (1.25));
    REQUIRE (phazite::test::dispatchMessagesUntil ([&] { return phazite::getRecordingLevels (context, track, span, 1)[0] > 0.0f; }));
    take->fillDrive();
    studio.playback.play (1.0);

    // The session sees the write fail, and stops: the take kept as Stop keeps it, in a Record step, and the user told.
    REQUIRE (phazite::test::dispatchMessagesUntil ([&studio] { return ! studio.isRecording(); }));
    CHECK_FALSE (phazite::isPlaying (context));
    CHECK (context.getSongHistory()->getUndoName() == juce::String ("Record"));
    REQUIRE (problems.size() == 1);
    CHECK (problems[0].startsWith ("Recording stopped: Phazite couldn't write the recording to the drive"));

    // The clip plays what the file holds, no more: the file whole, as long as its header says, beat 1's click in it.
    auto& song = *phazite::findSong (context);
    const auto clips = phazite::getClips (context, track);
    REQUIRE (clips.size() == 1);
    const auto clip = phazite::getClipValue (song, clips[0].id);
    REQUIRE (clip.has_value());
    const std::unique_ptr<juce::AudioFormatReader> reader (phazite::getAudioFormats().createReaderFor (phazite::getClipFile (song, *clip)));
    REQUIRE (reader != nullptr);
    const auto fileSeconds = (double) reader->lengthInSamples / reader->sampleRate;
    CHECK (fileSeconds > 0.5);
    CHECK (fileSeconds < 2.0);
    CHECK (phazite::getFilePart (*clip).end <= fileSeconds + 1.0 / reader->sampleRate);
    CHECK (clips[0].range.getEnd().inBeats() <= 2.0 * fileSeconds + 1.0e-6);
}

TEST_CASE ("Little room on the drive is said before recording, with how long a recording fits")
{
    // Known bug 94: nothing warned before recording onto a drive about to fill up. 48 kHz, 24 bits, a stereo input: 288,000
    // bytes a second.
    constexpr auto stereo = 48000.0 * 3.0 * 2.0;
    CHECK_FALSE (phazite::describeLittleSpace ((std::int64_t) (stereo * 3600.0), stereo).has_value());
    CHECK_FALSE (phazite::describeLittleSpace ((std::int64_t) (stereo * phazite::littleSpaceSeconds), stereo).has_value());

    const auto said = phazite::describeLittleSpace ((std::int64_t) (stereo * 4.5 * 60.0), stereo);
    REQUIRE (said.has_value());
    CHECK (said->startsWith ("The drive the project records onto has room for about 4 minutes of recording."));
    CHECK (phazite::describeLittleSpace ((std::int64_t) (stereo * 70.0), stereo)->contains ("about a minute"));
    CHECK (phazite::describeLittleSpace (0, stereo)->contains ("less than a minute"));
}

TEST_CASE ("An audio device that starts again at another rate during a take ends the take there, kept as Stop keeps it")
{
    // Known bug 95: the take went on writing into its file at the old rate what came in at the new one, so the rest played at
    // the wrong speed, and its clips were placed by the new rate.
    EngineStudio studio;
    auto& context = studio.song.context;
    juce::StringArray problems;
    phazite::setProblemReporter (context, [&problems] (const juce::String& title, const juce::String& message)
                                 { problems.add (title + ": " + message); });

    studio.song.run ("transport.record");
    REQUIRE (studio.isRecording());
    studio.playback.play (1.0); // to beat 2

    // The device starts again at 44.1 kHz (an interface unplugged, another program changing the rate).
    auto& host = phazite::getPlaybackHost (phazite::test::getEngineContext());
    host.prepare (44100.0, EnginePlayback::blockSize, 2, EnginePlayback::blockSize);
    CHECK_FALSE (studio.isRecording());
    CHECK_FALSE (phazite::isPlaying (context));
    CHECK (context.getSongHistory()->getUndoName() == juce::String ("Record"));
    REQUIRE (problems.size() == 1);
    CHECK (problems[0].startsWith ("Recording stopped: The audio device started again at 44.1 kHz, not at the 48 kHz"));

    // What it recorded, where it was played, at the rate it was recorded at.
    const auto clips = phazite::getClips (context, studio.song.firstTrack);
    REQUIRE (clips.size() == 1);
    CHECK (clips[0].range.getStart().inBeats() == doctest::Approx (0.0));
    CHECK (clips[0].range.getLength().inBeats() == doctest::Approx (2.0 - 256.0 / 24000.0));
    host.prepare (EnginePlayback::sampleRate, EnginePlayback::blockSize, 2, EnginePlayback::blockSize);
}

TEST_CASE ("A track armed while recording waits for Stop, after the playhead is moved too: nothing is recorded onto it")
{
    // The audio device's inputs stay as they are while a take records (AudioRecorder::update()), so a track armed meanwhile has
    // no input open. Until 2026-11-13 the take that went on after a jump took it with the others, and laid a clip of the
    // closed input's silence on it.
    EngineStudio studio;
    const auto second = studio.song.addTrack ("Second");
    phazite::setTrackInput (studio.song.context, second, "2");
    phazite::setInputMonitoring (studio.song.context, second, phazite::InputMonitoring::never);
    studio.song.context.getSongHistory()->clear();

    studio.song.run ("transport.record");
    REQUIRE (studio.isRecording());
    studio.playback.play (0.5);
    phazite::setArmed (studio.song.context, second, true);
    REQUIRE (phazite::isArmed (studio.song.context, second));
    studio.playback.play (0.5);
    CHECK_FALSE (phazite::isRecordingOnto (studio.song.context, second));

    phazite::movePlayhead (studio.song.context, phazite::BeatPosition::fromBeats (8.0));
    studio.playback.play (1.0);
    CHECK (phazite::isRecordingOnto (studio.song.context, studio.song.firstTrack));
    CHECK_FALSE (phazite::isRecordingOnto (studio.song.context, second));
    studio.song.run ("transport.record");
    CHECK_FALSE (studio.isRecording());

    // The first track's two stretches, and the second as it was, armed for the next take.
    CHECK (phazite::getClips (studio.song.context, studio.song.firstTrack).size() == 2);
    CHECK (phazite::getClips (studio.song.context, second).empty());
    CHECK (phazite::isArmed (studio.song.context, second));
}

TEST_CASE ("Recording round a looped range of any length makes takes of one clip, the last whole one playing")
{
    EngineStudio studio;
    phazite::loopBeatRange (*phazite::findSong (studio.song.context), 0.0, 2.0); // a second: a loop of any length
    studio.record (2.5);                                                         // twice round and a half

    const auto clips = phazite::getClips (studio.song.context, studio.song.firstTrack);
    REQUIRE (clips.size() == 1);
    CHECK (clips[0].range.getStart().inBeats() == doctest::Approx (0.0));
    CHECK (clips[0].range.getEnd().inBeats() == doctest::Approx (2.0));
    const auto takes = phazite::getClipTakes (studio.song.context, clips[0].id);
    CHECK (takes.count == 3);
    CHECK (takes.playing == 2);
    CHECK (phazite::isLoopOn (studio.song.context));

    // The second time round's clicks, on their beats.
    const auto clicks = studio.renderClicks (1.0);
    REQUIRE (clicks.size() == 2);
    CHECK (clicks[0] == clickOn (0.0));
    CHECK (clicks[1] == clickOn (1.0));

    phazite::setClipTake (studio.song.context, clips[0].id, 1);
    CHECK (phazite::getClipTakes (studio.song.context, clips[0].id).playing == 1);
    CHECK (studio.song.context.getSongHistory()->getUndoName() == juce::String ("Choose Take"));
}

TEST_CASE ("Recorded from before a looped range, a take keeps its first time round whole, the part before the range a clip of its own")
{
    // Known bug 10 until 2026-11-10: what was played before the range was a take of the range's clip, which played it there.
    // The engine plays on from where recording starts to the range's end before it first goes round, as Bitwig records a
    // first take longer than the rest. Here beats 4 to 8 (2 to 4 seconds) are looped, and recording starts at the song's
    // start.
    EngineStudio studio;
    auto& context = studio.song.context;
    const auto track = studio.song.firstTrack;
    auto& song = *phazite::findSong (context);
    phazite::loopBeatRange (song, 4.0, 8.0);
    constexpr auto lateBlock = 256.0 / 24000.0;  // in beats: what came in a block late ends a block early
    constexpr auto firstFrame = 256.0 / 48000.0; // in seconds: the file's first frame came in a block after recording started

    // Where in its file a clip starts playing, in seconds.
    const auto playedFrom = [&song] (phazite::ClipID clip) { return phazite::getFilePart (*phazite::getClipValue (song, clip)).start; };

    // The clicks of the song rendered, each on its beat, from the first to the last given.
    const auto checkClicks = [&studio] (double seconds, int firstBeat, int lastBeat)
    {
        const auto clicks = studio.renderClicks (seconds);
        REQUIRE (clicks.size() == (size_t) (lastBeat - firstBeat + 1));

        for (size_t i = 0; i < clicks.size(); ++i)
        {
            CAPTURE (i);
            CHECK (clicks[i] == clickOn ((double) firstBeat + (double) i));
        }
    };

    SUBCASE ("Stopped in the range before going round: one clip of what was played, where it was played")
    {
        studio.record (3.0); // to beat 6
        const auto clips = phazite::getClips (context, track);
        REQUIRE (clips.size() == 1);
        CHECK (clips[0].range.getStart().inBeats() == doctest::Approx (0.0));
        CHECK (clips[0].range.getEnd().inBeats() == doctest::Approx (6.0 - lateBlock));
        CHECK (clips[0].takes == 0);
        CHECK (playedFrom (clips[0].id) == doctest::Approx (firstFrame));
        checkClicks (3.2, 0, 5);
    }

    SUBCASE ("Stopped before the range: one clip of what was played, where it was played")
    {
        studio.record (1.0); // to beat 2
        const auto clips = phazite::getClips (context, track);
        REQUIRE (clips.size() == 1);
        CHECK (clips[0].range.getStart().inBeats() == doctest::Approx (0.0));
        CHECK (clips[0].range.getEnd().inBeats() == doctest::Approx (2.0 - lateBlock));
        CHECK (clips[0].takes == 0);
        checkClicks (1.2, 0, 1);
    }

    SUBCASE ("Round once and part of the second time round: the part before the range, and the range's takes, the first playing")
    {
        studio.record (5.0); // to beat 10, beat 6 the second time round
        const auto clips = phazite::getClips (context, track);
        REQUIRE (clips.size() == 2);
        CHECK (clips[0].range.getStart().inBeats() == doctest::Approx (0.0));
        CHECK (clips[0].range.getEnd().inBeats() == doctest::Approx (4.0));
        CHECK (clips[0].takes == 0);
        CHECK (playedFrom (clips[0].id) == doctest::Approx (firstFrame));

        // The first time round's part in the range is the first take, the last whole one; the second is the second time round.
        CHECK (clips[1].range.getStart().inBeats() == doctest::Approx (4.0));
        CHECK (clips[1].range.getEnd().inBeats() == doctest::Approx (8.0));
        CHECK (clips[1].takes == 2);
        CHECK (clips[1].take == 1);
        CHECK (playedFrom (clips[1].id) == doctest::Approx (2.0 + firstFrame));
        checkClicks (4.2, 0, 7);

        phazite::setClipTake (context, clips[1].id, 2);
        CHECK (playedFrom (clips[1].id) == doctest::Approx (4.0 + firstFrame));
    }

    SUBCASE ("Round twice and part of the third time round: the second time round's take playing, the last whole one")
    {
        studio.record (7.0); // to beat 14, beat 6 the third time round
        const auto clips = phazite::getClips (context, track);
        REQUIRE (clips.size() == 2);
        CHECK (clips[0].range.getEnd().inBeats() == doctest::Approx (4.0));
        CHECK (clips[1].range.getStart().inBeats() == doctest::Approx (4.0));
        CHECK (clips[1].range.getEnd().inBeats() == doctest::Approx (8.0));
        CHECK (clips[1].takes == 3);
        CHECK (clips[1].take == 2);
        CHECK (playedFrom (clips[1].id) == doctest::Approx (4.0 + firstFrame));
        checkClicks (4.2, 0, 7);
    }

    SUBCASE ("Recorded from a moment before the range, too short to keep: no clip of it, and the range's takes as from its start")
    {
        phazite::movePlayhead (context, phazite::BeatPosition::fromBeats (4.0 - 0.01)); // 5 ms before
        studio.record (2.5);                                                            // to beat 8.99, beat 4.99 the second time round
        const auto clips = phazite::getClips (context, track);
        REQUIRE (clips.size() == 1);
        CHECK (clips[0].range.getStart().inBeats() == doctest::Approx (4.0));
        CHECK (clips[0].takes == 2);
        CHECK (clips[0].take == 1);
    }

    // Recorded from beat 5, within the range, for so long: the take that shows while it records, just before it stops
    // (RecordingModel.h), which is the finished clip's last. Every time round is a take, the first too, as Logic Pro and Bitwig
    // keep a partial first pass: its file starts with silence from the range's start, so that each take lies where the range
    // does, as long as it, one after another.
    const auto recordFromWithin = [&studio, &context] (double seconds)
    {
        phazite::movePlayhead (context, phazite::BeatPosition::fromBeats (5.0));
        studio.song.run ("transport.record");
        REQUIRE (studio.isRecording());
        studio.playback.play (seconds);
        const auto shown = phazite::getRecordingsInProgress (context);
        REQUIRE (shown.size() == 1);
        studio.song.run ("transport.record");
        return shown[0].take;
    };

    SUBCASE ("Recorded from within the range, stopped before going round: one clip of what was played, without the silence before it")
    {
        const auto shownTake = recordFromWithin (1.0); // from beat 5 to beat 7
        const auto clips = phazite::getClips (context, track);
        REQUIRE (clips.size() == 1);
        CHECK (clips[0].range.getStart().inBeats() == doctest::Approx (5.0));
        CHECK (clips[0].range.getEnd().inBeats() == doctest::Approx (7.0 - lateBlock));
        CHECK (clips[0].takes == 0);
        CHECK (shownTake == 1);
        CHECK (playedFrom (clips[0].id) == doctest::Approx (0.5)); // past the silence from the range's start
        checkClicks (3.6, 5, 6);
    }

    SUBCASE ("Recorded from within the range, stopped in the second time round: two takes, the first holding the first time round")
    {
        const auto shownTake = recordFromWithin (3.0); // from beat 5 to beat 11, beat 7 the second time round
        const auto clips = phazite::getClips (context, track);
        REQUIRE (clips.size() == 1);
        CHECK (clips[0].range.getStart().inBeats() == doctest::Approx (4.0));
        CHECK (clips[0].range.getEnd().inBeats() == doctest::Approx (8.0));
        CHECK (clips[0].takes == 2);
        CHECK (clips[0].take == 2); // neither is whole: the last plays
        CHECK (shownTake == clips[0].takes);
        CHECK (playedFrom (clips[0].id) == doctest::Approx (2.0));
        checkClicks (4.2, 4, 6);

        // The first take: silence from the range's start, then what was played from beat 5, where it was played.
        phazite::setClipTake (context, clips[0].id, 1);
        CHECK (playedFrom (clips[0].id) == doctest::Approx (0.0));
        checkClicks (4.2, 5, 7);
    }

    SUBCASE ("Recorded from within the range, stopped in the third time round: three takes, the whole second one playing")
    {
        const auto shownTake = recordFromWithin (5.0); // from beat 5 to beat 15, beat 7 the third time round
        const auto clips = phazite::getClips (context, track);
        REQUIRE (clips.size() == 1);
        CHECK (clips[0].takes == 3);
        CHECK (clips[0].take == 2);
        CHECK (shownTake == clips[0].takes);
        CHECK (playedFrom (clips[0].id) == doctest::Approx (2.0));
        checkClicks (4.2, 4, 7);
    }
}

TEST_CASE ("While recording from before a looped range, the part before it shows as a clip of its own once recording has gone round")
{
    // Ableton Live draws a recording growing where it goes (RecordingModel.h: getRecordingsInProgress()). Beats 4 to 8 are
    // looped; a tone on another track plays before them, which comes back into the input with the clicks.
    EngineStudio studio;
    auto& context = studio.song.context;
    const auto track = studio.song.firstTrack;
    phazite::test::TemporaryFolder sounds;
    const auto tone = studio.song.addTrack ("Tone");
    studio.song.addAudioClip (tone, phazite::test::writeSound (sounds.folder.getChildFile ("Tone.wav"), 2.0), 0.0); // beats 0 to 4
    phazite::loopBeatRange (*phazite::findSong (context), 4.0, 8.0);
    EnginePlayback::waitForFiles();

    // The first time round: one clip, from where recording started, as it will be if it stops before going round.
    studio.song.run ("transport.record");
    REQUIRE (studio.isRecording());
    studio.playback.play (3.0); // to beat 6
    auto recordings = phazite::getRecordingsInProgress (context);
    REQUIRE (recordings.size() == 1);
    CHECK (recordings[0].range.getStart().inBeats() == doctest::Approx (0.0));
    CHECK (recordings[0].range.getEnd().inBeats() == doctest::Approx (6.0 - 256.0 / 24000.0));
    CHECK (recordings[0].take == 1);

    // Round once: the part before the range, whole, and this time round from the range's start, its second take.
    studio.playback.play (2.0); // to beat 10, beat 6 the second time round
    recordings = phazite::getRecordingsInProgress (context);
    REQUIRE (recordings.size() == 2);
    std::sort (recordings.begin(), recordings.end(), [] (const auto& a, const auto& b) { return a.range.getStart() < b.range.getStart(); });
    CHECK (recordings[0].track == track);
    CHECK (recordings[0].range.getStart().inBeats() == doctest::Approx (0.0));
    CHECK (recordings[0].range.getEnd().inBeats() == doctest::Approx (4.0));
    CHECK (recordings[0].take == 1);
    CHECK (recordings[1].track == track);
    CHECK (recordings[1].range.getStart().inBeats() == doctest::Approx (4.0));
    CHECK (recordings[1].range.getEnd().inBeats() == doctest::Approx (6.0 - 256.0 / 24000.0));
    CHECK (recordings[1].take == 2);

    // The part before the range draws the first time round's sound, the tone (between the clicks too); the range, this time
    // round's, the clicks alone.
    const auto levels = [&context, track] (double from, double to)
    {
        return phazite::getRecordingLevels (
            context, track, phazite::BeatRange (phazite::BeatPosition::fromBeats (from), phazite::BeatPosition::fromBeats (to)), 4);
    };
    REQUIRE (phazite::test::dispatchMessagesUntil ([&levels] { return levels (5.0, 6.0)[0] > 0.0f; }));
    CHECK (levels (2.0, 3.0)[1] > 0.1f);  // a quarter of a beat after a click: the tone
    CHECK (levels (5.0, 6.0)[1] == 0.0f); // the same, this time round: silence
    studio.song.run ("transport.record");

    // Stopped, the clips it made are where they showed.
    const auto clips = phazite::getClips (context, track);
    REQUIRE (clips.size() == 2);
    CHECK (clips[0].range.getEnd().inBeats() == doctest::Approx (4.0));
    CHECK (clips[1].range.getStart().inBeats() == doctest::Approx (4.0));
}

TEST_CASE ("A take whose writing thread stalls stays in time, with silence where its sound was lost, and Phazite says where")
{
    // Known bug 12 until 2026-11-10: what came in after a stall longer than the inputs' buffers (8 seconds) played early by
    // as long as was lost, without a word. Ableton Live leaves "a gap in the recorded sample", Audacity "will insert zeroes
    // into the recording to keep the other good parts synchronized" and labels where, and Pro Tools stops with an alert.
    EngineStudio studio;
    auto& context = studio.song.context;
    const auto track = studio.song.firstTrack;
    const auto trackName = phazite::getTrackName (*phazite::findSong (context), track);
    juce::StringArray problems;
    phazite::setProblemReporter (context, [&problems] (const juce::String& title, const juce::String& message)
                                 { problems.add (title + ": " + message); });

    // Records with the drive stalled for ten seconds: the input's buffer holds the first eight, less the block that no longer
    // fits, and the rest is lost (from 7.99 seconds, beat 4 of bar 4, for 2.0 seconds).
    const auto recordStalled = [&studio, &context]
    {
        studio.song.run ("transport.record");
        REQUIRE (studio.isRecording());
        auto* take = phazite::getSession (context)->getTake();
        REQUIRE (take != nullptr);
        take->holdWriting (true);
        studio.playback.play (10.0);
        return take;
    };

    // The drive catches up: the writing thread let go, and what waited in the buffer written (its click on beat 15 drawn).
    const auto catchUp = [&context, track] (phazite::Take& take)
    {
        take.holdWriting (false);
        const auto span = phazite::BeatRange (phazite::BeatPosition::fromBeats (15.0), phazite::BeatPosition::fromBeats (15.5));
        REQUIRE (phazite::test::dispatchMessagesUntil ([&] { return phazite::getRecordingLevels (context, track, span, 1)[0] > 0.0f; }));
    };

    // Each click on its beat, as far as the last, but those of beats 16 to 19, which were lost.
    const auto clicksTo = [] (int lastBeat)
    {
        std::vector<juce::int64> clicks;

        for (int beat = 0; beat <= lastBeat; ++beat)
            if (beat < 16 || beat > 19)
                clicks.push_back (clickOn (beat));

        return clicks;
    };

    // What says where it was lost: one message.
    const auto checkSaid = [&problems] (const juce::String& where)
    {
        REQUIRE (problems.size() == 1);
        CHECK (problems[0].startsWith ("Part of the recording was lost: "));
        CHECK (problems[0].endsWith (": " + where + "."));
    };

    SUBCASE ("The drive catches up, and the song plays on: what came in after the stall is where it was played")
    {
        catchUp (*recordStalled());
        studio.playback.play (3.0);
        studio.song.run ("transport.record");

        // One clip of all thirteen seconds (26 beats, less the block that came in late).
        const auto clips = phazite::getClips (context, track);
        REQUIRE (clips.size() == 1);
        CHECK (clips[0].range.getStart().inBeats() == doctest::Approx (0.0));
        CHECK (clips[0].range.getEnd().inBeats() == doctest::Approx (26.0 - 256.0 / 24000.0));
        CHECK (studio.renderClicks (13.0) == clicksTo (25));
        checkSaid (trackName + " at bar 4, beat 4 (2.0 s)");
    }

    SUBCASE ("In 6/8, where it was lost is counted in the time signature's beats, as the ruler counts them")
    {
        phazite::setTimeSignature (*phazite::findSong (context), { 6, 8 });
        catchUp (*recordStalled());
        studio.playback.play (1.0);
        studio.song.run ("transport.record");
        checkSaid (trackName + " at bar 6, beat 2 (2.0 s)"); // from just before beat 16, an eighth and a bit into its sixth bar
    }

    SUBCASE ("Stopped while the drive still stalls: what was lost at the end, which the engine noted no gap for, is silence too")
    {
        recordStalled();
        studio.song.run ("transport.record");

        const auto clips = phazite::getClips (context, track);
        REQUIRE (clips.size() == 1);
        CHECK (clips[0].range.getEnd().inBeats() == doctest::Approx (20.0 - 256.0 / 24000.0));
        CHECK (studio.renderClicks (10.0) == clicksTo (19));
        checkSaid (trackName + " at bar 4, beat 4 (2.0 s)");
    }

    SUBCASE ("Round a looped range: where it was lost in the range, and in which take")
    {
        phazite::loopBeatRange (*phazite::findSong (context), 0.0, 8.0); // four seconds: lost from the second time round
        recordStalled();
        studio.song.run ("transport.record");

        const auto clips = phazite::getClips (context, track);
        REQUIRE (clips.size() == 1);
        CHECK (clips[0].takes == 3);
        CHECK (clips[0].take == 2);
        checkSaid (trackName + " at bar 2, beat 4 of take 2 (2.0 s)");
    }

    SUBCASE ("Lost before a looped range that recording then went round: said where, before the range, whose clip keeps it")
    {
        phazite::loopBeatRange (*phazite::findSong (context), 24.0, 32.0); // 12 to 16 seconds
        catchUp (*recordStalled());
        studio.playback.play (7.0); // to beat 34, beat 26 the second time round
        studio.song.run ("transport.record");

        const auto clips = phazite::getClips (context, track);
        REQUIRE (clips.size() == 2);
        CHECK (clips[0].range.getEnd().inBeats() == doctest::Approx (24.0));
        CHECK (clips[1].takes == 2);
        checkSaid (trackName + " at bar 4, beat 4 (2.0 s)");
    }

    SUBCASE ("Nothing lost, nothing said")
    {
        studio.record (1.0);
        CHECK (phazite::getClips (context, track).size() == 1);
        CHECK (problems.isEmpty());
    }
}

TEST_CASE ("Punched in, only what falls in the looped range is kept, in place of what was there")
{
    EngineStudio studio;
    phazite::test::TemporaryFolder sounds;
    studio.song.addAudioClip (studio.song.firstTrack, phazite::test::writeSound (sounds.folder.getChildFile ("Before.wav"), 6.0), 0.0);
    phazite::loopBeatRange (*phazite::findSong (studio.song.context), 4.0, 8.0); // from 2 s to 4 s
    phazite::setPunchOn (studio.song.context, true);
    REQUIRE (phazite::canPunch (studio.song.context));
    studio.song.context.getSongHistory()->clear();

    studio.record (4.8);
    CHECK (phazite::isLoopOn (studio.song.context)); // the take didn't loop, and the loop is as it was

    // What was there, cut at the range's edges with a fade, and the take over the range reaching a little past them (half
    // of 10 ms, in beats at 120 BPM).
    auto clips = phazite::getClips (studio.song.context, studio.song.firstTrack);
    REQUIRE (clips.size() == 3);
    CHECK (clips[0].range.getStart().inBeats() == doctest::Approx (0.0));
    CHECK (clips[0].range.getEnd().inBeats() == doctest::Approx (4.01).epsilon (0.0001));
    CHECK (clips[1].range.getStart().inBeats() == doctest::Approx (3.99).epsilon (0.0001));
    CHECK (clips[1].range.getEnd().inBeats() == doctest::Approx (8.01).epsilon (0.0001));
    CHECK (clips[2].range.getStart().inBeats() == doctest::Approx (7.99).epsilon (0.0001));
    CHECK (clips[2].range.getEnd().inBeats() == doctest::Approx (12.0));

    phazite::undo (*phazite::findSong (studio.song.context));
    clips = phazite::getClips (studio.song.context, studio.song.firstTrack);
    REQUIRE (clips.size() == 1);
    CHECK (clips[0].range.getLength().inBeats() == doctest::Approx (12.0));
}

TEST_CASE ("While recording, an armed track's input shows where it will go, growing, with its waveform as it comes in")
{
    // As Ableton Live draws a clip growing as it records (RecordingModel.h: getRecordingsInProgress()).
    EngineStudio studio;
    auto& context = studio.song.context;
    const auto track = studio.song.firstTrack;
    phazite::movePlayhead (context, phazite::BeatPosition::fromBeats (0.5));
    studio.song.run ("transport.record");
    REQUIRE (studio.isRecording());
    studio.playback.play (1.0); // to 2.5 beats

    // From where recording started to what has come in, which came in a block late.
    auto recordings = phazite::getRecordingsInProgress (context);
    REQUIRE (recordings.size() == 1);
    CHECK (recordings[0].track == track);
    CHECK (recordings[0].source == phazite::RecordSource::input);
    CHECK (recordings[0].take == 1);
    CHECK (recordings[0].range.getStart().inBeats() == doctest::Approx (0.5));
    CHECK (recordings[0].range.getEnd().inBeats() == doctest::Approx (2.5 - 256.0 / 24000.0));

    // Its waveform, in quarter beats, once the writing thread has written it: the clicks on beats 1 and 2, where they were
    // played, and silence between them. (Its levels are kept for 256 frames at a time, so the column before a click, which
    // ends where the click starts, has it too.)
    const auto span = phazite::BeatRange (phazite::BeatPosition::fromBeats (0.5), phazite::BeatPosition::fromBeats (2.5));
    const auto levels = [&context, track, span] { return phazite::getRecordingLevels (context, track, span, 8); };
    REQUIRE (phazite::test::dispatchMessagesUntil ([&levels] { return levels()[6] > 0.0f; }));
    const auto shown = levels();
    CHECK (shown[0] == 0.0f);
    CHECK (shown[2] > 0.1f); // from beat 1
    CHECK (shown[4] == 0.0f);
    CHECK (shown[6] > 0.1f); // from beat 2

    // Stopped, the clip it made is there instead, as it was shown.
    studio.song.run ("transport.record");
    CHECK (phazite::getRecordingsInProgress (context).empty());
    const auto clips = phazite::getClips (context, track);
    REQUIRE (clips.size() == 1);
    CHECK (clips[0].range.getStart().inBeats() == doctest::Approx (0.5));
    CHECK (clips[0].range.getEnd().inBeats() == doctest::Approx (2.5 - 256.0 / 24000.0));
}

TEST_CASE ("While recording round a looped range, the input shows this time round as its take; punched in, what falls in the range")
{
    SUBCASE ("Round a range a second long")
    {
        EngineStudio studio;
        phazite::loopBeatRange (*phazite::findSong (studio.song.context), 0.0, 2.0);
        studio.song.run ("transport.record");
        studio.playback.play (1.5); // half way round the second time

        const auto recordings = phazite::getRecordingsInProgress (studio.song.context);
        REQUIRE (recordings.size() == 1);
        CHECK (recordings[0].take == 2);
        CHECK (recordings[0].range.getStart().inBeats() == doctest::Approx (0.0));
        CHECK (recordings[0].range.getEnd().inBeats() == doctest::Approx (1.0 - 256.0 / 24000.0));

        // This time round's click on its first beat, where it played.
        const auto span = phazite::BeatRange (phazite::BeatPosition(), phazite::BeatPosition::fromBeats (1.0));
        const auto levels = [&studio, span] { return phazite::getRecordingLevels (studio.song.context, studio.song.firstTrack, span, 4); };
        REQUIRE (phazite::test::dispatchMessagesUntil ([&levels] { return levels()[0] > 0.0f; }));
        CHECK (levels()[2] == 0.0f);
        studio.song.run ("transport.record");
    }

    SUBCASE ("Punched in over beats 4 to 8: nothing before it, then from its start")
    {
        EngineStudio studio;
        phazite::loopBeatRange (*phazite::findSong (studio.song.context), 4.0, 8.0);
        phazite::setPunchOn (studio.song.context, true);
        studio.song.run ("transport.record");
        studio.playback.play (1.0); // to beat 2
        CHECK (phazite::getRecordingsInProgress (studio.song.context).empty());

        studio.playback.play (2.0); // to beat 6
        const auto recordings = phazite::getRecordingsInProgress (studio.song.context);
        REQUIRE (recordings.size() == 1);
        CHECK (recordings[0].range.getStart().inBeats() == doctest::Approx (4.0));
        CHECK (recordings[0].range.getEnd().inBeats() == doctest::Approx (6.0 - 256.0 / 24000.0));
        studio.song.run ("transport.record");
        phazite::setPunchOn (studio.song.context, false);
    }
}

TEST_CASE ("A take punched in over an audio clip cross-fades with it: what was there fades out as the take fades in, and in as "
           "it fades out")
{
    // Placed as the recorder places a take as it stops (placeTake()), without the audio device that records one.
    auto song = phazite::createSong();
    const auto track = phazite::getTrackIDs (*song).front();
    const phazite::test::TemporaryFolder temporary;
    const auto earlier = phazite::test::addAudioClip (
        *song, track, "Earlier", phazite::test::writeSound (temporary.folder.getChildFile ("Earlier.wav"), 4.0), 0.0, 4.0);

    // Recorded from the song's start for 4 seconds, punched in from 1 to 2.
    const auto second = (std::int64_t) 48000;
    phazite::TakePlace take;
    take.sampleRate = (double) second;
    take.frames = take.stop = 4 * second;
    take.punch = juce::Range<std::int64_t> (second, 2 * second);
    const auto file = phazite::test::writeSound (temporary.folder.getChildFile ("Take.wav"), 4.0);
    REQUIRE (phazite::placeTake (*song, track, file, take).size() == 1);

    // The earlier clip cut in two round the take, and the take, which reaches half a crossfade past each edge of the range.
    const auto clips = phazite::getClips (*song, track);
    REQUIRE (clips.size() == 3);
    const auto valueOf = [&song] (phazite::ClipID clip) { return *phazite::getClipValue (*song, clip); };
    const auto before = valueOf (earlier), after = valueOf (clips[1]), taken = valueOf (clips[2]);
    REQUIRE (taken.sound.file.contains ("Take"));
    const auto seconds = [&song] (phazite::BeatPosition beat) { return phazite::toSeconds (*song, beat); };
    const auto crossfade = 0.01;

    CHECK (seconds (phazite::getClipRange (*song, earlier).getEnd()) == doctest::Approx (1.0 + crossfade / 2.0));
    CHECK (before.fadeOut.seconds == doctest::Approx (crossfade)); // under the take's fade-in, not cut off at full level
    CHECK (juce::exactlyEqual (before.fadeIn.seconds, 0.0));

    CHECK (seconds (taken.start) == doctest::Approx (1.0 - crossfade / 2.0));
    CHECK (taken.fadeIn.seconds == doctest::Approx (crossfade));
    CHECK (taken.fadeOut.seconds == doctest::Approx (crossfade));

    CHECK (seconds (after.start) == doctest::Approx (2.0 - crossfade / 2.0));
    CHECK (after.fadeIn.seconds == doctest::Approx (crossfade));
    CHECK (juce::exactlyEqual (after.fadeOut.seconds, 0.0));
}

TEST_CASE ("A take placed round a looped range, and one punched in over a clip, are each one exact undo step")
{
    // Placed as the recorder places a take as it stops (placeTake()), in a step "Record" as the session places it.
    auto song = phazite::createSong();
    const auto track = phazite::getTrackIDs (*song).front();
    const phazite::test::TemporaryFolder temporary;
    phazite::test::addAudioClip (*song, track, "Earlier", phazite::test::writeSound (temporary.folder.getChildFile ("Earlier.wav"), 4.0),
                                 6.0, 4.0);
    phazite::test::UndoCheck undo (*song);
    const auto second = (std::int64_t) 48000;
    const auto placeRecorded = [&] (const phazite::TakePlace& take, const juce::String& name)
    {
        const auto file = phazite::test::writeSound (temporary.folder.getChildFile (name), 4.0);
        undo.check ("Record",
                    [&]
                    {
                        const phazite::UndoStep step (*song, "Record");
                        CHECK (phazite::placeTake (*song, track, file, take).size() == 1);
                    });
    };

    // Three times round a second's range from the song's start: one clip of three takes, the last playing.
    phazite::TakePlace looped;
    looped.sampleRate = (double) second;
    looped.frames = looped.stop = 3 * second;
    looped.loop = phazite::TakeLoop { 0, second };
    placeRecorded (looped, "Looped.wav");
    const auto taken = phazite::getClips (*song, track).back();
    CHECK (phazite::getClipTakeCount (*song, taken) == 3);
    CHECK (phazite::getClipTake (*song, taken) == 3);

    // Punched in from 7 to 8 seconds over the earlier clip, which it cuts in two.
    phazite::TakePlace punched;
    punched.sampleRate = (double) second;
    punched.firstFrame = punched.start = 6 * second;
    punched.frames = 4 * second;
    punched.stop = 10 * second;
    punched.punch = juce::Range<std::int64_t> (7 * second, 8 * second);
    placeRecorded (punched, "Punched.wav");
    CHECK (phazite::getClips (*song, track).size() == 4);

    undo.walkBackAndForth();
}

TEST_CASE ("A track given notes while it records keeps them, and the take goes on a new track right below it, in the Record step")
{
    // Known bug 235: audio and notes don't share a track (canTrackHold()), so a take that ended on a track given a MIDI clip
    // while it recorded was refused as it went in, leaving its file unused.
    EngineStudio studio;
    auto& context = studio.song.context;
    auto& song = *phazite::findSong (context);
    const auto track = studio.song.firstTrack;
    phazite::renameTrack (song, track, "Vox");
    phazite::setTrackColours (song, { track }, phazite::TrackColourKey::orange);
    context.getSongHistory()->clear();
    const auto tracksBefore = phazite::getTrackIDs (song);

    studio.song.run ("transport.record");
    REQUIRE (studio.isRecording());
    studio.playback.play (0.6);
    phazite::ClipID notes;
    {
        const phazite::UndoStep step (song, "Add Clip");
        notes = phazite::test::addMidiClip (song, track, { phazite::test::at (4.0), phazite::test::at (6.0) });
    }
    REQUIRE (notes.isValid());
    studio.playback.play (0.6);
    studio.song.run ("transport.record");
    REQUIRE_FALSE (studio.isRecording());
    CHECK (context.getSongHistory()->getUndoName() == juce::String ("Record"));

    // The notes where they were, and the take on a track of its own right below, named after it, in its colour.
    auto tracks = phazite::getTrackIDs (song);
    REQUIRE (tracks.size() == tracksBefore.size() + 1);
    const auto index = (size_t) std::distance (tracks.begin(), std::find (tracks.begin(), tracks.end(), track));
    REQUIRE (index + 1 < tracks.size());
    const auto takeTrack = tracks[index + 1];
    CHECK (phazite::getTrackName (song, takeTrack) == juce::String ("Vox (audio)"));
    CHECK (phazite::getTrackColour (song, takeTrack, 0) == phazite::TrackColourKey::orange);
    CHECK (phazite::getClips (song, track) == std::vector { notes });
    const auto taken = phazite::getClips (song, takeTrack);
    REQUIRE (taken.size() == 1);
    CHECK (phazite::getClipValue (song, taken[0])->isAudio());
    CHECK (phazite::getClipValue (song, taken[0])->sound.file.contains ("Vox Take 1"));

    // One step: undone, the track and its take are gone, and the notes stay.
    phazite::undo (song);
    CHECK (phazite::getTrackIDs (song) == tracksBefore);
    CHECK (phazite::getClips (song, track) == std::vector { notes });
}

TEST_CASE ("A recording on a track given notes, with a jump, puts both its takes on the one new track below it")
{
    // Each take after a jump is placed in a Record step of its own (Playhead.cpp: movePlayhead()), which placed the next one
    // on another new track below the track, stacking them.
    EngineStudio studio;
    auto& context = studio.song.context;
    auto& song = *phazite::findSong (context);
    const auto track = studio.song.firstTrack;
    phazite::renameTrack (song, track, "Vox");
    context.getSongHistory()->clear();
    const auto tracksBefore = phazite::getTrackIDs (song);

    studio.song.run ("transport.record");
    REQUIRE (studio.isRecording());
    studio.playback.play (0.6);
    {
        const phazite::UndoStep step (song, "Add Clip");
        REQUIRE (phazite::test::addMidiClip (song, track, { phazite::test::at (12.0), phazite::test::at (14.0) }).isValid());
    }
    studio.playback.play (0.6);
    phazite::movePlayhead (context, phazite::BeatPosition::fromBeats (8.5));
    REQUIRE (studio.isRecording());
    studio.playback.play (0.6);
    studio.song.run ("transport.record");
    REQUIRE_FALSE (studio.isRecording());

    const auto tracks = phazite::getTrackIDs (song);
    REQUIRE (tracks.size() == tracksBefore.size() + 1);
    const auto takeTrack = tracks[1];
    REQUIRE (tracks[0] == track);
    CHECK (phazite::getTrackName (song, takeTrack) == juce::String ("Vox (audio)"));
    const auto taken = phazite::getClipValues (song, takeTrack);
    REQUIRE (taken.size() == 2);
    CHECK (taken[0].isAudio());
    CHECK (taken[1].isAudio());
    CHECK (phazite::getClips (song, track).size() == 1);
}

TEST_CASE ("A take after a jump whose track made before is gone, or was given notes, goes on a new track again")
{
    // placeTake()'s madeBefore names the track the take before went on (Take::followOn()); one deleted since, taken away by an
    // Undo of the take before's Record step, or given notes, can't take it.
    auto song = phazite::createSong();
    const auto track = phazite::getTrackIDs (*song).front();
    REQUIRE (phazite::test::addMidiClip (*song, track, { phazite::test::at (0.0), phazite::test::at (2.0) }).isValid());
    const phazite::test::TemporaryFolder temporary;
    phazite::TrackID madeBefore;
    auto takes = 0;

    // A second's take, in a Record step as the session places it; the track it went on.
    const auto placeOne = [&]
    {
        phazite::TakePlace take;
        take.sampleRate = 48000.0;
        take.frames = take.stop = 48000;
        const auto file = phazite::test::writeSound (temporary.folder.getChildFile ("Take " + juce::String (++takes) + ".wav"), 1.0);
        const phazite::UndoStep step (*song, "Record");
        REQUIRE (phazite::placeTake (*song, track, file, take, &madeBefore).size() == 1);
        return madeBefore;
    };

    const auto first = placeOne();
    REQUIRE (first.isValid());
    CHECK (placeOne() == first); // still there, holding audio: the same

    // Deleted.
    {
        const phazite::UndoStep step (*song, "Delete Track");
        phazite::deleteTracks (*song, { first }, nullptr);
    }
    const auto second = placeOne();
    CHECK (second.isValid());
    CHECK (second != first);

    // Taken away by an Undo of its take's step.
    phazite::undo (*song);
    REQUIRE (phazite::findTrack (*song, second).has_value() == false);
    const auto third = placeOne();
    CHECK (third.isValid());
    CHECK (third != second);

    // Given notes: its audio gone, a MIDI clip on it.
    {
        const phazite::UndoStep step (*song, "Notes");
        phazite::deleteClips (*song, phazite::getClips (*song, third), false);
        REQUIRE (phazite::test::addMidiClip (*song, third, { phazite::test::at (0.0), phazite::test::at (2.0) }).isValid());
    }
    const auto fourth = placeOne();
    CHECK (fourth.isValid());
    CHECK (fourth != third);
    CHECK (phazite::getClips (*song, third).size() == 1); // its notes, untouched
}

TEST_CASE ("A take's new track below a track without a colour of its own takes the colour that track shows")
{
    // A track with none shows its row's in the palette (getTrackColour()); the new track, a row below, would show the next.
    auto song = phazite::createSong();
    const auto track = phazite::insertPlainTrack (*song, phazite::getTrackIDs (*song).back());
    {
        const auto found = phazite::findTrack (*song, track);
        REQUIRE (found);
        REQUIRE_FALSE (found->colour.has_value());
    }
    const auto place = (int) phazite::getTrackPlace (*song, track).index;
    const auto shown = phazite::getTrackColour (*song, track, place);
    REQUIRE (phazite::test::addMidiClip (*song, track, { phazite::test::at (0.0), phazite::test::at (2.0) }).isValid());

    const phazite::test::TemporaryFolder temporary;
    phazite::TakePlace take;
    take.sampleRate = 48000.0;
    take.frames = take.stop = 48000;
    {
        const phazite::UndoStep step (*song, "Record");
        REQUIRE (phazite::placeTake (*song, track, phazite::test::writeSound (temporary.folder.getChildFile ("Take.wav"), 1.0), take).size()
                 == 1);
    }

    const auto tracks = phazite::getTrackIDs (*song);
    REQUIRE (tracks.size() == 3);
    CHECK (phazite::getTrackColour (*song, tracks[(size_t) place + 1], place + 1) == shown);
}

TEST_CASE ("A take round a looped range, and one punched in, on a track given notes go on one new track below it, each one step")
{
    // Placed as the recorder places a take as it stops (placeTake()), in a step "Record" as the session places it, on a
    // track that holds a MIDI clip by then (known bug 235).
    auto song = phazite::createSong();
    const auto track = phazite::getTrackIDs (*song).front();
    phazite::setTrackName (*song, track, "Keys");
    const auto notes = phazite::test::addMidiClip (*song, track, { phazite::test::at (0.0), phazite::test::at (2.0) });
    REQUIRE (notes.isValid());
    const phazite::test::TemporaryFolder temporary;
    phazite::test::UndoCheck undo (*song);
    const auto second = (std::int64_t) 48000;

    // Places a take and returns the track it went on, checking that it is a new one right below the track.
    const auto placeRecorded = [&] (const phazite::TakePlace& take, const juce::String& name, size_t clipsKept)
    {
        const auto before = phazite::getTrackIDs (*song);
        const auto file = phazite::test::writeSound (temporary.folder.getChildFile (name), 4.0);
        undo.check ("Record",
                    [&]
                    {
                        const phazite::UndoStep step (*song, "Record");
                        CHECK (phazite::placeTake (*song, track, file, take).size() == clipsKept);
                    });
        const auto after = phazite::getTrackIDs (*song);
        REQUIRE (after.size() == before.size() + 1);
        REQUIRE (after[0] == track);
        CHECK (std::find (before.begin(), before.end(), after[1]) == before.end());
        CHECK (phazite::getTrackName (*song, after[1]) == juce::String ("Keys (audio)"));
        CHECK (phazite::getClips (*song, track) == std::vector { notes });
        return after[1];
    };

    // Recorded from the song's start, round a second's range from 1 to 2 seconds twice: the part before the range and the
    // range's takes, both on the one new track.
    phazite::TakePlace looped;
    looped.sampleRate = (double) second;
    looped.frames = looped.stop = 3 * second;
    looped.loop = phazite::TakeLoop { second, 2 * second };
    const auto loopTrack = placeRecorded (looped, "Looped.wav", 2);
    const auto loopClips = phazite::getClips (*song, loopTrack);
    REQUIRE (loopClips.size() == 2);
    CHECK (phazite::getClipTakeCount (*song, loopClips.back()) == 2);

    // Punched in from 1 to 2 seconds: the punch's clip alone, on a new track again (the one before is below it now).
    phazite::TakePlace punched;
    punched.sampleRate = (double) second;
    punched.frames = punched.stop = 4 * second;
    punched.punch = juce::Range<std::int64_t> (second, 2 * second);
    const auto punchTrack = placeRecorded (punched, "Punched.wav", 1);
    CHECK (punchTrack != loopTrack);
    CHECK (phazite::getClips (*song, punchTrack).size() == 1);
    CHECK (phazite::getClips (*song, loopTrack).size() == 2);

    undo.walkBackAndForth();
}

TEST_CASE ("An input recorded on a new track adds a track called Audio after the selected one, armed with it, as one undo step")
{
    TestSong song;
    EnginePlayback playback; // a device with two inputs
    auto& context = song.context;
    auto& selection = getSelection (context);
    selection.selectOnly (song.firstTrack);
    song.context.getSongHistory()->clear();

    const auto track = phazite::addTrackForInput (context, "1+2");
    REQUIRE (track.isValid());
    const auto tracks = phazite::getTrackIDs (*phazite::findSong (context));
    REQUIRE (tracks.size() == 2);
    CHECK (tracks[1] == track); // after the selected track
    CHECK (phazite::getTrackName (*phazite::findSong (context), track) == juce::String ("Audio"));
    CHECK (phazite::getTrackInput (context, track) == juce::String ("1+2"));
    CHECK (phazite::getLastInput (context) == juce::String ("1+2"));
    CHECK (phazite::isArmed (context, track));
    CHECK (selection.getTracks() == std::vector { track });
    CHECK (context.getSongHistory()->getUndoName() == juce::String ("Add Audio Track"));
    CHECK (phazite::describeRecordTargets (context) == juce::String ("Audio (In 1+2)"));

    // The next is called Audio 2; an input the device doesn't have adds none.
    const auto second = phazite::addTrackForInput (context, "1");
    CHECK (phazite::getTrackName (*phazite::findSong (context), second) == juce::String ("Audio 2"));
    CHECK (phazite::describeRecordTargets (context) == juce::String ("Audio (In 1+2) and Audio 2 (In 1)"));
    CHECK_FALSE (phazite::addTrackForInput (context, "3+4").isValid());

    // Undone, each goes, and nothing stays armed.
    phazite::undo (*phazite::findSong (context));
    phazite::undo (*phazite::findSong (context));
    CHECK (phazite::getTrackIDs (*phazite::findSong (context)).size() == 1);
    CHECK (phazite::getArmedTracks (context).empty());
}

TEST_CASE ("A track hears its input while it is armed, or always, as its monitoring says, stopped or playing")
{
    TestSong song;
    EnginePlayback playback (EnginePlayback::Input::tone);
    phazite::setTrackInput (song.context, song.firstTrack, "1");
    const auto level = [&playback]
    {
        playback.play (0.05); // the change, and the fader easing
        const auto heard = playback.play (0.1);
        return heard.getMagnitude (0, 0, heard.getNumSamples());
    };

    CHECK (level() == 0.0f); // not armed

    phazite::setArmed (song.context, song.firstTrack, true);
    CHECK (level() > 0.1f);
    song.run ("transport.playStop");
    CHECK (level() > 0.1f);
    song.run ("transport.playStop");

    phazite::setInputMonitoring (song.context, song.firstTrack, phazite::InputMonitoring::never);
    CHECK (level() == 0.0f);

    phazite::setArmed (song.context, song.firstTrack, false);
    phazite::setInputMonitoring (song.context, song.firstTrack, phazite::InputMonitoring::always);
    CHECK (level() > 0.1f);
}

TEST_CASE ("The audio settings' correction moves what an input records earlier")
{
    // On the tests' audio device, in real time, which has the inputs that keep the correction: its output comes back a
    // block later, which it reports as its delay, so that the clicks would land on their beats, and the correction puts
    // them a block earlier.
    TestSong song;
    const RealTimePlayback playback (RealTimePlayback::Input::loopback);
    song.setTempo (120.0);
    song.setSwitch ("transport.metronome", true);
    song.setSwitch ("transport.countIn", false);
    phazite::setTrackInput (song.context, song.firstTrack, "1");
    phazite::setInputMonitoring (song.context, song.firstTrack, phazite::InputMonitoring::never);
    phazite::setArmed (song.context, song.firstTrack, true);
    REQUIRE (playback.waitForBlocks (RealTimePlayback::blocksFor (0.3))); // the inputs opened, as the device plays again
    REQUIRE (phazite::isArmed (song.context, song.firstTrack));
    auto& audioIO = phazite::getAudioIO (phazite::test::getEngineContext());
    audioIO.setRecordingCorrection (256.0 / 48.0); // a block, in milliseconds

    song.run ("transport.record");
    REQUIRE (playback.waitForBlocks (RealTimePlayback::blocksFor (1.2))); // played, however long a busy machine takes
    song.run ("transport.record");
    audioIO.setRecordingCorrection (0.0);

    const auto audio = phazite::renderWithOwnEngine (*phazite::findSong (song.context), (int) (1.2 * RealTimePlayback::sampleRate),
                                                     RealTimePlayback::sampleRate, 256);
    const auto clicks =
        findClicks ({ audio.getReadPointer (0), audio.getReadPointer (0) + audio.getNumSamples() }, RealTimePlayback::sampleRate);
    REQUIRE (clicks.size() >= 2);
    CHECK (clicks[clicks.size() - 2] == clickOn (1.0) - 256);
    CHECK (clicks.back() == clickOn (2.0) - 256);
}

TEST_CASE ("A session that goes with a take still waiting for a drag places it, without a word")
{
    // A reviewer, 2026-11-15: no test reached it. The session's destructor places what still waits, its problem report
    // let go of first (what owns it may be going too).
    EngineStudio studio;
    auto& context = studio.song.context;
    const auto track = studio.song.firstTrack;
    phazite::Song::Ptr song (phazite::findSong (context));
    juce::StringArray problems;
    phazite::setProblemReporter (context, [&problems] (const juce::String& title, const juce::String&) { problems.add (title); });

    studio.song.run ("transport.record");
    REQUIRE (studio.isRecording());
    studio.playback.play (1.0);
    auto* take = phazite::getSession (context)->getTake();
    REQUIRE (take != nullptr);

    // Written as far as beat 1's click before the drive fills, as the tests above wait: the writing thread, late on a busy
    // machine, had written less than a take keeps, and the session placed no clip (CI's release build, 2026-11-17).
    const auto span = phazite::BeatRange (phazite::BeatPosition::fromBeats (1.0), phazite::BeatPosition::fromBeats (1.25));
    REQUIRE (phazite::test::dispatchMessagesUntil ([&] { return phazite::getRecordingLevels (context, track, span, 1)[0] > 0.0f; }));
    take->fillDrive(); // it would say "Recording stopped" as it is placed
    {
        auto volume = phazite::getVolume (context, track);
        volume.beginGesture();
        volume.setValue (0.3f);
        studio.playback.play (0.5);
        REQUIRE (phazite::test::dispatchMessagesUntil ([&studio] { return ! studio.isRecording(); }));
        CHECK (phazite::getClips (*song, track).empty()); // waiting for the drag

        setSong (context, nullptr); // the session goes
        CHECK (phazite::getClips (*song, track).size() == 1);
        CHECK (problems.isEmpty());
        volume.cancelGesture();
    }

    setSong (context, song.get());
}

TEST_CASE ("A take that ends during a tempo's drag places its audio by its own tempo, as its notes are")
{
    // A reviewer, 2026-11-15: the take's notes went in by the tempo it was recorded at, its audio by seconds through the
    // song's new tempo, so one take's audio and notes landed at different beats. Here from beat 2 at 120 BPM, the tempo
    // dragged to 60 as the take stops.
    EngineStudio studio;
    auto& context = studio.song.context;
    phazite::movePlayhead (context, phazite::BeatPosition::fromBeats (2.0));
    studio.song.run ("transport.record");
    REQUIRE (studio.isRecording());
    studio.playback.play (1.0);

    auto tempo = phazite::getTempoHandle (context);
    tempo.beginGesture();
    tempo.setValue (60.0);
    studio.song.run ("transport.record");
    tempo.endGesture();

    const auto clips = phazite::getClips (context, studio.song.firstTrack);
    REQUIRE (clips.size() == 1);
    CHECK (clips[0].range.getStart().inBeats() == doctest::Approx (2.0));
}

//==============================================================================
// Record Again (player/transport/internal/Recording.h: recordAgain()): the take being recorded is dropped, and the song plays
// again from where it began, recording anew.
namespace
{
using phazite::test::at;

// In beats: what came in a block late ends a block early; and what sounded fades out before the song starts again.
constexpr auto lateBlock = 256.0 / 24000.0, fadeOut = 2.0 * phazite::engine::Engine::fadeSeconds;

// The commands.
constexpr const char* recordKey = "transport.record";
constexpr const char* againKey = "transport.recordAgain";

// The sound files in the folder a song's recordings go into.
juce::StringArray findRecordings (const TestSong& song)
{
    juce::StringArray names;

    for (const auto& file : phazite::getRecordingsFolder (*phazite::findSong (song.context)).findChildFiles (juce::File::findFiles, false))
        names.add (file.getFileName());

    names.sort (false);
    return names;
}

// Whether a take has written anything down for a crash, once all of it is written.
bool hasJournal (const TestSong& song)
{
    phazite::getSession (song.context)->writeJournalNow();
    return ! phazite::Project::findTakeJournals (song.getProject().getFile()).empty();
}

// Whether the playhead is at a beat, to within a block or two: between two, the clock says where it is.
bool isPlayheadAt (const TestSong& song, double beat)
{
    return std::abs (phazite::getPlayheadBeat (song.context).inBeats() - beat) < 2.0 * lateBlock;
}

// Fails (CHECK) unless the clicks in a song rendered are on these beats, no others.
void checkClicks (EngineStudio& studio, double seconds, const std::vector<double>& beats)
{
    const auto clicks = studio.renderClicks (seconds);
    juce::StringArray found;

    for (const auto click : clicks)
        found.add (juce::String ((double) (click - 1) / 24000.0, 4));

    INFO (found.joinIntoString (" "));
    REQUIRE (clicks.size() == beats.size());

    for (size_t i = 0; i < clicks.size(); ++i)
    {
        CAPTURE (i);
        CHECK (clicks[i] == clickOn (beats[i]));
    }
}
} // namespace

TEST_CASE ("Record Again drops the take being recorded, its file too, and records it again from where it began, as one Record step")
{
    EngineStudio studio;
    auto& context = studio.song.context;
    const auto track = studio.song.firstTrack;
    const auto* again = studio.song.commands.find (againKey);
    REQUIRE (again != nullptr);
    CHECK_FALSE (again->isEnabled()); // nothing records
    phazite::movePlayhead (context, at (0.5));
    studio.song.run (recordKey);
    REQUIRE (studio.isRecording());
    CHECK (again->isEnabled());
    studio.playback.play (1.0); // to beat 2.5
    const auto files = findRecordings (studio.song);
    REQUIRE (files.size() == 1);
    CHECK (hasJournal (studio.song));

    // It goes at once, with nothing to undo: no clip, and its file's name free for the one recorded in its place.
    studio.song.run (againKey);
    CHECK (studio.isRecording());
    CHECK (phazite::isPlaying (context));
    CHECK (phazite::getClips (context, track).empty());
    CHECK_FALSE (context.getSongHistory()->canUndo());
    CHECK (findRecordings (studio.song) == files);

    studio.playback.play (2.2); // to beat 4.9, less the fade out of what sounded
    CHECK (isPlayheadAt (studio.song, 4.9 - fadeOut));
    studio.song.run (recordKey);
    CHECK_FALSE (studio.isRecording());
    CHECK (phazite::getPlayheadBeat (context).inBeats() == doctest::Approx (0.5));

    // The second alone, from the beat the first began on, with every click where it played.
    const auto clips = phazite::getClips (context, track);
    REQUIRE (clips.size() == 1);
    CHECK (clips[0].range.getStart().inBeats() == doctest::Approx (0.5));
    CHECK (clips[0].range.getLength().inBeats() == doctest::Approx (4.4 - lateBlock - fadeOut));
    CHECK (findRecordings (studio.song) == files);
    checkClicks (studio, 2.6, { 1.0, 2.0, 3.0, 4.0 });

    CHECK (context.getSongHistory()->getUndoName() == juce::String ("Record"));
    phazite::undo (*phazite::findSong (context));
    CHECK (phazite::getClips (context, track).empty());
    CHECK_FALSE (context.getSongHistory()->canUndo());

    // Stopped, there is nothing to record again.
    CHECK_FALSE (again->isEnabled());
    phazite::recordAgain (*phazite::findSong (context));
    CHECK_FALSE (studio.isRecording());
    CHECK_FALSE (phazite::isPlaying (context));
}

TEST_CASE ("A take dropped by Record Again and then stopped before anything of the next came in leaves nothing behind")
{
    // Asked for in a row, with no block of the engine's between; or stopped in the count-in.
    for (const auto countIn : { false, true })
    {
        CAPTURE (countIn);
        EngineStudio studio;
        const juce::ScopeGuard countInOff { [&studio] { studio.song.setSwitch ("transport.countIn", false); } }; // the app's setting
        studio.song.setSwitch ("transport.countIn", countIn);
        studio.song.run (recordKey);
        studio.playback.play (3.0);
        studio.song.run (againKey);

        if (countIn)
            studio.playback.play (1.0);

        studio.song.run (recordKey);
        CHECK_FALSE (studio.isRecording());
        studio.playback.play (0.5);
        CHECK_FALSE (phazite::isPlaying (studio.song.context));
        CHECK (phazite::getPlayheadBeat (studio.song.context).inBeats() == doctest::Approx (0.0));
        CHECK (phazite::getClips (studio.song.context, studio.song.firstTrack).empty());
        CHECK_FALSE (studio.song.context.getSongHistory()->canUndo());
        CHECK (findRecordings (studio.song).isEmpty());
        CHECK_FALSE (hasJournal (studio.song));
    }
}

TEST_CASE ("Record Again counts in as Record does, and begins the count-in anew where it is asked for during it")
{
    for (const auto duringCountIn : { false, true })
    {
        CAPTURE (duringCountIn);
        EngineStudio studio;
        const juce::ScopeGuard countInOff { [&studio] { studio.song.setSwitch ("transport.countIn", false); } }; // the app's setting
        studio.song.setSwitch ("transport.countIn", true);
        studio.song.run (recordKey);
        studio.playback.play (duringCountIn ? 1.1 : 3.1); // of a bar of count-in, two seconds; or 1.1 s into the take
        studio.song.run (againKey);
        CHECK (studio.isRecording());
        studio.playback.play (1.9);
        CHECK (phazite::getPlayheadBeat (studio.song.context).inBeats() == doctest::Approx (0.0)); // counting in
        studio.playback.play (1.3);                                                                // to beat 2.4
        studio.song.run (recordKey);

        const auto clips = phazite::getClips (studio.song.context, studio.song.firstTrack);
        REQUIRE (clips.size() == 1);
        CHECK (clips[0].range.getStart().inBeats() == doctest::Approx (0.0));
        CHECK (clips[0].range.getLength().inBeats() == doctest::Approx (2.4 - lateBlock - (duringCountIn ? 0.0 : fadeOut)));
        checkClicks (studio, 1.4, { 0.0, 1.0, 2.0 });
    }
}

TEST_CASE ("A take begun while the song plays is recorded again from where it began, and Stop goes back to where Play starts")
{
    // Asked for a second after Record, or at once, before the engine has played on with the take.
    for (const auto recorded : { 1.0, 0.0 })
    {
        CAPTURE (recorded);
        EngineStudio studio;
        auto& context = studio.song.context;
        studio.song.run ("transport.playStop");
        studio.playback.play (0.75); // to beat 1.5
        studio.song.run (recordKey);

        if (recorded > 0.0)
            studio.playback.play (recorded);

        studio.song.run (againKey);
        CHECK (studio.isRecording());
        studio.playback.play (1.0);
        CHECK (isPlayheadAt (studio.song, 3.5 - fadeOut));
        studio.song.run (recordKey);
        CHECK (phazite::getPlayheadBeat (context).inBeats() == doctest::Approx (0.0));

        // Where the engine took the first one up, to the sample; where it hadn't yet, where the playhead was.
        const auto clips = phazite::getClips (context, studio.song.firstTrack);
        REQUIRE (clips.size() == 1);
        CHECK (std::abs (clips[0].range.getStart().inBeats() - 1.5) < (recorded > 0.0 ? 1.0e-6 : 2.0 * lateBlock));
        CHECK (clips[0].range.getLength().inBeats() == doctest::Approx (2.0 - lateBlock - fadeOut));
        checkClicks (studio, 2.2, { 2.0, 3.0 });
    }
}

TEST_CASE ("After a jump Record Again records again from where the playhead landed, and what was recorded before the jump stays")
{
    EngineStudio studio;
    auto& context = studio.song.context;
    const auto track = studio.song.firstTrack;
    studio.song.run (recordKey);
    studio.playback.play (1.2); // to beat 2.4
    phazite::movePlayhead (context, at (8.5));

    // Again after a while there, twice; or as soon as the playhead is moved, with no block of the engine's between.
    SUBCASE ("Once it has recorded there")
    {
        studio.playback.play (0.7);
        studio.song.run (againKey);
        studio.playback.play (0.4);
        studio.song.run (againKey);
    }

    SUBCASE ("Before it has")
    {
        studio.song.run (againKey);
    }

    CHECK (studio.isRecording());
    studio.playback.play (1.2); // to beat 10.9
    studio.song.run (recordKey);

    const auto clips = phazite::getClips (context, track);
    REQUIRE (clips.size() == 2);
    CHECK (clips[0].range.getStart().inBeats() == doctest::Approx (0.0));
    CHECK (clips[0].range.getLength().inBeats() == doctest::Approx (2.4 - lateBlock));
    CHECK (clips[1].range.getStart().inBeats() == doctest::Approx (8.5));
    CHECK (clips[1].range.getLength().inBeats() == doctest::Approx (2.4 - lateBlock - fadeOut));
    CHECK (findRecordings (studio.song).size() == 2);
    checkClicks (studio, 5.6, { 0.0, 1.0, 2.0, 9.0, 10.0 });

    // Each a Record step of its own.
    phazite::undo (*phazite::findSong (context));
    REQUIRE (phazite::getClips (context, track).size() == 1);
    phazite::undo (*phazite::findSong (context));
    CHECK (phazite::getClips (context, track).empty());
    CHECK_FALSE (context.getSongHistory()->canUndo());
}

TEST_CASE ("The playhead moved as soon as Record Again is asked for: recording goes on where it was put, with nothing kept before it")
{
    // With no block of the engine's between, or in the middle of the fade out before the song starts again (3 ms): the take
    // that Record Again made never starts. Away from the beats, as a click that sounds rings on across a jump.
    for (const auto between : { 0, 64 })
    {
        CAPTURE (between);
        EngineStudio studio;
        auto& context = studio.song.context;
        studio.song.run (recordKey);
        studio.playback.play (1.1); // to beat 2.2
        studio.song.run (againKey);

        if (between > 0)
            studio.playback.playSamples (between);

        phazite::movePlayhead (context, at (8.5));
        CHECK (studio.isRecording());
        studio.playback.play (1.2); // to beat 10.9
        studio.song.run (recordKey);

        const auto clips = phazite::getClips (context, studio.song.firstTrack);
        REQUIRE (clips.size() == 1);
        CHECK (clips[0].range.getStart().inBeats() == doctest::Approx (8.5));
        CHECK (findRecordings (studio.song).size() == 1);
        checkClicks (studio, 5.6, { 9.0, 10.0 });
    }
}

TEST_CASE ("Record Again pressed twice in a row records once from where the take began")
{
    // With no block of the engine's between the two, in the middle of the first's fade out, and a little after it started.
    for (const auto between : { 0, 64, 300 })
    {
        CAPTURE (between);
        EngineStudio studio;
        auto& context = studio.song.context;
        phazite::movePlayhead (context, at (2.0));
        studio.song.run (recordKey);
        studio.playback.play (1.0);
        studio.song.run (againKey);

        if (between > 0)
            studio.playback.playSamples (between);

        studio.song.run (againKey);
        studio.playback.play (1.2);
        studio.song.run (recordKey);

        const auto clips = phazite::getClips (context, studio.song.firstTrack);
        REQUIRE (clips.size() == 1);
        CHECK (clips[0].range.getStart().inBeats() == doctest::Approx (2.0));
        CHECK (findRecordings (studio.song).size() == 1);
        checkClicks (studio, 2.4, { 2.0, 3.0, 4.0 });
        phazite::undo (*phazite::findSong (context));
        CHECK_FALSE (context.getSongHistory()->canUndo());
    }
}

TEST_CASE ("Round a looped range Record Again drops every time round, and records again from where recording began")
{
    EngineStudio studio;
    auto& context = studio.song.context;
    auto& song = *phazite::findSong (context);
    const auto track = studio.song.firstTrack;

    SUBCASE ("From the range's start")
    {
        phazite::loopBeatRange (song, 0.0, 2.0);
        studio.song.run (recordKey);
        studio.playback.play (3.5); // half way through the fourth time round
        studio.song.run (againKey);
        CHECK (phazite::isLoopOn (context));
        studio.playback.play (1.5); // through the second
        studio.song.run (recordKey);

        const auto clips = phazite::getClips (context, track);
        REQUIRE (clips.size() == 1);
        CHECK (clips[0].range.getStart().inBeats() == doctest::Approx (0.0));
        CHECK (clips[0].range.getEnd().inBeats() == doctest::Approx (2.0));
        CHECK (phazite::getClipTakes (context, clips[0].id).count == 2);
        checkClicks (studio, 1.0, { 0.0, 1.0 });
    }

    SUBCASE ("From before the range")
    {
        phazite::loopBeatRange (song, 4.0, 8.0);
        studio.song.run (recordKey);
        studio.playback.play (5.0); // to beat 6 the second time round
        studio.song.run (againKey);
        studio.playback.play (0.5);
        CHECK (isPlayheadAt (studio.song, 1.0 - fadeOut));
        studio.playback.play (4.5); // to beat 6 the second time round again
        studio.song.run (recordKey);

        const auto clips = phazite::getClips (context, track);
        REQUIRE (clips.size() == 2);
        CHECK (clips[0].range.getStart().inBeats() == doctest::Approx (0.0));
        CHECK (clips[0].range.getEnd().inBeats() == doctest::Approx (4.0));
        CHECK (clips[1].range.getStart().inBeats() == doctest::Approx (4.0));
        CHECK (clips[1].range.getEnd().inBeats() == doctest::Approx (8.0));
        CHECK (clips[1].takes == 2);
        checkClicks (studio, 4.2, { 0.0, 1.0, 2.0, 3.0, 4.0, 5.0, 6.0, 7.0 });
    }

    SUBCASE ("From within the range")
    {
        phazite::loopBeatRange (song, 4.0, 8.0);
        phazite::movePlayhead (context, at (5.0));
        studio.song.run (recordKey);
        studio.playback.play (3.0); // to beat 7 the second time round
        studio.song.run (againKey);
        studio.playback.play (1.0); // to beat 7
        studio.song.run (recordKey);

        const auto clips = phazite::getClips (context, track);
        REQUIRE (clips.size() == 1);
        CHECK (clips[0].range.getStart().inBeats() == doctest::Approx (5.0));
        CHECK (clips[0].range.getEnd().inBeats() == doctest::Approx (7.0 - lateBlock - fadeOut));
        CHECK (clips[0].takes == 0);
        checkClicks (studio, 3.6, { 5.0, 6.0 });
    }

    CHECK (findRecordings (studio.song).size() == 1);
}

TEST_CASE ("Punched in, Record Again plays again from where Play started, and keeps what falls in the range")
{
    EngineStudio studio;
    auto& context = studio.song.context;
    phazite::loopBeatRange (*phazite::findSong (context), 2.0, 4.0);
    phazite::setPunchOn (context, true);
    studio.song.run (recordKey);
    studio.playback.play (1.5); // to beat 3, within the range
    studio.song.run (againKey);
    studio.playback.play (0.5);
    CHECK (isPlayheadAt (studio.song, 1.0 - fadeOut));
    studio.playback.play (2.0); // to beat 5
    studio.song.run (recordKey);

    const auto clips = phazite::getClips (context, studio.song.firstTrack);
    REQUIRE (clips.size() == 1);
    CHECK (clips[0].range.getStart().inBeats() == doctest::Approx (2.0).epsilon (0.01)); // its crossfade a little before
    CHECK (clips[0].range.getEnd().inBeats() == doctest::Approx (4.0).epsilon (0.01));
    CHECK (findRecordings (studio.song).size() == 1);
}

TEST_CASE ("Record Again records onto the tracks that are armed by then, one armed during the take too")
{
    // A take that goes on after a jump leaves that one out, as its input isn't open; dropped, the take holds no input open.
    EngineStudio studio;
    auto& context = studio.song.context;
    const auto first = studio.song.firstTrack, second = studio.song.addTrack ("Second");
    phazite::setTrackInput (context, second, "2");
    phazite::setInputMonitoring (context, second, phazite::InputMonitoring::never);
    context.getSongHistory()->clear();
    studio.song.run (recordKey);
    studio.playback.play (0.5);
    phazite::setArmed (context, second, true);
    studio.playback.play (0.5);
    REQUIRE_FALSE (phazite::isRecordingOnto (context, second));

    SUBCASE ("Both")
    {
        studio.song.run (againKey);
        CHECK (phazite::isRecordingOnto (context, first));
        CHECK (phazite::isRecordingOnto (context, second));
        studio.playback.play (1.2);
        studio.song.run (recordKey);
        CHECK (findRecordings (studio.song).size() == 2);

        // One step for the two.
        for (const auto track : { first, second })
        {
            const auto clips = phazite::getClips (context, track);
            REQUIRE (clips.size() == 1);
            CHECK (clips[0].range.getStart().inBeats() == doctest::Approx (0.0));
            CHECK (clips[0].range.getLength().inBeats() == doctest::Approx (2.4 - lateBlock - fadeOut));
        }

        phazite::undo (*phazite::findSong (context));
        CHECK (phazite::getClips (context, first).empty());
        CHECK (phazite::getClips (context, second).empty());
        CHECK_FALSE (context.getSongHistory()->canUndo());
    }

    SUBCASE ("The one armed since alone, as the first isn't any more")
    {
        phazite::setArmed (context, first, false);
        studio.song.run (againKey);
        CHECK_FALSE (phazite::isRecordingOnto (context, first));
        CHECK (phazite::isRecordingOnto (context, second));
        studio.playback.play (1.2);
        studio.song.run (recordKey);
        CHECK (phazite::getClips (context, first).empty());
        CHECK (phazite::getClips (context, second).size() == 1);
        CHECK (findRecordings (studio.song).size() == 1);
    }

    SUBCASE ("Neither: nothing would be recorded, so the take goes on, and Stop keeps it")
    {
        phazite::setArmed (context, first, false);
        phazite::setArmed (context, second, false);
        CHECK_FALSE (studio.song.commands.find (againKey)->isEnabled());
        phazite::recordAgain (*phazite::findSong (context));
        CHECK (studio.isRecording());
        studio.playback.play (0.2);
        studio.song.run (recordKey);
        const auto clips = phazite::getClips (context, first);
        REQUIRE (clips.size() == 1);
        CHECK (clips[0].range.getLength().inBeats() == doctest::Approx (2.4 - lateBlock));
    }
}

TEST_CASE ("Record Again leaves alone a take that has stopped and waits for a drag's end")
{
    EngineStudio studio;
    auto& context = studio.song.context;
    const auto track = studio.song.firstTrack;
    studio.song.run (recordKey);
    studio.playback.play (1.2); // to beat 2.4
    auto volume = phazite::getVolume (context, track);
    volume.beginGesture();
    volume.setValue (0.3f);
    studio.song.run (recordKey); // stopped while the fader is held: its clip waits
    phazite::movePlayhead (context, at (4.0));
    studio.song.run (recordKey);
    studio.playback.play (1.0);
    studio.song.run (againKey);
    CHECK (phazite::getClips (context, track).empty());
    volume.endGesture();
    CHECK (phazite::getClips (context, track).size() == 1);

    studio.playback.play (1.2);
    studio.song.run (recordKey);
    const auto clips = phazite::getClips (context, track);
    REQUIRE (clips.size() == 2);
    CHECK (clips[0].range.getStart().inBeats() == doctest::Approx (0.0));
    CHECK (clips[0].range.getLength().inBeats() == doctest::Approx (2.4 - lateBlock));
    CHECK (clips[1].range.getStart().inBeats() == doctest::Approx (4.0));
    CHECK (findRecordings (studio.song).size() == 2);
}

TEST_CASE ("The automation written by hand while a take is dropped stays, in a step of its own, as at a stop")
{
    // Its lane would otherwise follow the pan in the next take, or go with the sound it was moved to: Record Again is about the
    // take alone, and Undo takes the automation back.
    EngineStudio studio;
    auto& context = studio.song.context;
    const auto track = studio.song.firstTrack;
    phazite::setAutomationMode (context, track, phazite::AutomationMode::latch);
    context.getSongHistory()->clear();
    auto pan = phazite::getPan (context, track);
    const auto lane = pan.getRef();
    studio.song.run (recordKey);
    studio.playback.play (0.5);
    pan.setValue (-0.5f); // latched from beat 1 on
    studio.playback.play (0.5);
    studio.song.run (againKey);
    CHECK (context.getSongHistory()->getUndoName() == juce::String ("Record Automation"));
    const auto written = phazite::getAutomationPoints (context, lane);
    REQUIRE (written.size() >= 2);
    CHECK (written.back().beat.inBeats() == doctest::Approx (2.0).epsilon (0.05)); // where the song was heard as it was asked for

    // The next take writes none, as nothing is moved in it.
    studio.playback.play (2.0);
    studio.song.run (recordKey);
    CHECK (phazite::getAutomationPoints (context, lane).size() == written.size());
    CHECK (phazite::getClips (context, track).size() == 1);
    CHECK (context.getSongHistory()->getUndoName() == juce::String ("Record"));
    phazite::undo (*phazite::findSong (context));
    CHECK (context.getSongHistory()->getUndoName() == juce::String ("Record Automation"));
}

TEST_CASE ("During a take recorded again automation is written as in any: in Latch from a control's first move, in Write from the start")
{
    EngineStudio studio;
    auto& context = studio.song.context;
    const auto track = studio.song.firstTrack;
    phazite::setAutomationMode (context, track, phazite::AutomationMode::latch);
    auto pan = phazite::getPan (context, track);
    const auto lane = pan.getRef();
    studio.song.run (recordKey);
    studio.playback.play (0.5);
    studio.song.run (againKey);
    CHECK (phazite::getAutomationPoints (context, lane).empty());
    studio.playback.play (0.5);
    pan.setValue (-0.5f); // at beat 1, latched from there on
    studio.playback.play (0.5);
    studio.song.run (recordKey);

    const auto written = phazite::getAutomationPoints (context, lane);
    REQUIRE (written.size() >= 2);
    CHECK (written.front().beat.inBeats() == doctest::Approx (1.0).epsilon (0.05));
    CHECK (written.back().beat.inBeats() == doctest::Approx (2.0).epsilon (0.05));

    // Write: over all that plays, with the lane's value where the song starts.
    const auto volume = studio.song.getVolumeParameter (track);
    studio.song.addAutomation (volume, { { at (0.0), 0.25f }, { at (8.0), 0.75f } });
    phazite::setAutomationMode (context, track, phazite::AutomationMode::write);
    studio.song.run (recordKey);
    studio.playback.play (0.5);
    studio.song.run (againKey);
    studio.playback.play (1.5); // to beat 3
    studio.song.run (recordKey);
    auto flatUntil = 0.0;

    for (const auto& point : phazite::getAutomationPoints (context, volume))
        if (std::abs (point.position - 0.25f) < 0.001f)
            flatUntil = std::max (flatUntil, point.beat.inBeats());

    CHECK (flatUntil == doctest::Approx (3.0).epsilon (0.02));
}

TEST_CASE ("Record Again records the song as it is by then: at a tempo set just before, in the same turn of the message loop")
{
    // Before anything else heard of it: the take places what it records by the tempo the song is played at.
    EngineStudio studio;
    auto& context = studio.song.context;
    phazite::movePlayhead (context, at (2.0));
    studio.song.run (recordKey);
    studio.playback.play (0.5);
    studio.song.setTempo (60.0);
    studio.song.run (againKey);
    studio.playback.play (3.0); // to beat 5, less the fade out of what sounded
    studio.song.run (recordKey);

    const auto clips = phazite::getClips (context, studio.song.firstTrack);
    REQUIRE (clips.size() == 1);
    CHECK (clips[0].range.getStart().inBeats() == doctest::Approx (2.0));
    CHECK (clips[0].range.getEnd().inBeats() == doctest::Approx (5.0 - (lateBlock + fadeOut) / 2.0));
}

TEST_CASE ("Record Again records round the range looped by then, or straight on where none is looped any more")
{
    // The take dropped went on as it began: straight on, or round the range looped then.
    for (const auto isLoopedNow : { true, false })
    {
        CAPTURE (isLoopedNow);
        EngineStudio studio;
        auto& context = studio.song.context;
        auto& song = *phazite::findSong (context);
        phazite::loopBeatRange (song, 0.0, 2.0);

        if (isLoopedNow)
            phazite::toggleLoop (song);

        REQUIRE (phazite::isLoopOn (song) != isLoopedNow);
        studio.song.run (recordKey);
        studio.playback.play (0.5);
        phazite::toggleLoop (song);
        studio.playback.play (0.1);
        studio.song.run (againKey);
        studio.playback.play (1.75); // to beat 3.5: beat 1.5 the second time round
        CHECK (isPlayheadAt (studio.song, (isLoopedNow ? 1.5 : 3.5) - fadeOut));
        studio.song.run (recordKey);

        const auto clips = phazite::getClips (context, studio.song.firstTrack);
        REQUIRE (clips.size() == 1);
        CHECK (clips[0].range.getStart().inBeats() == doctest::Approx (0.0));
        CHECK (clips[0].range.getEnd().inBeats() == doctest::Approx (isLoopedNow ? 2.0 : 3.5 - lateBlock - fadeOut));
    }
}

TEST_CASE ("The take recorded in place of a dropped one starts where the playhead goes back to, whatever plays before it does")
{
    // The audio thread plays on while the message thread makes the next take: here a tenth of a second between the two.
    EngineStudio studio;
    auto& context = studio.song.context;
    auto& session = *phazite::getSession (context);
    auto& engine = session.getEngine();
    phazite::movePlayhead (context, at (2.0));
    studio.song.run (recordKey);
    studio.playback.play (0.5);
    const auto dropped = session.releaseTake();
    REQUIRE (dropped != nullptr);
    dropped->drop();
    const phazite::RecordFrom from { at (2.0), at (2.0) };
    const auto next = phazite::Take::start (session, { .from = from, .inPlaceOf = dropped.get() });
    REQUIRE (next != nullptr);
    const auto* recording = engine.getRecording();
    REQUIRE (recording != nullptr);
    studio.playback.play (0.1);
    CHECK_FALSE (recording->hasStarted());
    engine.startAgain (2.0);
    studio.playback.play (0.1);
    REQUIRE (recording->hasStarted());
    CHECK (recording->getStartSample() == 48000);
    next->drop();
    phazite::stopAndReturn (*phazite::findSong (context));
}

TEST_CASE ("Where the files of the take recorded again can't be made, the song stops, and Phazite says why")
{
    // With nothing recording, it would play on as if it did. Here the project's Audio folder is a file, where nothing can be made.
    EngineStudio studio;
    auto& context = studio.song.context;
    auto& song = *phazite::findSong (context);
    juce::StringArray problems;
    phazite::setProblemReporter (context, [&problems] (const juce::String& title, const juce::String& message)
                                 { problems.add (title + ": " + message); });
    phazite::movePlayhead (context, at (1.0));
    studio.song.run (recordKey);
    studio.playback.play (1.0);

    phazite::test::TemporaryFolder elsewhere;
    REQUIRE (elsewhere.folder.getChildFile ("Audio").replaceWithText ("in the way"));
    const auto file = song.getFile();
    song.setFile (elsewhere.folder.getChildFile ("Elsewhere.phazite"));
    studio.song.run (againKey);
    song.setFile (file);

    CHECK_FALSE (studio.isRecording());
    studio.playback.play (0.1);
    CHECK_FALSE (phazite::isPlaying (context));
    CHECK (phazite::getPlayheadBeat (context).inBeats() == doctest::Approx (1.0));
    REQUIRE (problems.size() == 1);
    CHECK (problems[0].startsWith ("Phazite can't record an input: "));
    CHECK (phazite::getClips (context, studio.song.firstTrack).empty());
    CHECK_FALSE (context.getSongHistory()->canUndo());
    CHECK (findRecordings (studio.song).isEmpty()); // the one dropped
}

TEST_CASE ("Little room on the drive is said as recording begins, not again after a jump or as Record Again is asked for")
{
    // A take dropped every few seconds would bring the notice each time.
    juce::StringArray problems;
    EngineStudio studio;
    phazite::setProblemReporter (studio.song.context,
                                 [&problems] (const juce::String& title, const juce::String&) { problems.add (title); });
    auto* session = phazite::getSession (studio.song.context);
    REQUIRE (session != nullptr);
    session->getRecorder().setFreeSpaceForTests (20'000'000); // about two minutes of one input
    const juce::StringArray once { "Little room left to record" }, twice { once[0], once[0] };
    studio.song.run (recordKey);
    REQUIRE (studio.isRecording());
    CHECK (problems == once);
    studio.playback.play (0.5);

    for (int i = 0; i < 2; ++i)
    {
        studio.song.run (againKey);
        studio.playback.play (0.5);
    }

    phazite::movePlayhead (studio.song.context, at (8.0));
    studio.playback.play (0.5);
    CHECK (problems == once);
    studio.song.run (recordKey);
    studio.song.run (recordKey); // stopped, and begun once more
    REQUIRE (studio.isRecording());
    CHECK (problems == twice);
    studio.song.run (recordKey);
}

TEST_CASE ("Record Again goes on where the audio device, opened anew for a track armed meanwhile, comes back at another rate")
{
    // Until the song is given for the device's rate no take starts (known bug 95's fix), and the device's own word for it comes
    // a message later: recording stopped without a word.
    TestSong song;
    auto& context = song.context;
    auto& devices = phazite::test::getEngineContext().getAudioDeviceManager();
    const juce::ScopeGuard closed { [&devices]
                                    {
                                        phazite::test::TestAudioDevice::ownSampleRate = 0.0;
                                        phazite::test::TestAudioDeviceType::close (devices);
                                        phazite::test::dispatchPendingMessages();
                                    } };
    constexpr int blockSize = 256;
    REQUIRE (phazite::test::TestAudioDeviceType::open (devices, 48000.0, blockSize, 1) != nullptr); // its first input alone
    phazite::test::dispatchPendingMessages();                                                       // the song for its rate
    const auto play = [&devices] (double seconds)
    {
        auto* device = phazite::test::TestAudioDevice::findIn (devices);
        REQUIRE (device != nullptr);
        juce::AudioBuffer<float> buffer (2, blockSize);

        for (auto left = std::lround (seconds * device->getCurrentSampleRate() / blockSize); left > 0; --left)
        {
            buffer.clear();
            device->process (buffer);
        }
    };

    const std::array tracks { song.firstTrack, song.addTrack ("Second") };
    const std::array inputs { "1", "2" };

    for (size_t i = 0; i < tracks.size(); ++i)
    {
        phazite::setTrackInput (context, tracks[i], inputs[i]);
        phazite::setInputMonitoring (context, tracks[i], phazite::InputMonitoring::never);
    }

    phazite::setArmed (context, tracks[0], true);
    juce::StringArray problems;
    phazite::setProblemReporter (context, [&problems] (const juce::String& title, const juce::String& message)
                                 { problems.add (title + ": " + message); });
    song.run (recordKey);
    REQUIRE (phazite::isRecording (context));
    problems.clear(); // that the drive of the machine that runs the tests has little room, say
    play (0.5);
    phazite::setArmed (context, tracks[1], true); // its input isn't open: it waits for the next take
    phazite::test::TestAudioDevice::ownSampleRate = 44100.0;
    song.run (againKey);
    REQUIRE (juce::exactlyEqual (phazite::test::TestAudioDevice::findIn (devices)->getCurrentSampleRate(), 44100.0));
    CHECK (phazite::isRecording (context));
    phazite::test::dispatchPendingMessages(); // the device's word, which leaves a take that began on it
    CHECK (phazite::isRecording (context));
    play (1.0);
    song.run (recordKey);
    CHECK (problems == juce::StringArray());

    for (const auto track : tracks)
    {
        CAPTURE (track.getRaw());
        const auto clips = phazite::getClips (context, track);
        REQUIRE (clips.size() == 1);
        CHECK (clips[0].range.getStart().inBeats() == doctest::Approx (0.0));
        CHECK (clips[0].range.getLength().inBeats() == doctest::Approx (2.0).epsilon (0.02));
    }
}

TEST_CASE ("What is recorded again on a track given notes meanwhile goes on the one new track below it, with what a jump left there")
{
    EngineStudio studio;
    auto& context = studio.song.context;
    auto& song = *phazite::findSong (context);
    const auto track = studio.song.firstTrack;
    const auto tracksBefore = phazite::getTrackIDs (song).size();
    studio.song.run (recordKey);
    studio.playback.play (0.6);
    {
        const phazite::UndoStep step (song, "Add Clip");
        REQUIRE (phazite::test::addMidiClip (song, track, { at (12.0), at (14.0) }).isValid());
    }
    phazite::movePlayhead (context, at (8.0)); // the take before goes on a new track
    studio.playback.play (0.6);
    studio.song.run (againKey);
    studio.playback.play (0.6);
    studio.song.run (recordKey);

    const auto tracks = phazite::getTrackIDs (song);
    REQUIRE (tracks.size() == tracksBefore + 1);
    CHECK (phazite::getClipValues (song, tracks[1]).size() == 2);
    CHECK (phazite::getClips (song, track).size() == 1);
}

TEST_CASE ("While a take is recorded again, its track shows the new one from where it began, and nothing of the one dropped")
{
    EngineStudio studio;
    auto& context = studio.song.context;
    const auto track = studio.song.firstTrack;
    const auto span = phazite::BeatRange (at (0.0), at (4.0));
    studio.song.run (recordKey);
    studio.playback.play (2.0); // the clicks of beats 0 to 3
    REQUIRE (phazite::test::dispatchMessagesUntil ([&] { return phazite::getRecordingLevels (context, track, span, 1)[0] > 0.0f; }));
    studio.song.run ("transport.metronome"); // off: what comes in from now on is silent
    studio.playback.play (0.1);
    studio.song.run (againKey);
    CHECK (phazite::getRecordingLevels (context, track, span, 1)[0] == 0.0f);

    for (const auto& shown : phazite::getRecordingsInProgress (context)) // until it starts, none, or one with nothing in it
        CHECK (shown.range.isEmpty());

    studio.playback.play (1.0);
    const auto shown = phazite::getRecordingsInProgress (context);
    REQUIRE (shown.size() == 1);
    CHECK (shown[0].track == track);
    CHECK (shown[0].range.getStart().inBeats() == doctest::Approx (0.0));
    CHECK (shown[0].range.getEnd().inBeats() == doctest::Approx (2.0).epsilon (0.02));
    CHECK (phazite::getRecordingLevels (context, track, span, 1)[0] == 0.0f);
}

//==============================================================================
// The pre-roll (player/transport/internal/Recording.h: findRecordFrom()): Record plays the song from two bars before, and
// keeps what comes in from where it was asked to begin. At 120 BPM two bars are eight beats, or four seconds.
namespace
{
// On for as long as one of these is there: it is the app's setting, which every test shares.
struct WithPreRoll
{
    explicit WithPreRoll (TestSong& s)
        : song (s)
    {
        song.setSwitch ("transport.preRoll", true);
    }
    ~WithPreRoll() { song.setSwitch ("transport.preRoll", false); }

    TestSong& song;
};

// Plays for so long, a part at a time, each once what came in before it is written: an input's buffer holds 8 seconds (Take.cpp),
// and the engine plays them here in a moment, in which the thread that writes them may have no turn on a busy machine, so that the
// rest would be lost. One track records, one input, 24 bits a frame.
void playInParts (EngineStudio& studio, double seconds)
{
    constexpr auto part = 4.0;

    for (; seconds > part; seconds -= part)
    {
        studio.playback.play (part);
        const auto* recording = phazite::getPlaybackHost (phazite::test::getEngineContext()).getEngine().getRecording();
        const auto files =
            phazite::getRecordingsFolder (*phazite::findSong (studio.song.context)).findChildFiles (juce::File::findFiles, false);
        REQUIRE (recording != nullptr);
        REQUIRE (files.size() == 1);
        REQUIRE (phazite::test::dispatchMessagesUntil ([&] { return files[0].getSize() >= 3 * recording->getLength(); }));
    }

    studio.playback.play (seconds);
}
} // namespace

TEST_CASE ("With a pre-roll the song plays from two bars before where recording is asked for, or from its start, and is kept from there")
{
    // Where recording is asked for; where it begins, for Record Again; where the song plays from; and from where what comes in
    // is kept (none: all of it, of which a punched range takes its part).
    struct Case
    {
        double asked, begins, plays;
        std::optional<double> keeps;
    };

    TestSong s;
    auto& song = *phazite::findSong (s.context);
    auto& audio = phazite::getAudioIO (phazite::test::getEngineContext());
    const auto check = [&] (const std::string& what, const std::vector<Case>& cases)
    {
        CAPTURE (what);

        for (const auto& c : cases)
        {
            CAPTURE (c.asked);

            {
                const WithPreRoll preRoll (s);
                const auto from = phazite::findRecordFrom (song, audio, at (c.asked));
                CHECK (from.begins.inBeats() == doctest::Approx (c.begins));
                CHECK (from.plays.inBeats() == doctest::Approx (c.plays));
                REQUIRE (from.keeps.has_value() == c.keeps.has_value());

                if (c.keeps.has_value())
                    CHECK (from.keeps->inBeats() == doctest::Approx (*c.keeps));
            }

            // Without one, from where it is asked for, and all of it.
            const auto from = phazite::findRecordFrom (song, audio, at (c.asked));
            CHECK (from.begins == at (c.asked));
            CHECK (from.plays == at (c.asked));
            CHECK_FALSE (from.keeps.has_value());
        }
    };

    const std::vector<Case> withoutARange { { 16.0, 16.0, 8.0, 16.0 },
                                            { 17.5, 17.5, 9.5, 17.5 },
                                            { 4.0, 4.0, 0.0, 4.0 },
                                            { 0.0, 0.0, 0.0, 0.0 } };

    if (phazite::isLoopOn (song))
        phazite::toggleLoop (song);

    check ("no loop", withoutARange);
    phazite::loopSong (song);
    check ("the song's own loop, which loops no take", withoutARange);

    // Round a range: from within it, all that is played of it the first time round; from past it, from its start, as Play does.
    phazite::loopBeatRange (song, 16.0, 24.0);
    check ("a looped range", { { 16.0, 16.0, 8.0, 16.0 },
                               { 0.0, 0.0, 0.0, 0.0 },
                               { 12.0, 12.0, 4.0, 12.0 },
                               { 20.0, 20.0, 12.0, 16.0 },
                               { 24.0, 16.0, 8.0, 16.0 },
                               { 30.0, 16.0, 8.0, 16.0 } });
    phazite::loopBeatRange (song, 16.0, 48.0);
    check ("a long one", { { 40.0, 40.0, 32.0, 32.0 } });

    // Punched in, from two bars before the range, or from where it is asked for, if that is earlier.
    phazite::loopBeatRange (song, 16.0, 24.0);
    phazite::setPunchOn (song, true);
    REQUIRE (phazite::isPunching (song));
    check ("a punched range",
           { { 0.0, 0.0, 0.0, {} }, { 8.0, 8.0, 8.0, {} }, { 12.0, 12.0, 8.0, {} }, { 20.0, 20.0, 8.0, {} }, { 40.0, 40.0, 8.0, {} } });
    phazite::loopBeatRange (song, 4.0, 8.0);
    check ("one near the song's start", { { 4.0, 4.0, 0.0, {} } });
    phazite::setPunchOn (song, false);

    // Two bars as the song has them there: 3/4 from bar 3, at beat 8.
    phazite::toggleLoop (song);
    REQUIRE_FALSE (phazite::isLoopOn (song));
    phazite::addTimeSignatureChange (song, at (8.0), { 3, 4 });
    check ("another time signature", { { 14.0, 14.0, 8.0, 14.0 }, { 11.0, 11.0, 4.0, 11.0 }, { 12.0, 12.0, 5.0, 12.0 } });
}

TEST_CASE ("Recording with a pre-roll plays the song into where it was asked for, and its clip begins there, as one Record step")
{
    EngineStudio studio;
    auto& context = studio.song.context;
    auto& song = *phazite::findSong (context);
    const auto track = studio.song.firstTrack;
    const WithPreRoll preRoll (studio.song);
    phazite::movePlayhead (context, at (12.0));
    studio.song.run (recordKey);
    REQUIRE (studio.isRecording());
    studio.playback.play (3.0);
    CHECK (isPlayheadAt (studio.song, 10.0));
    CHECK (phazite::getRecordingsInProgress (context).empty()); // nothing that is kept yet
    studio.playback.play (2.2);
    CHECK (isPlayheadAt (studio.song, 14.4));

    const auto shown = phazite::getRecordingsInProgress (context);
    REQUIRE (shown.size() == 1);
    CHECK (shown[0].track == track);
    CHECK (shown[0].range.getStart().inBeats() == doctest::Approx (12.0));
    CHECK (std::abs (shown[0].range.getEnd().inBeats() - 14.4) < 3.0 * lateBlock);

    // Stopped, the song is back where recording was asked for.
    studio.song.run (recordKey);
    CHECK_FALSE (studio.isRecording());
    CHECK (phazite::getPlayheadBeat (context).inBeats() == doctest::Approx (12.0));
    const auto clips = phazite::getClips (context, track);
    REQUIRE (clips.size() == 1);
    CHECK (clips[0].range.getStart().inBeats() == doctest::Approx (12.0));
    CHECK (clips[0].range.getLength().inBeats() == doctest::Approx (2.4 - lateBlock));
    CHECK (findRecordings (studio.song).size() == 1);
    checkClicks (studio, 7.4, { 12.0, 13.0, 14.0 });

    // Its file holds the pre-roll too: drawn out, the clip plays what was begun before.
    {
        const phazite::UndoStep step (song, "Trim Clip Start");
        phazite::trimClipStart (context, clips[0].id, at (4.0));
    }
    checkClicks (studio, 7.4, { 4.0, 5.0, 6.0, 7.0, 8.0, 9.0, 10.0, 11.0, 12.0, 13.0, 14.0 });
    phazite::undo (song);

    CHECK (context.getSongHistory()->getUndoName() == juce::String ("Record"));
    phazite::undo (song);
    CHECK (phazite::getClips (context, track).empty());
    CHECK_FALSE (context.getSongHistory()->canUndo());
}

TEST_CASE ("Stopped before its pre-roll is over, recording leaves nothing behind")
{
    // At once; in the middle of it; and as it ends, by when no recording is long enough to be kept (0.01 s).
    for (const auto seconds : { 0.0, 2.1, 3.99, 4.0, 4.005 })
    {
        CAPTURE (seconds);
        EngineStudio studio;
        auto& context = studio.song.context;
        const WithPreRoll preRoll (studio.song);
        phazite::movePlayhead (context, at (12.0));
        studio.song.run (recordKey);
        REQUIRE (studio.isRecording());

        if (seconds > 0.0)
            studio.playback.play (seconds);

        studio.song.run (recordKey);
        CHECK_FALSE (studio.isRecording());
        CHECK_FALSE (phazite::isPlaying (context));
        CHECK (phazite::getPlayheadBeat (context).inBeats() == doctest::Approx (12.0));
        CHECK (phazite::getClips (context, studio.song.firstTrack).empty());
        CHECK_FALSE (context.getSongHistory()->canUndo());
        CHECK (findRecordings (studio.song).isEmpty());
        CHECK_FALSE (hasJournal (studio.song));
    }
}

TEST_CASE ("The count-in comes before the pre-roll")
{
    EngineStudio studio;
    auto& context = studio.song.context;
    const juce::ScopeGuard countInOff { [&studio] { studio.song.setSwitch ("transport.countIn", false); } }; // the app's setting
    studio.song.setSwitch ("transport.countIn", true);
    const WithPreRoll preRoll (studio.song);
    phazite::movePlayhead (context, at (12.0));
    studio.song.run (recordKey);
    studio.playback.play (1.9);
    CHECK (phazite::getPlayheadBeat (context).inBeats() == doctest::Approx (4.0)); // counting in, a bar of two seconds
    studio.playback.play (0.1 + 5.2);                                              // to beat 14.4
    studio.song.run (recordKey);

    const auto clips = phazite::getClips (context, studio.song.firstTrack);
    REQUIRE (clips.size() == 1);
    CHECK (clips[0].range.getStart().inBeats() == doctest::Approx (12.0));
    CHECK (clips[0].range.getLength().inBeats() == doctest::Approx (2.4 - lateBlock));
    checkClicks (studio, 7.4, { 12.0, 13.0, 14.0 });
}

TEST_CASE ("Round a looped range, a pre-roll leads into its start and is no part of a take; from within it, all played of it is kept")
{
    EngineStudio studio;
    auto& context = studio.song.context;
    auto& song = *phazite::findSong (context);
    const auto track = studio.song.firstTrack;
    const WithPreRoll preRoll (studio.song);
    const auto record = [&] (double loopStart, double loopEnd, double from, double seconds)
    {
        phazite::loopBeatRange (song, loopStart, loopEnd);
        phazite::movePlayhead (context, at (from));
        studio.song.run (recordKey);
        REQUIRE (studio.isRecording());
        playInParts (studio, seconds);
        studio.song.run (recordKey);
        const auto clips = phazite::getClips (context, track);
        REQUIRE (clips.size() == 1);
        CHECK (clips[0].range.getStart().inBeats() == doctest::Approx (loopStart));
        CHECK (clips[0].range.getEnd().inBeats() == doctest::Approx (loopEnd));
        CHECK (findRecordings (studio.song).size() == 1);
        return clips[0];
    };

    SUBCASE ("From its start: two rounds of it and a half, the last whole one playing")
    {
        const auto clip = record (16.0, 20.0, 16.0, 9.0);
        CHECK (clip.takes == 3);
        CHECK (clip.take == 2);
        checkClicks (studio, 11.0, { 16.0, 17.0, 18.0, 19.0 });
    }

    SUBCASE ("From within it, by less than the pre-roll: the first round whole, as it was played from the range's start")
    {
        const auto clip = record (16.0, 24.0, 20.0, 8.0);
        CHECK (clip.takes == 2);
        CHECK (clip.take == 1);
        checkClicks (studio, 13.0, { 16.0, 17.0, 18.0, 19.0, 20.0, 21.0, 22.0, 23.0 });
    }

    SUBCASE ("From within it, by more: the first round from where the song played")
    {
        const auto clip = record (4.0, 16.0, 14.0, 7.0); // from beat 6, and on to beat 8 the second time
        CHECK (clip.takes == 2);
        CHECK (clip.take == 2);
        checkClicks (studio, 9.0, { 4.0, 5.0, 6.0, 7.0 });
        phazite::setClipTake (context, clip.id, 1);
        checkClicks (studio, 9.0, { 6.0, 7.0, 8.0, 9.0, 10.0, 11.0, 12.0, 13.0, 14.0, 15.0 });
    }
}

TEST_CASE ("Punched in with a pre-roll, the song plays from two bars before the range, wherever Play starts, and goes back there")
{
    for (const auto from : { 8.0, 20.0 })
    {
        CAPTURE (from);
        EngineStudio studio;
        auto& context = studio.song.context;
        const WithPreRoll preRoll (studio.song);
        phazite::loopBeatRange (*phazite::findSong (context), 8.0, 12.0);
        phazite::setPunchOn (context, true);
        phazite::movePlayhead (context, at (from));
        studio.song.run (recordKey);
        studio.playback.play (0.5);
        CHECK (isPlayheadAt (studio.song, 1.0));
        studio.playback.play (6.0); // to beat 13
        studio.song.run (recordKey);
        CHECK (phazite::getPlayheadBeat (context).inBeats() == doctest::Approx (from));

        const auto clips = phazite::getClips (context, studio.song.firstTrack);
        REQUIRE (clips.size() == 1);
        CHECK (clips[0].range.getStart().inBeats() == doctest::Approx (8.0).epsilon (0.01)); // its crossfades round it
        CHECK (clips[0].range.getEnd().inBeats() == doctest::Approx (12.0).epsilon (0.01));
    }
}

TEST_CASE ("Record pressed while the song plays has no pre-roll, and Record Again rolls into where it began")
{
    EngineStudio studio;
    auto& context = studio.song.context;
    const auto track = studio.song.firstTrack;
    const WithPreRoll preRoll (studio.song);
    phazite::movePlayhead (context, at (8.0));
    studio.song.run ("transport.playStop");
    studio.playback.play (0.75); // to beat 9.5
    studio.song.run (recordKey);
    studio.playback.play (1.0);
    CHECK (isPlayheadAt (studio.song, 11.5));
    auto shown = phazite::getRecordingsInProgress (context);
    REQUIRE (shown.size() == 1);
    CHECK (shown[0].range.getStart().inBeats() == doctest::Approx (9.5));

    studio.song.run (againKey);
    studio.playback.play (0.5);
    CHECK (isPlayheadAt (studio.song, 2.5 - fadeOut));
    CHECK (phazite::getRecordingsInProgress (context).empty());
    studio.playback.play (4.7); // to beat 11.9, less the fade
    studio.song.run (recordKey);
    CHECK (phazite::getPlayheadBeat (context).inBeats() == doctest::Approx (8.0));

    const auto clips = phazite::getClips (context, track);
    REQUIRE (clips.size() == 1);
    CHECK (clips[0].range.getStart().inBeats() == doctest::Approx (9.5));
    CHECK (clips[0].range.getLength().inBeats() == doctest::Approx (2.4 - lateBlock - fadeOut));
    checkClicks (studio, 6.4, { 10.0, 11.0 });
}

TEST_CASE ("The playhead moved while recording with a pre-roll: from where it lands all is kept, with no pre-roll of its own")
{
    EngineStudio studio;
    auto& context = studio.song.context;
    const auto track = studio.song.firstTrack;
    const WithPreRoll preRoll (studio.song);
    phazite::movePlayhead (context, at (12.0));
    studio.song.run (recordKey);

    SUBCASE ("In the pre-roll, of which nothing is left")
    {
        studio.playback.play (2.1);
        phazite::movePlayhead (context, at (16.0));
        studio.playback.play (1.2);
        studio.song.run (recordKey);
        const auto clips = phazite::getClips (context, track);
        REQUIRE (clips.size() == 1);
        CHECK (clips[0].range.getStart().inBeats() == doctest::Approx (16.0));
        CHECK (clips[0].range.getLength().inBeats() == doctest::Approx (2.4 - lateBlock - fadeOut));
        CHECK (findRecordings (studio.song).size() == 1);
        CHECK (context.getSongHistory()->getUndoName() == juce::String ("Record"));
        phazite::undo (*phazite::findSong (context));
        CHECK_FALSE (context.getSongHistory()->canUndo()); // no step of the pre-roll's
    }

    SUBCASE ("After it")
    {
        studio.playback.play (5.2); // to beat 14.4
        phazite::movePlayhead (context, at (20.5));
        studio.playback.play (1.2);
        studio.song.run (recordKey);
        const auto clips = phazite::getClips (context, track);
        REQUIRE (clips.size() == 2);
        CHECK (clips[0].range.getStart().inBeats() == doctest::Approx (12.0));
        CHECK (clips[0].range.getLength().inBeats() == doctest::Approx (2.4 - lateBlock));
        CHECK (clips[1].range.getStart().inBeats() == doctest::Approx (20.5));
        CHECK (clips[1].range.getLength().inBeats() == doctest::Approx (2.4 - lateBlock - fadeOut));
        checkClicks (studio, 11.6, { 12.0, 13.0, 14.0, 21.0, 22.0 });
    }
}

TEST_CASE ("Record Again plays the pre-roll again, or none, as the setting is by then")
{
    struct Case
    {
        const char* what;
        bool before;    // the pre-roll, as recording starts
        double seconds; // until it is asked for
        bool after;     // the pre-roll by then
    };

    for (const auto& test : { Case { "in the pre-roll", true, 2.1, true }, Case { "after it", true, 5.1, true },
                              Case { "switched off meanwhile", true, 5.1, false }, Case { "switched on meanwhile", false, 1.1, true } })
    {
        CAPTURE (std::string (test.what));
        EngineStudio studio;
        auto& context = studio.song.context;
        const juce::ScopeGuard preRollOff { [&studio] { studio.song.setSwitch ("transport.preRoll", false); } }; // the app's setting
        studio.song.setSwitch ("transport.preRoll", test.before);
        phazite::movePlayhead (context, at (12.0));
        studio.song.run (recordKey);
        studio.playback.play (test.seconds);
        studio.song.setSwitch ("transport.preRoll", test.after);
        studio.song.run (againKey);
        CHECK (studio.isRecording());
        studio.playback.play (0.5);
        const auto plays = test.after ? 4.0 : 12.0;
        CHECK (isPlayheadAt (studio.song, plays + 1.0 - fadeOut));
        studio.playback.play ((14.4 - plays - 1.0) / 2.0); // to beat 14.4, less the fade
        studio.song.run (recordKey);

        const auto clips = phazite::getClips (context, studio.song.firstTrack);
        REQUIRE (clips.size() == 1);
        CHECK (clips[0].range.getStart().inBeats() == doctest::Approx (12.0));
        CHECK (clips[0].range.getLength().inBeats() == doctest::Approx (2.4 - lateBlock - fadeOut));
        CHECK (findRecordings (studio.song).size() == 1);
        checkClicks (studio, 7.4, { 12.0, 13.0, 14.0 });
    }
}

TEST_CASE ("Sound that a stalled drive loses of the pre-roll alone is no part of the recording, and none is said to be lost")
{
    EngineStudio studio;
    auto& context = studio.song.context;
    const auto track = studio.song.firstTrack;
    studio.song.setTempo (30.0); // the pre-roll lasts 16 seconds, longer than the inputs' buffers hold (8)
    const WithPreRoll preRoll (studio.song);
    juce::StringArray problems;
    phazite::setProblemReporter (context, [&problems] (const juce::String& title, const juce::String& message)
                                 { problems.add (title + ": " + message); });
    phazite::movePlayhead (context, at (8.0));
    studio.song.run (recordKey);
    problems.clear(); // that the drive of the machine that runs the tests has little room, say
    auto* take = phazite::getSession (context)->getTake();
    REQUIRE (take != nullptr);
    take->holdWriting (true);
    studio.playback.play (10.0); // the last two seconds of it lost
    take->holdWriting (false);
    const auto written = phazite::BeatRange (at (3.0), at (3.25)); // what waited, its click at 6 seconds
    REQUIRE (phazite::test::dispatchMessagesUntil ([&] { return phazite::getRecordingLevels (context, track, written, 1)[0] > 0.0f; }));
    playInParts (studio, 9.0); // to beat 9.5
    studio.song.run (recordKey);

    CHECK (problems == juce::StringArray());
    const auto clips = phazite::getClips (context, track);
    REQUIRE (clips.size() == 1);
    CHECK (clips[0].range.getStart().inBeats() == doctest::Approx (8.0));
    checkClicks (studio, 19.0, { 32.0, 36.0 }); // beats 8 and 9: at 16 and 18 seconds
}

TEST_CASE ("A write that fails before there is any sound to keep stops recording and says so, and leaves nothing behind")
{
    // In the pre-roll; and without one, on a drive full from the start, where it was said that what came in was kept.
    for (const auto hasPreRoll : { true, false })
    {
        CAPTURE (hasPreRoll);
        EngineStudio studio;
        auto& context = studio.song.context;
        const juce::ScopeGuard preRollOff { [&studio] { studio.song.setSwitch ("transport.preRoll", false); } }; // the app's setting
        studio.song.setSwitch ("transport.preRoll", hasPreRoll);
        juce::StringArray problems;
        phazite::setProblemReporter (context, [&problems] (const juce::String& title, const juce::String& message)
                                     { problems.add (title + ": " + message); });
        phazite::movePlayhead (context, at (12.0));
        studio.song.run (recordKey);
        REQUIRE (studio.isRecording());
        problems.clear(); // as above
        phazite::getSession (context)->getTake()->fillDrive();
        studio.playback.play (0.5);
        REQUIRE (phazite::test::dispatchMessagesUntil ([&studio] { return ! studio.isRecording(); }));

        REQUIRE (problems.size() == 1);
        INFO (problems[0]);
        CHECK (problems[0].startsWith ("Recording stopped: Phazite couldn't write the recording to the drive"));
        CHECK (problems[0].contains ("before there was any sound to keep"));
        CHECK_FALSE (phazite::isPlaying (context));
        CHECK (phazite::getClips (context, studio.song.firstTrack).empty());
        CHECK_FALSE (context.getSongHistory()->canUndo());
        CHECK (findRecordings (studio.song).isEmpty());
        CHECK_FALSE (hasJournal (studio.song));
    }
}

TEST_CASE ("A write that fails once the pre-roll is over keeps what was recorded by then, and says so")
{
    EngineStudio studio;
    auto& context = studio.song.context;
    const auto track = studio.song.firstTrack;
    const WithPreRoll preRoll (studio.song);
    juce::StringArray problems;
    phazite::setProblemReporter (context, [&problems] (const juce::String& title, const juce::String& message)
                                 { problems.add (title + ": " + message); });
    phazite::movePlayhead (context, at (12.0));
    studio.song.run (recordKey);
    problems.clear();           // as above
    studio.playback.play (5.0); // to beat 14
    const auto written = phazite::BeatRange (at (13.0), at (13.25));
    REQUIRE (phazite::test::dispatchMessagesUntil ([&] { return phazite::getRecordingLevels (context, track, written, 1)[0] > 0.0f; }));
    phazite::getSession (context)->getTake()->fillDrive();
    studio.playback.play (1.0);
    REQUIRE (phazite::test::dispatchMessagesUntil ([&studio] { return ! studio.isRecording(); }));

    REQUIRE (problems.size() == 1);
    INFO (problems[0]);
    CHECK (problems[0].contains ("kept what it wrote"));
    const auto clips = phazite::getClips (context, track);
    REQUIRE (clips.size() == 1);
    CHECK (clips[0].range.getStart().inBeats() == doctest::Approx (12.0));
    CHECK (clips[0].range.getEnd().inBeats() > 13.0);
    CHECK (context.getSongHistory()->getUndoName() == juce::String ("Record"));
}

TEST_CASE ("The pre-roll is the app's setting, which its command switches, and is saved with the audio device's")
{
    TestSong s;
    auto& audio = phazite::getAudioIO (phazite::test::getEngineContext());
    REQUIRE_FALSE (phazite::isPreRollOn (audio));
    CHECK_FALSE (audio.getSaved().preRoll);

    {
        const WithPreRoll preRoll (s);
        CHECK (phazite::isPreRollOn (audio));
        CHECK (audio.getSaved().preRoll);
        CHECK (s.commands.find ("transport.preRoll")->isTicked());
    }

    CHECK_FALSE (phazite::isPreRollOn (audio));
    CHECK_FALSE (s.context.getSongHistory()->canUndo()); // no undo step

    // What saves it and what shows it (the settings) hear of each change, once.
    struct Counter final : juce::ChangeListener
    {
        void changeListenerCallback (juce::ChangeBroadcaster*) override { ++count; }
        int count = 0;
    } counter;

    phazite::test::dispatchPendingMessages();
    audio.addChangeListener (&counter);
    const juce::ScopeGuard unheard { [&] { audio.removeChangeListener (&counter); } };

    for (const auto on : { true, true, false })
    {
        phazite::setPreRollOn (audio, on);
        phazite::test::dispatchPendingMessages();
    }

    CHECK (counter.count == 2); // not where nothing changed

    // And it opens with the audio device as it was saved.
    for (const auto wasOn : { true, false })
    {
        CAPTURE (wasOn);
        phazite::AudioIO own;
        own.setMidiDevicesForTests (juce::Array<juce::MidiDeviceInfo>()); // none of the computer's
        own.getDevices().addAudioDeviceType (std::make_unique<phazite::test::TestAudioDeviceType>());
        phazite::AudioIO::Saved saved;
        saved.preRoll = wasOn;
        own.open (saved);
        CHECK (own.isPreRollOn() == wasOn);
    }
}
