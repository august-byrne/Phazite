// SPDX-License-Identifier: AGPL-3.0-or-later
// The song's tempo and time signature (src/model/transport/internal/Tempo.h), and what a change of tempo stretches:
// samples that follow it, which Phazite renders (roadmap step 2.18), and patterns unless they keep their speed.
#include "EnginePlayback.h"
#include "SongCheck.h"
#include "TestClips.h"
#include "TestEngine.h"
#include "TestHelpers.h"
#include "TestSong.h"
#include "TestSongTrees.h"
#include "UiTestHelpers.h"
#include "UndoCheck.h"
#include "devices/synth/Synth.h"
#include "model/arrangement/AudioClipModel.h"
#include "model/arrangement/PlaylistModel.h"
#include "model/arrangement/TimelineModel.h"
#include "model/arrangement/internal/AudioClips.h"
#include "model/arrangement/internal/ClipRenders.h"
#include "model/arrangement/internal/Clipboard.h"
#include "model/arrangement/internal/Clips.h"
#include "model/arrangement/internal/Import.h"
#include "model/arrangement/internal/Tracks.h"
#include "model/automation/internal/Automation.h"
#include "model/base/internal/Schema.h"
#include "model/commands/internal/Undo.h"
#include "model/engine/AudioFiles.h"
#include "model/mixer/MixerModel.h"
#include "model/notes/NotesModel.h"
#include "model/project/internal/Project.h"
#include "model/project/internal/ProjectContext.h"
#include "model/transport/SongTempoMap.h"
#include "model/transport/TempoModel.h"
#include "model/transport/TransportModel.h"
#include "model/transport/internal/LiveTrack.h"
#include "model/transport/internal/Playhead.h"
#include "model/transport/internal/Tempo.h"
#include "player/engine/Preview.h"
#include "player/engine/internal/AudioIO.h"
#include "player/engine/internal/EngineContext.h"
#include "player/engine/internal/LiveInput.h"
#include "player/engine/internal/Preview.h"
#include "player/playback/internal/PlaybackHost.h"
#include "player/playback/internal/PlaybackSession.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <functional>
#include <initializer_list>
#include <set>
#include <utility>
#include <vector>

namespace
{
using phazite::test::writeClicks;

// The loudest millisecond (RMS) of a channel between two samples, and where it starts.
std::pair<double, int> findLoudestMillisecond (const float* samples, int from, int to)
{
    constexpr int ms = 44;
    auto loudest = std::pair<double, int> { 0.0, from };

    for (int i = std::max (0, from); i + ms <= to; ++i)
    {
        double sum = 0.0;

        for (int j = 0; j < ms; ++j)
            sum += (double) samples[i + j] * samples[i + j];

        if (const auto level = std::sqrt (sum / ms); level > loudest.first)
            loudest = { level, i };
    }

    return loudest;
}

// A folder for a case's loop, of a name no other case uses: what Phazite knows of a file's identity is kept by its path for
// the whole run (model/engine/AudioFiles.h), trusted for a second, and a temporary folder's name comes again.
juce::File ownFolder (const juce::File& in, const juce::String& name)
{
    return in.getChildFile (name + " " + juce::Uuid().toString());
}

// What an audio clip plays, its file or Phazite's render of it; and how long it lasts, in the song's seconds.
juce::File playedFileOf (const phazite::Song& song, phazite::ClipID clip)
{
    return phazite::getPlayedFile (song, clip);
}

double playedSecondsOf (const phazite::Song& song, phazite::ClipID clip)
{
    const auto position = phazite::getPlayedPosition (song, clip);
    return position.end - position.start;
}

// A loop of drum hits, one a beat, each noise falling away over 30 ms, its tempo in its name: what Rubber Band keeps on its
// beat when it stretches it to twice as long, where it puts writeClicks()'s 2 ms clicks up to 8 ms early, at one tempo as
// along tempo changes.
juce::File writeHits (const juce::File& folder, int beats, double bpm)
{
    constexpr double sampleRate = 44100.0;
    const auto beatSamples = (int) std::lround (60.0 / bpm * sampleRate);
    juce::AudioBuffer<float> audio (1, beats * beatSamples);
    audio.clear();
    juce::Random random (5);

    for (int beat = 0; beat < beats; ++beat)
        for (int i = 0; i < std::min (beatSamples, (int) (0.24 * sampleRate)); ++i)
            audio.setSample (0, beat * beatSamples + i,
                             0.5f * std::exp ((float) -i / (float) (0.03 * sampleRate)) * (random.nextFloat() * 2.0f - 1.0f));

    const auto file = folder.getChildFile ("Hits " + juce::String (bpm, 0) + " BPM.wav");
    folder.createDirectory();
    std::unique_ptr<juce::OutputStream> stream = std::make_unique<juce::FileOutputStream> (file);
    auto writer = juce::WavAudioFormat().createWriterFor (
        stream, juce::AudioFormatWriterOptions {}.withSampleRate (sampleRate).withNumChannels (1).withBitsPerSample (24));
    REQUIRE (writer != nullptr);
    writer->writeFromAudioSampleBuffer (audio, 0, audio.getNumSamples());
    return file;
}
} // namespace

TEST_CASE ("The tempo changes as one undo step, within the song's limits, and clips stay on their beats")
{
    const auto songPtr = phazite::createSong();
    auto& song = *songPtr;
    const auto track = phazite::getTrackIDs (song)[0];
    const auto clip = phazite::insertMidiClip (song, track, { phazite::test::at (8.0), phazite::test::at (12.0) }, nullptr);
    REQUIRE (clip.isValid());
    song.getHistory().clear();
    CHECK (phazite::getTempo (song) == doctest::Approx (120.0));

    phazite::setTempo (song, 90.004);
    CHECK (phazite::getTempo (song) == doctest::Approx (90.0));
    CHECK (song.getHistory().getUndoName() == juce::String ("Change Tempo"));
    CHECK (phazite::getClipRange (song, clip).getStart().inBeats() == doctest::Approx (8.0));
    CHECK (phazite::toSeconds (song, phazite::getClipRange (song, clip).getStart()) == doctest::Approx (8.0 * 60.0 / 90.0));

    phazite::setTempo (song, 1000.0);
    CHECK (phazite::getTempo (song) == doctest::Approx (phazite::maxTempo));
    phazite::setTempo (song, 1.0);
    CHECK (phazite::getTempo (song) == doctest::Approx (phazite::minTempo));

    phazite::undo (song);
    phazite::undo (song);
    CHECK (phazite::getTempo (song) == doctest::Approx (90.0));

    // The same tempo again changes nothing.
    song.getHistory().clear();
    phazite::setTempo (song, 90.0);
    CHECK_FALSE (song.getHistory().canUndo());
}

TEST_CASE ("The time signature changes as one undo step, to one Phazite takes")
{
    const auto songPtr = phazite::createSong();
    auto& song = *songPtr;
    song.getHistory().clear();
    CHECK (phazite::getTimeSignature (song) == phazite::TimeSignature { 4, 4 });

    phazite::setTimeSignature (song, { 6, 8 });
    CHECK (phazite::getTimeSignature (song) == phazite::TimeSignature { 6, 8 });
    CHECK (song.getHistory().getUndoName() == juce::String ("Change Time Signature"));

    // Not 0 beats, nor a beat of a third of a note.
    for (const auto invalid : { phazite::TimeSignature { 0, 4 }, phazite::TimeSignature { 4, 3 }, phazite::TimeSignature { 33, 4 } })
    {
        CHECK_FALSE (phazite::isValid (invalid));
        phazite::setTimeSignature (song, invalid);
        CHECK (phazite::getTimeSignature (song) == phazite::TimeSignature { 6, 8 });
    }

    phazite::undo (song);
    CHECK (phazite::getTimeSignature (song) == phazite::TimeSignature { 4, 4 });
}

TEST_CASE ("Every project's song has a tempo map, whose tempo and time signature undo and redo put back")
{
    phazite::test::TestSong song;
    auto& state = *phazite::findSong (song.context);

    // Every project has one, at 120 BPM in 4/4 from the song's start, which the song holds whole.
    const auto wholeMap = [&state] { return phazite::test::copyWholeSong (state).getChildWithName (phazite::schema::TEMPOMAP); };
    REQUIRE (wholeMap().isValid());
    CHECK ((double) wholeMap().getChildWithName (phazite::schema::TEMPO)[phazite::schema::bpm] == doctest::Approx (120.0));
    CHECK ((int) wholeMap().getChildWithName (phazite::schema::TIMESIGNATURE)[phazite::schema::numerator] == 4);

    // A change goes into the map; an undo puts it back, and a redo makes it again.
    phazite::setTempo (state, 96.5);
    phazite::setTimeSignature (state, { 7, 8 });
    CHECK ((double) wholeMap().getChildWithName (phazite::schema::TEMPO)[phazite::schema::bpm] == doctest::Approx (96.5));
    CHECK ((int) wholeMap().getChildWithName (phazite::schema::TIMESIGNATURE)[phazite::schema::numerator] == 7);
    CHECK (phazite::getTempoChanges (state).front().bpm == doctest::Approx (96.5));
    CHECK (phazite::getTimeSignature (state) == phazite::TimeSignature { 7, 8 });

    phazite::undo (state);
    CHECK (phazite::getTimeSignature (state) == phazite::TimeSignature { 4, 4 });
    phazite::undo (state);
    CHECK (phazite::getTempo (state) == doctest::Approx (120.0));
    phazite::redo (state);
    CHECK (phazite::getTempo (state) == doctest::Approx (96.5));
}

TEST_CASE ("A tempo change stretches the samples that follow it, which Phazite renders, and leaves the others at their speed")
{
    phazite::test::TemporaryFolder temp;
    const auto songPtr = phazite::createSong();
    auto& song = *songPtr;
    const auto track = phazite::getTrackIDs (song)[0];

    // A loop that knows its tempo follows the song's; a sound that doesn't plays at its own speed.
    const auto loop = phazite::importFile (song, track, writeClicks (temp.folder, 8, 120.0), phazite::BeatPosition());
    const auto sound = phazite::importFile (song, track, phazite::test::writeSound (temp.folder.getChildFile ("One-second hit.wav"), 1.0),
                                            phazite::test::at (10.0));
    REQUIRE (isAudioClip (song, loop));
    REQUIRE (isAudioClip (song, sound));
    CHECK (phazite::getClipTempo (song, loop) == doctest::Approx (120.0));
    CHECK_FALSE (phazite::isRendered (song, loop)); // at its own tempo it plays its file
    CHECK (phazite::getClipTempo (song, sound) == doctest::Approx (0.0));
    song.getHistory().clear();

    phazite::setTempo (song, 100.0);
    CHECK (song.getHistory().getUndoName() == juce::String ("Change Tempo"));

    // The loop keeps its beats: eight of them, stretched from its file's four seconds, played from a render.
    CHECK (phazite::getClipRange (song, loop).getStart().inBeats() == doctest::Approx (0.0));
    CHECK (phazite::getClipRange (song, loop).getLength().inBeats() == doctest::Approx (8.0));
    CHECK (phazite::getClipStretch (song, loop).timeRatio == doctest::Approx (1.2));
    REQUIRE (phazite::isRendered (song, loop));
    CHECK (phazite::getClipFile (song, loop).getFileName() == juce::String ("Clicks 120 BPM.wav"));
    const auto render = playedFileOf (song, loop);
    CHECK (render.getFileName().startsWith (phazite::renderFilePrefix));
    CHECK_FALSE (phazite::getAudioFileInfo (render).isValid()); // until it is rendered: silent

    // The sound starts on its beat, at its own speed.
    CHECK (phazite::getClipRange (song, sound).getStart().inBeats() == doctest::Approx (10.0));
    CHECK (playedSecondsOf (song, sound) == doctest::Approx (1.0));
    CHECK_FALSE (phazite::isRendered (song, sound));

    REQUIRE (phazite::renderMissingClipAudio (song));
    CHECK (phazite::getAudioFileInfo (playedFileOf (song, loop)).isValid());
    CHECK (phazite::getAudioFileInfo (playedFileOf (song, loop)).getSeconds() == doctest::Approx (4.8).epsilon (0.001));

    // Undone, it plays its file again; redone, its render, at once.
    phazite::undo (song);
    CHECK (phazite::getTempo (song) == doctest::Approx (120.0));
    CHECK_FALSE (phazite::isRendered (song, loop));
    CHECK (playedSecondsOf (song, loop) == doctest::Approx (4.0));
    phazite::redo (song);
    CHECK (playedFileOf (song, loop) == render);
    CHECK (phazite::getAudioFileInfo (playedFileOf (song, loop)).isValid());

    // A render no clip plays goes when the cache is purged.
    phazite::undo (song);
    phazite::purgeClipRenders (song);
    CHECK_FALSE (render.existsAsFile());
}

TEST_CASE ("A project's renders are made in the background, and one that no clip needs any more stops and leaves nothing")
{
    phazite::test::TemporaryFolder temp;
    const auto songPtr = phazite::createSong();
    auto& song = *songPtr;
    const auto track = phazite::getTrackIDs (song)[0];

    // A loop rendered in no time, and one so long that its render is still going when the tempo changes back (a tempo in
    // a file's name counts for files of up to a minute: model/engine/AudioFiles.h).
    const auto shortLoop =
        phazite::importFile (song, track, writeClicks (temp.folder.getChildFile ("Short"), 4, 120.0), phazite::BeatPosition());
    const auto longLoop =
        phazite::importFile (song, track, writeClicks (temp.folder.getChildFile ("Long"), 112, 120.0), phazite::test::at (8.0));
    REQUIRE (isAudioClip (song, shortLoop));
    REQUIRE (isAudioClip (song, longLoop));
    phazite::ClipRenders renders (song);
    CHECK_FALSE (renders.isRendering());

    // A short while after the tempo last changed, both renders begin, each written beside where it goes until it is
    // whole; once the short one is made, its clip plays it.
    phazite::setTempo (song, 100.0);
    const auto longRender = playedFileOf (song, longLoop);
    REQUIRE (phazite::isRendered (song, longLoop));
    const auto isWritingLongRender = [&longRender]
    {
        return ! longRender.getParentDirectory()
                     .findChildFiles (juce::File::findFiles, false, longRender.getFileNameWithoutExtension() + "_*.part")
                     .isEmpty();
    };
    CHECK (renders.isRendering());
    CHECK (renders.getProgress().renders == 0); // not before the tempo has stayed put a moment
    REQUIRE (phazite::test::dispatchMessagesUntil ([&renders] { return renders.getProgress().renders > 0; }));
    CHECK (renders.getProgress().done < 1.0);

    // Made, and played: no longer among the renders being made, which the message thread hands to what plays them.
    const auto shortRender = playedFileOf (song, shortLoop);
    REQUIRE (phazite::test::dispatchMessagesUntil (
        [&renders, &shortRender]
        { return phazite::getAudioFileInfo (shortRender).isValid() && ! renders.getProgressOf (shortRender).has_value(); }));
    REQUIRE (phazite::test::dispatchMessagesUntil (isWritingLongRender)); // begun by now or soon, however busy the machine

    // The short one counts as made, the long one as far as it has come.
    const auto halfway = renders.getProgress();
    CHECK (halfway.renders == 1);
    CHECK (halfway.done > 0.0);
    CHECK (halfway.done < 1.0);

    // Back at their own tempo the loops play their files, and the long render stops, leaving nothing, and no progress.
    phazite::setTempo (song, 120.0);
    CHECK_FALSE (renders.isRendering());
    CHECK (phazite::test::dispatchMessagesUntil ([&renders] { return renders.getProgress().renders == 0; }));
    CHECK (phazite::test::dispatchMessagesUntil ([&isWritingLongRender] { return ! isWritingLongRender(); }));
    CHECK_FALSE (longRender.existsAsFile());
    phazite::purgeClipRenders (song); // the short one's, which no clip plays now
}

TEST_CASE ("Deleting a tempo change starts the renders it makes needed: a loop at the deleted tempo plays at the song's")
{
    // A loop at 140 BPM where the song changes to 140: the change deleted, the song is at 120 there, and the loop needs a
    // render, which nothing started (renders heard changes and additions, not what was taken away), so it stayed silent.
    phazite::test::TemporaryFolder temp;
    const auto songPtr = phazite::createSong();
    auto& song = *songPtr;
    const auto track = phazite::getTrackIDs (song)[0];
    phazite::ClipRenders renders (song);
    {
        const phazite::UndoStep step (song, "Add Tempo Change");
        phazite::addTempoChange (song, phazite::test::at (8.0), 140.0);
    }

    const auto loop = phazite::importFile (song, track, writeClicks (temp.folder.getChildFile ("Loop"), 4, 140.0), phazite::test::at (8.0));
    REQUIRE (isAudioClip (song, loop));
    REQUIRE (phazite::test::dispatchMessagesUntil ([&renders] { return ! renders.isRendering(); }));

    phazite::deleteTempoChange (song, 1);
    REQUIRE (phazite::getTempoChanges (song).size() == 1);
    REQUIRE (phazite::isRendered (song, loop));
    const auto render = playedFileOf (song, loop);
    CHECK (phazite::test::dispatchMessagesUntil ([&render] { return phazite::getAudioFileInfo (render).isValid(); }));
    phazite::purgeClipRenders (song);
}

TEST_CASE ("A project's renders know which are made without asking the disk as the clips change; one deleted behind them is made "
           "again once an ask of the disk finds it gone")
{
    // They asked the disk on the message thread whether each render needed was there, at every look after a change.
    phazite::test::TemporaryFolder temp;
    const auto songPtr = phazite::createSong();
    auto& song = *songPtr;
    const auto track = phazite::getTrackIDs (song)[0];
    const auto loop = phazite::importFile (song, track, writeClicks (ownFolder (temp.folder, "Loop"), 4, 120.0), phazite::BeatPosition());
    REQUIRE (isAudioClip (song, loop));
    phazite::ClipRenders renders (song);

    phazite::setTempo (song, 100.0);
    const auto render = playedFileOf (song, loop);
    REQUIRE (phazite::isRendered (song, loop));
    REQUIRE (phazite::test::dispatchMessagesUntil ([&renders] { return ! renders.isRendering(); }));
    REQUIRE (render.existsAsFile());
    phazite::askFileIdentity (render); // as what plays asks about the renders it plays
    const auto started = renders.getRendersStarted();

    // Deleted behind their back: the clips changing again, and their look at once, ask the disk nothing, so nothing starts and
    // nothing waits.
    REQUIRE (render.deleteFile());

    {
        const phazite::UndoStep step (song, "Change Clip Gain");
        phazite::setClipGain (song, loop, -3.0f);
    }

    renders.checkFailedAgain(); // what its timer does: the renders found again
    CHECK (renders.getRendersStarted() == started);
    CHECK_FALSE (renders.isRendering());

    // Once an ask of the disk finds it gone (what plays asks at its next plan), it is made again.
    phazite::askFileIdentity (render);
    CHECK (phazite::test::dispatchMessagesUntil ([&render] { return phazite::getAudioFileInfo (render).isValid(); }));
    CHECK (renders.getRendersStarted() == started + 1);
    phazite::purgeClipRenders (song);
}

TEST_CASE ("A render the renders knew there, deleted while no clip needed it, is made again once a clip needs it and an ask finds it "
           "gone")
{
    // Known there by the look as the project opened, it was taken for there for good: an ask that found it gone told no one, as
    // its identity had never been asked, and the clip that needed it again stayed silent.
    phazite::test::TemporaryFolder temp;
    const auto songPtr = phazite::createSong();
    auto& song = *songPtr;
    const auto track = phazite::getTrackIDs (song)[0];
    const auto loop = phazite::importFile (song, track, writeClicks (ownFolder (temp.folder, "Loop"), 4, 120.0), phazite::BeatPosition());
    REQUIRE (isAudioClip (song, loop));
    phazite::setTempo (song, 100.0);
    REQUIRE (phazite::renderMissingClipAudio (song)); // left in the cache, as by a crash (its source asked about now)
    const auto render = playedFileOf (song, loop);
    REQUIRE (render.existsAsFile());
    song.getHistory().clear();

    phazite::ClipRenders renders (song);
    REQUIRE (phazite::test::dispatchMessagesUntil ([&renders] { return ! renders.isRendering(); })); // the look found it
    CHECK (renders.getRendersStarted() == 0);

    // No clip needs it, and it goes; an Undo needs it again, and what plays asks about it once.
    phazite::setTempo (song, 120.0);
    REQUIRE_FALSE (phazite::isRendered (song, loop));
    REQUIRE (render.deleteFile());
    phazite::undo (song);
    REQUIRE (playedFileOf (song, loop) == render);
    phazite::askFileIdentity (render);

    CHECK (renders.isRendering());
    renders.checkFailedAgain(); // the renders found again, as after a change
    CHECK (renders.getRendersStarted() == 1);
    CHECK (phazite::test::dispatchMessagesUntil ([&render] { return phazite::getAudioFileInfo (render).isValid(); }));
    phazite::purgeClipRenders (song);
}

TEST_CASE ("A render the look found, deleted and then found gone by an ask after the renders were last found, is made again")
{
    // As a track frozen as the project opened, then unfrozen: no plan had asked about its clip's render, so the ask that found
    // it gone, after the renders were found again, told no one, and the clip was silent until the next change.
    phazite::test::TemporaryFolder temp;
    const auto songPtr = phazite::createSong();
    auto& song = *songPtr;
    const auto track = phazite::getTrackIDs (song)[0];
    const auto loop = phazite::importFile (song, track, writeClicks (ownFolder (temp.folder, "Loop"), 4, 120.0), phazite::BeatPosition());
    REQUIRE (isAudioClip (song, loop));
    phazite::setTempo (song, 100.0);
    REQUIRE (phazite::renderMissingClipAudio (song));
    const auto render = playedFileOf (song, loop);
    REQUIRE (render.existsAsFile());

    phazite::ClipRenders renders (song);
    REQUIRE (phazite::test::dispatchMessagesUntil ([&renders] { return ! renders.isRendering(); })); // the look found it

    // Gone, the renders found again before anything asks about it: it counts as there still.
    REQUIRE (render.deleteFile());
    renders.checkFailedAgain();
    CHECK (renders.getRendersStarted() == 0);

    // What plays asks about it now: it is made again, with nothing else changed.
    phazite::askFileIdentity (render);
    CHECK (phazite::test::dispatchMessagesUntil ([&render] { return phazite::getAudioFileInfo (render).isValid(); }));
    CHECK (renders.getRendersStarted() == 1);
    phazite::purgeClipRenders (song);
}

TEST_CASE ("The renders' progress shows what is made of all of them, never falls, and comes to its end")
{
    // A render's length counts once its job has read it; with two threads, a third waits with none. Left out of the whole,
    // the share ran ahead (two renders of three half made showed half); counted in it only as its length came in, the share
    // fell. Three renders of one length: the share shown is at most what is made of the three, as each says how far it has
    // come (read after it), and never less than it showed before.
    phazite::test::TemporaryFolder temp;
    const auto songPtr = phazite::createSong();
    auto& song = *songPtr;
    const auto track = phazite::getTrackIDs (song)[0];
    std::vector<phazite::ClipID> loops;

    for (const auto& [fileName, startBeat] : { std::pair { "One", 0.0 }, std::pair { "Two", 16.0 }, std::pair { "Three", 32.0 } })
    {
        loops.push_back (
            phazite::importFile (song, track, writeClicks (ownFolder (temp.folder, fileName), 16, 120.0), phazite::test::at (startBeat)));
        REQUIRE (isAudioClip (song, loops.back()));
    }

    // Each job held at the stretcher's first ask until the test lets them go.
    std::atomic<bool> held { true };
    std::atomic<int> waiting { 0 };
    phazite::setClipRenderStopSeam (
        [&held, &waiting] (const std::function<bool()>& shouldStop)
        {
            ++waiting;

            while (held.load() && ! shouldStop())
                juce::Thread::sleep (1);

            --waiting;
        });
    const juce::ScopeGuard noSeam { [] { phazite::setClipRenderStopSeam ({}); } };

    {
        phazite::ClipRenders renders (song);
        phazite::setTempo (song, 100.0);
        std::vector<juce::File> files;

        for (const auto loop : loops)
            files.push_back (playedFileOf (song, loop));

        REQUIRE (std::set<juce::File> (files.begin(), files.end()).size() == 3);
        REQUIRE (phazite::test::dispatchMessagesUntil ([&waiting] { return waiting.load() == 2; }));
        REQUIRE (renders.getProgress().renders == 3);

        // What is made of the three, each as far as it says it has come (one made says nothing), read after the share shown.
        const auto made = [&renders, &files]
        {
            auto sum = 0.0;

            for (const auto& file : files)
                sum += renders.getProgressOf (file).value_or (1.0);

            return sum / (double) files.size();
        };

        std::vector<double> shown, madeThen;
        const auto read = [&]
        {
            const auto progress = renders.getProgress();

            if (progress.renders > 0)
            {
                shown.push_back (progress.done);
                madeThen.push_back (made());
            }

            return progress.renders == 0;
        };

        read();
        held = false;
        REQUIRE (phazite::test::dispatchMessagesUntil (read));
        REQUIRE (shown.size() > 2);

        for (size_t i = 0; i < shown.size(); ++i)
        {
            CAPTURE (i);
            CHECK (shown[i] <= madeThen[i] + 0.02);

            if (i > 0)
                CHECK (shown[i] >= shown[i - 1]);
        }

        CHECK (shown.back() > 0.6); // the last of the three rendering alone, two made
        CHECK_FALSE (renders.isRendering());
    }

    phazite::purgeClipRenders (song);
}

TEST_CASE ("A project's renders made before it opened are found by one look at its cache folder, and none is made again")
{
    phazite::test::TemporaryFolder temp;
    const auto songPtr = phazite::createSong();
    auto& song = *songPtr;
    const auto track = phazite::getTrackIDs (song)[0];
    const auto loop = phazite::importFile (song, track, writeClicks (ownFolder (temp.folder, "Loop"), 4, 120.0), phazite::BeatPosition());
    REQUIRE (isAudioClip (song, loop));
    phazite::setTempo (song, 100.0);
    REQUIRE (phazite::renderMissingClipAudio (song)); // as the project was last open

    // What the folder holds is known once the look ends: until then nothing starts, and the clip counts as waiting.
    phazite::ClipRenders renders (song);
    CHECK (renders.isRendering());
    REQUIRE (phazite::test::dispatchMessagesUntil ([&renders] { return ! renders.isRendering(); }));
    renders.checkFailedAgain();
    CHECK (renders.getRendersStarted() == 0);
    phazite::purgeClipRenders (song);
}

TEST_CASE ("A clip whose render failed is marked at once as it is duplicated or pasted, and loses its mark at once as it needs "
           "another render")
{
    // The marks followed a clip added or changed only as the renders were found again, a while after the clips' last change
    // (through a whole drag): no timer runs here, nor any message, between an edit and the look at its marks.
    phazite::test::TestSong s;
    phazite::test::TemporaryFolder temp;
    auto& song = *phazite::findSong (s.context);
    const auto cache = temp.folder.getChildFile ("Cache");
    REQUIRE (cache.replaceWithText ("not a folder")); // where the renders go, a file: each fails
    song.setCacheFolder (cache);

    const auto loop =
        phazite::importFile (song, s.firstTrack, writeClicks (ownFolder (temp.folder, "Loop"), 4, 120.0), phazite::BeatPosition());
    REQUIRE (isAudioClip (song, loop));
    phazite::setTempo (song, 100.0);
    REQUIRE (phazite::isRendered (song, loop));
    REQUIRE (phazite::test::dispatchMessagesUntil ([&s, loop]
                                                   { return phazite::getClipsWhoseRenderFailed (s.context) == std::vector { loop }; }));

    const auto isMarked = [&s] (phazite::ClipID clip)
    {
        const auto marked = phazite::getClipsWhoseRenderFailed (s.context);
        return std::find (marked.begin(), marked.end(), clip) != marked.end();
    };

    // Duplicated: the copy plays the same render, which failed.
    std::vector<phazite::ClipID> copies;
    {
        const phazite::UndoStep step (song, "Duplicate");
        copies = phazite::duplicateClips (song, { loop }, false, nullptr);
    }
    REQUIRE (copies.size() == 1);
    REQUIRE (playedFileOf (song, copies[0]) == playedFileOf (song, loop));
    CHECK (isMarked (copies[0]));

    // Pasted: the same.
    const auto clipsBefore = phazite::getAudioClips (song);
    s.select (loop);
    phazite::Clipboard clipboard;
    phazite::copySelection (clipboard, phazite::getSelection (s.context), phazite::getRangeSelection (s.context));
    REQUIRE (clipboard.kind == phazite::Clipboard::Kind::clips);
    phazite::movePlayhead (song, phazite::test::at (32.0));
    {
        const phazite::UndoStep step (song, phazite::describePaste (clipboard));
        phazite::paste (clipboard, s.context);
    }
    std::vector<phazite::ClipID> pasted;

    for (const auto clip : phazite::getAudioClips (song))
        if (std::find (clipsBefore.begin(), clipsBefore.end(), clip) == clipsBefore.end())
            pasted.push_back (clip);

    REQUIRE (pasted.size() == 1);
    REQUIRE (playedFileOf (song, pasted[0]) == playedFileOf (song, loop));
    CHECK (isMarked (pasted[0]));

    // Pitched, the first needs another render, which hasn't failed: no longer marked. Its Undo marks it again.
    {
        const phazite::UndoStep step (song, "Change Clip Pitch");
        phazite::setClipPitch (song, loop, 2.0f);
    }
    CHECK_FALSE (isMarked (loop));
    CHECK (isMarked (copies[0]));
    phazite::undo (song);
    CHECK (isMarked (loop));
}

TEST_CASE ("A loop stretched to the song's tempo plays every hit once and on its beat, as export renders it")
{
    // Stretched clips must neither play early nor double their hits.
    phazite::test::TemporaryFolder temp;
    const auto songPtr = phazite::createSong();
    auto& song = *songPtr;
    phazite::setTempo (song, 100.0);
    const auto loop =
        phazite::importFile (song, phazite::getTrackIDs (song)[0], writeClicks (temp.folder, 8, 120.0), phazite::BeatPosition());
    REQUIRE (isAudioClip (song, loop));
    REQUIRE (phazite::renderMissingClipAudio (song));

    // The song from its start to its end, as an export renders it.
    constexpr double rate = 44100.0;
    const auto seconds = phazite::toSeconds (song, phazite::getSongEnd (song));
    REQUIRE (seconds == doctest::Approx (4.8));
    const auto audio = phazite::renderWithOwnEngine (song, (int) std::lround (seconds * rate), rate, 512);
    const auto* out = audio.getReadPointer (0);

    // Each click where its beat is at 100 BPM, measured from the first, give or take what Rubber Band moves an attack by.
    const auto beat = (int) std::lround (0.6 * rate), near = (int) (0.01 * rate);
    const auto first = findLoudestMillisecond (out, 0, near).second;
    std::vector<double> offsets;

    for (int k = 1; k < 8; ++k)
    {
        CAPTURE (k);
        const auto expected = first + k * beat;
        const auto [level, at] = findLoudestMillisecond (out, expected - near, expected + near);
        offsets.push_back ((at - expected) / rate * 1000.0);
        CHECK (std::abs (offsets.back()) < 2.5);

        // And once: nothing between two clicks comes within 20 dB of one.
        const auto between = findLoudestMillisecond (out, expected - beat + (int) (0.02 * rate), expected - (int) (0.02 * rate)).first;
        CHECK (juce::Decibels::gainToDecibels (between / level) < -20.0);
    }

    std::sort (offsets.begin(), offsets.end());
    CHECK (std::abs (offsets[offsets.size() / 2]) < 1.0);
}

TEST_CASE ("A loop previewed in time plays stretched as its clip would be, every hit once and on its beat, round and round")
{
    // The browser's preview (player/engine/Preview.cpp), played by Phazite's engine for previews and stretched by Rubber
    // Band into memory as it starts (internal/PreviewLoop.h). A bar at 44.1 kHz, played at 48: stretched and brought to the
    // output's rate in one go. The tests before this one wrote two bars at the same path: the preview reads it again.
    phazite::test::EnginePlayback playback; // the previews' engine at 48 kHz too
    phazite::test::TemporaryFolder temp;
    const auto file = writeClicks (temp.folder, 4, 120.0);
    phazite::test::TestSong song;
    song.setTempo (100.0);

    auto& previews = phazite::getPlaybackHost (phazite::test::getEngineContext()).getPreviewEngine();
    const auto previewer = phazite::createPreviewer (phazite::test::getEngineContext());
    REQUIRE (previewer->play (file, song.context));
    REQUIRE (previewer->isInTime());
    REQUIRE (phazite::test::runTimersUntil ([&previews] { return previews.isPlaying(); }));

    // Played as a render plays, which waits for each part of the loop the render hasn't reached.
    const auto rate = phazite::test::EnginePlayback::sampleRate;
    const auto played = previews.render ((int) (6.0 * rate));
    previewer->stop();
    const std::vector<float> out (played.getReadPointer (0), played.getReadPointer (0) + played.getNumSamples());
    // From the first click, one on each beat at 100 BPM, twice round the bar, and nothing between.
    const auto start = std::find_if (out.begin(), out.end(), [] (float sample) { return std::abs (sample) > 0.01f; });
    REQUIRE (start != out.end());
    const auto beat = (int) std::lround (0.6 * rate), near = (int) (0.01 * rate);
    const auto first = findLoudestMillisecond (out.data(), (int) (start - out.begin()), (int) (start - out.begin()) + near).second;
    REQUIRE (first + 8 * beat < (int) out.size());

    for (int k = 1; k < 8; ++k)
    {
        CAPTURE (k);
        const auto expected = first + k * beat;
        const auto [level, at] = findLoudestMillisecond (out.data(), expected - near, expected + near);
        CHECK (std::abs ((at - expected) / rate * 1000.0) < 2.5);

        const auto between =
            findLoudestMillisecond (out.data(), expected - beat + (int) (0.02 * rate), expected - (int) (0.02 * rate)).first;
        CHECK (juce::Decibels::gainToDecibels (between / level) < -20.0);
    }
}

TEST_CASE ("Patterns follow the tempo, their notes on their beats, unless the song says they keep their speed")
{
    const auto songPtr = phazite::createSong();
    auto& song = *songPtr;
    const auto clip =
        phazite::insertMidiClip (song, phazite::getTrackIDs (song)[0], { phazite::test::at (4.0), phazite::test::at (8.0) }, nullptr);
    REQUIRE (clip.isValid());
    std::vector<phazite::NoteRef> notes;

    for (int i = 0; i < 4; ++i)
        notes.push_back (phazite::test::addMidiNote (song, clip, 60, phazite::test::at (i), phazite::test::lasting (0.5), 100));

    song.getHistory().clear();

    // A note as the clip holds it, and its beat counted from the clip's content start, where its notes count from.
    const auto note = [&song, &notes] (int i)
    {
        const auto data = phazite::getNoteData (song, notes[(size_t) i]);
        REQUIRE (data.has_value());
        return *data;
    };
    const auto noteBeat = [&song, &note, clip] (int i) { return (note (i).start - phazite::getContentStart (song, clip)).inBeats(); };

    // Following, they play twice as slowly at half the tempo.
    CHECK (phazite::doPatternsFollowTempo (song));
    phazite::setTempo (song, 60.0);
    CHECK (noteBeat (3) == doctest::Approx (3.0));
    CHECK (phazite::getClipRange (song, clip).getLength().inBeats() == doctest::Approx (4.0));
    phazite::undo (song);

    // Keeping their speed, they keep their times: a note a second and a half into the clip stays there, half as many beats
    // in, and the clip, starting on the same beat, lasts as many seconds.
    {
        const phazite::UndoStep step (song, "Patterns Follow Tempo");
        phazite::togglePatternsFollowTempo (song);
    }

    CHECK_FALSE (phazite::doPatternsFollowTempo (song));
    phazite::setTempo (song, 60.0);
    CHECK (noteBeat (3) == doctest::Approx (1.5));
    CHECK (note (3).length.inBeats() == doctest::Approx (0.25));
    const auto range = phazite::getClipRange (song, clip);
    CHECK (range.getStart().inBeats() == doctest::Approx (4.0));
    CHECK (range.getLength().inBeats() == doctest::Approx (2.0));
    CHECK (phazite::toSeconds (song, range.getEnd()) - phazite::toSeconds (song, range.getStart()) == doctest::Approx (2.0));

    phazite::undo (song);
    CHECK (noteBeat (3) == doctest::Approx (3.0));
    CHECK (phazite::getClipRange (song, clip).getLength().inBeats() == doctest::Approx (4.0));
}

TEST_CASE ("What a tempo change stretches: every sample follows it or none does, and patterns follow or keep their speed")
{
    phazite::test::TemporaryFolder temp;
    const auto songPtr = phazite::createSong();
    auto& song = *songPtr;
    const auto track = phazite::getTrackIDs (song)[0];
    REQUIRE (phazite::importFile (song, track, writeClicks (temp.folder, 8, 120.0), phazite::BeatPosition()).isValid());
    REQUIRE (phazite::importFile (song, track, phazite::test::writeSound (temp.folder.getChildFile ("One-second hit.wav"), 1.0),
                                  phazite::test::at (10.0))
                 .isValid());
    const auto other = phazite::insertTrack (song, track, nullptr);
    REQUIRE (other.isValid());
    REQUIRE (phazite::insertMidiClip (song, other, { phazite::BeatPosition(), phazite::test::at (4.0) }, nullptr).isValid());

    const auto stretch = phazite::getTempoStretch (song);
    CHECK (stretch.samples == 2);
    CHECK (stretch.samplesFollowing == 1);
    CHECK (stretch.patterns == 1);
    CHECK (stretch.patternsFollow);
    CHECK_FALSE (phazite::doAllSamplesFollowTempo (song));

    // Some follow: all of them do.
    phazite::toggleSamplesFollowTempo (song);
    CHECK (phazite::getTempoStretch (song).samplesFollowing == 2);
    CHECK (phazite::doAllSamplesFollowTempo (song));

    // All of them did: none does.
    phazite::toggleSamplesFollowTempo (song);
    CHECK (phazite::getTempoStretch (song).samplesFollowing == 0);

    phazite::togglePatternsFollowTempo (song);
    CHECK_FALSE (phazite::getTempoStretch (song).patternsFollow);
}

TEST_CASE ("Tempo changes along the song: added, moved, ramped, bent and deleted, each a named undo step, the first at the start")
{
    const auto songPtr = phazite::createSong();
    auto& song = *songPtr;
    phazite::setTempo (song, 100.0);
    song.getHistory().clear();
    CHECK_FALSE (phazite::hasTempoChanges (song));

    // Added on the line where it goes, nothing changes until it moves: a step, as tempo changes start.
    CHECK (phazite::addTempoChange (song, phazite::test::at (8.0)) == 1);
    CHECK (song.getHistory().getUndoName() == juce::String ("Add Tempo Change"));
    CHECK (phazite::hasTempoChanges (song));
    CHECK (phazite::getTempoChanges (song)[1].bpm == doctest::Approx (100.0));
    CHECK (phazite::getTempoChanges (song)[1].curve == doctest::Approx (phazite::tempoJump));

    // Moved, it changes the tempo from there; the first stays at the song's start, its tempo changed.
    CHECK (phazite::moveTempoChange (song, 1, phazite::test::at (4.0), 140.0) == 1);
    CHECK (song.getHistory().getUndoName() == juce::String ("Move Tempo Change"));
    CHECK (phazite::getTempoAt (song, phazite::test::at (3.9)) == doctest::Approx (100.0));
    CHECK (phazite::getTempoAt (song, phazite::test::at (4.0)) == doctest::Approx (140.0));
    CHECK (phazite::moveTempoChange (song, 0, phazite::test::at (2.0), 90.0) == 0);
    CHECK (phazite::getTempoChanges (song)[0].beat.inBeats() == doctest::Approx (0.0));
    CHECK (phazite::getTempo (song) == doctest::Approx (90.0));
    CHECK (phazite::toSeconds (song, phazite::test::at (4.0)) == doctest::Approx (4.0 * 60.0 / 90.0));

    // Ramped, the tempo goes straight from one to the next, and the beats take the time it gives them.
    phazite::setTempoCurve (song, 0, phazite::tempoRamp);
    CHECK (song.getHistory().getUndoName() == juce::String ("Change Tempo Ramp"));
    CHECK (phazite::getTempoAt (song, phazite::test::at (2.0)) == doctest::Approx (115.0));
    CHECK (phazite::toSeconds (song, phazite::test::at (4.0)) == doctest::Approx (4.0 * 60.0 / 50.0 * std::log (140.0 / 90.0)));
    const auto values = phazite::getSongTempoMap (song).getTempoValues ({ phazite::BeatPosition(), phazite::test::at (8.0) }, 5);
    REQUIRE (values.size() == 5);
    CHECK (values[0] == doctest::Approx (90.0));
    CHECK (values[1] == doctest::Approx (115.0));
    CHECK (values[4] == doctest::Approx (140.0));

    // One added on a ramp ramps on from it, at the ramp's tempo there.
    CHECK (phazite::addTempoChange (song, phazite::test::at (1.0)) == 1);
    CHECK (phazite::getTempoChanges (song)[1].bpm == doctest::Approx (102.5));
    CHECK (phazite::getTempoChanges (song)[1].curve == doctest::Approx (phazite::tempoRamp));
    CHECK (phazite::getTempoAt (song, phazite::test::at (2.0)) == doctest::Approx (115.0));

    // A tempo already at a beat takes the one given; the top bar's change sets the tempo in effect where it is.
    CHECK (phazite::addTempoChange (song, phazite::test::at (1.0), 110.0) == 1);
    CHECK (phazite::getTempoChanges (song).size() == 3);
    CHECK (phazite::getTempoChanges (song)[1].bpm == doctest::Approx (110.0));
    phazite::setTempoAt (song, phazite::test::at (6.0), 150.0);
    CHECK (song.getHistory().getUndoName() == juce::String ("Change Tempo"));
    CHECK (phazite::getTempoChanges (song)[2].bpm == doctest::Approx (150.0));
    CHECK (phazite::getTempo (song) == doctest::Approx (90.0));

    // Within the limits, to a hundredth, and a curve past a step's is a step.
    phazite::moveTempoChange (song, 2, phazite::test::at (4.0), 1000.0);
    CHECK (phazite::getTempoChanges (song)[2].bpm == doctest::Approx (phazite::maxTempo));
    phazite::setTempoCurve (song, 1, 0.3f);
    CHECK (phazite::getTempoChanges (song)[1].curve == doctest::Approx (0.3f));
    phazite::setTempoCurve (song, 1, 5.0f);
    CHECK (phazite::getTempoChanges (song)[1].curve == doctest::Approx (1.0f));

    // Deleted: never the first; and all of them removed, the first tempo goes on all the way, a step again.
    phazite::deleteTempoChange (song, 0);
    CHECK (phazite::getTempoChanges (song).size() == 3);
    phazite::deleteTempoChange (song, 1);
    CHECK (song.getHistory().getUndoName() == juce::String ("Delete Tempo Change"));
    CHECK (phazite::getTempoChanges (song).size() == 2);
    phazite::removeTempoChanges (song);
    CHECK (song.getHistory().getUndoName() == juce::String ("Delete All Tempo Changes"));
    CHECK_FALSE (phazite::hasTempoChanges (song));
    CHECK (phazite::getTempoChanges (song)[0].curve == doctest::Approx (phazite::tempoJump));
    CHECK (phazite::getTempoAt (song, phazite::test::at (100.0)) == doctest::Approx (90.0));

    // Undone, they come back.
    phazite::undo (song);
    CHECK (phazite::getTempoChanges (song).size() == 2);
    CHECK (phazite::getTempoChanges (song)[0].curve == doctest::Approx (phazite::tempoRamp));
}

TEST_CASE ("The tempo commands add a tempo change where the playhead is, and take them all away")
{
    phazite::test::TestSong song;
    auto& state = *phazite::findSong (song.context);
    song.setTempo (100.0);
    CHECK (phazite::CommandRegistry::isEnabled (*song.commands.find ("transport.addTempoChange")));
    CHECK_FALSE (phazite::CommandRegistry::isEnabled (*song.commands.find ("transport.removeTempoChanges")));

    phazite::movePlayhead (state, phazite::test::at (16.0));
    song.run ("transport.addTempoChange");
    REQUIRE (phazite::getTempoChanges (state).size() == 2);
    CHECK (phazite::getTempoChanges (state)[1].beat.inBeats() == doctest::Approx (16.0));
    CHECK (phazite::getTempoChanges (state)[1].bpm == doctest::Approx (100.0));
    CHECK (phazite::CommandRegistry::isEnabled (*song.commands.find ("transport.removeTempoChanges")));

    // The top bar's tempo is the one where the playhead is, and changing it changes that one.
    auto tempo = phazite::getTempoHandle (song.context);
    tempo.setValue (128.0);
    CHECK (phazite::getTempoChanges (state)[1].bpm == doctest::Approx (128.0));
    CHECK (phazite::getTempo (state) == doctest::Approx (100.0));
    CHECK (tempo.getValue() == doctest::Approx (128.0));
    phazite::movePlayhead (state, phazite::test::at (4.0));
    CHECK (tempo.getValue() == doctest::Approx (100.0));

    song.run ("transport.removeTempoChanges");
    CHECK_FALSE (phazite::hasTempoChanges (state));
    CHECK_FALSE (phazite::CommandRegistry::isEnabled (*song.commands.find ("transport.removeTempoChanges")));
}

TEST_CASE ("A loop that follows the tempo plays along the song's tempo changes, every hit on its beat, through a ramp and a step")
{
    phazite::test::TemporaryFolder temp;
    const auto songPtr = phazite::createSong();
    auto& song = *songPtr;
    const auto loop =
        phazite::importFile (song, phazite::getTrackIDs (song)[0], writeHits (temp.folder, 8, 120.0), phazite::BeatPosition());
    REQUIRE (isAudioClip (song, loop));
    CHECK (phazite::getClipTempo (song, loop) == doctest::Approx (120.0));
    CHECK_FALSE (phazite::followsTempoChanges (song, loop));

    // A ramp from 120 down to 100 BPM over its first four beats (a ritardando), 100 held, and a step down to 90 at beat 6.
    // (StretchTests.cpp holds a ramp that doubles a stretch, with hits close together; on its own after silence, a hit
    // stretched to twice as long comes out 5 to 8 ms early from Rubber Band, at one tempo as along changes.)
    phazite::takeTempoChanges (
        song,
        { { phazite::BeatPosition(), 120.0, phazite::tempoRamp }, { phazite::test::at (4.0), 100.0 }, { phazite::test::at (6.0), 90.0 } },
        phazite::BeatPosition());
    REQUIRE (phazite::followsTempoChanges (song, loop));

    // It keeps its eight beats, which last as long as the tempo says (the ramp's four 12 ln 1.2 seconds), and each of its
    // file's seconds is two of its beats.
    CHECK (phazite::getClipRange (song, loop).getLength().inBeats() == doctest::Approx (8.0));
    const auto position = phazite::getPlayedPosition (song, loop);
    const auto end = phazite::toSeconds (song, phazite::test::at (8.0));
    CHECK (end == doctest::Approx (12.0 * std::log (1.2) + 2.0 * 0.6 + 2.0 * 60.0 / 90.0));
    CHECK (position.start == doctest::Approx (0.0));
    CHECK (position.end == doctest::Approx (end));
    CHECK (position.offset == doctest::Approx (0.0));
    CHECK (phazite::getFileTimeAt (song, loop, phazite::test::at (4.0)) == doctest::Approx (2.0));
    CHECK (phazite::getFileTimeAt (song, loop, phazite::test::at (7.0)) == doctest::Approx (3.5));

    const auto settings = phazite::getClipStretch (song, loop);
    REQUIRE (settings.timeMap.size() >= 8);
    CHECK (settings.timeMap.back().first == doctest::Approx (4.0));
    CHECK (settings.timeMap.back().second == doctest::Approx (end));
    CHECK (settings.timeRatio == doctest::Approx (end / 4.0));
    REQUIRE (phazite::isRendered (song, loop));

    // Trimmed, it plays the file from its beat, and back.
    phazite::trimClipStart (song, loop, phazite::test::at (2.0));
    CHECK (phazite::getFilePart (*phazite::getClipValue (song, loop)).start == doctest::Approx (1.0));
    CHECK (phazite::getClipRange (song, loop).getEnd().inBeats() == doctest::Approx (8.0));
    phazite::trimClipStart (song, loop, phazite::BeatPosition());
    CHECK (phazite::getFilePart (*phazite::getClipValue (song, loop)).start == doctest::Approx (0.0));

    // Rendered through Phazite's engine, as an export plays it: each hit where its beat is, give or take what Rubber Band
    // moves an attack by, as at one tempo. Each is found by its first 10 ms, the lag that matches them best within 10 ms of
    // its beat: stretched, a hit's loudest millisecond could be any of them.
    REQUIRE (phazite::renderMissingClipAudio (song));
    constexpr double rate = 44100.0;
    const auto audio = phazite::renderWithOwnEngine (song, (int) std::lround ((end + 0.2) * rate), rate, 512);
    const auto* out = audio.getReadPointer (0);
    const std::unique_ptr<juce::AudioFormatReader> reader (phazite::getAudioFormats().createReaderFor (phazite::getClipFile (song, loop)));
    REQUIRE (reader != nullptr);
    juce::AudioBuffer<float> hits (1, (int) reader->lengthInSamples);
    reader->read (&hits, 0, hits.getNumSamples(), 0, true, false);
    constexpr int length = 441, near = 441;

    for (int k = 1; k < 8; ++k)
    {
        CAPTURE (k);
        const auto expected = (int) std::lround (phazite::toSeconds (song, phazite::test::at (k)) * rate);
        const auto* hit = hits.getReadPointer (0, k * 22050);
        auto best = 0.0;
        auto at = expected;

        for (auto lag = expected - near; lag <= expected + near && lag + length <= audio.getNumSamples(); ++lag)
        {
            auto dot = 0.0;

            for (int i = 0; i < length; ++i)
                dot += (double) out[lag + i] * hit[i];

            if (dot > best)
            {
                best = dot;
                at = lag;
            }
        }

        CHECK (best > 0.0);
        CHECK (std::abs ((at - expected) / rate * 1000.0) < 1.5);
    }

    // Back to one tempo, it plays at one ratio again.
    phazite::removeTempoChanges (song);
    CHECK_FALSE (phazite::followsTempoChanges (song, loop));
    CHECK (phazite::getClipStretch (song, loop).timeMap.empty());
    CHECK_FALSE (phazite::isRendered (song, loop));
}

TEST_CASE ("A loop that follows the tempo plays at its own speed in 6/8 and 2/2: warped, quantized and under a tempo change")
{
    // Known bug 11 until 2026-11-10: a song's beat was its time signature's note, and a loop that follows the tempo along
    // markers or tempo changes, which counts its file's quarter notes, played twice as fast in 6/8, half as fast in 2/2.
    for (const auto& [numerator, denominator] : { std::pair (6, 8), std::pair (2, 2) })
    {
        CAPTURE (numerator);
        CAPTURE (denominator);
        phazite::test::TemporaryFolder temp;
        const auto songPtr = phazite::createSong();
        auto& song = *songPtr;
        phazite::setTimeSignature (song, { numerator, denominator });

        // Eight hits at 120 BPM, the song's tempo, one a quarter note (half a second): four seconds, eight quarter notes.
        const auto file = writeHits (temp.folder, 8, 120.0);
        const auto loop = phazite::importFile (song, phazite::getTrackIDs (song)[0], file, phazite::BeatPosition());
        REQUIRE (isAudioClip (song, loop));
        REQUIRE (phazite::getClipTempo (song, loop) == doctest::Approx (120.0));
        CHECK (playedSecondsOf (song, loop) == doctest::Approx (4.0));
        CHECK (phazite::getClipRange (song, loop).getLength().inBeats() == doctest::Approx (8.0));

        // Where each hit plays, in seconds, as the song places the clip; and rendered through Phazite's engine, as export
        // renders it, each hit there (give or take what Rubber Band moves an attack by: it is found by its first 10 ms).
        const auto checkHits = [&] (const std::function<double (int)>& expectedSeconds)
        {
            for (int hit = 0; hit < 8; ++hit)
            {
                CAPTURE (hit);
                const auto beat = phazite::getBeatOfFileTime (song, loop, hit * 0.5);
                CHECK (phazite::toSeconds (song, beat) == doctest::Approx (expectedSeconds (hit)).epsilon (0.0001));
            }

            REQUIRE (phazite::renderMissingClipAudio (song));
            constexpr double rate = 44100.0;
            const auto audio = phazite::renderWithOwnEngine (song, (int) std::lround ((expectedSeconds (7) + 0.7) * rate), rate, 512);
            const std::unique_ptr<juce::AudioFormatReader> reader (phazite::getAudioFormats().createReaderFor (file));
            REQUIRE (reader != nullptr);
            juce::AudioBuffer<float> hits (1, (int) reader->lengthInSamples);
            reader->read (&hits, 0, hits.getNumSamples(), 0, true, false);
            constexpr int length = 441, near = 441;

            for (int hit = 1; hit < 8; ++hit)
            {
                CAPTURE (hit);
                const auto expected = (int) std::lround (expectedSeconds (hit) * rate);
                const auto* sound = hits.getReadPointer (0, hit * 22050);
                auto best = 0.0;
                auto at = expected;

                for (auto lag = std::max (0, expected - near); lag <= expected + near && lag + length <= audio.getNumSamples(); ++lag)
                {
                    auto dot = 0.0;

                    for (int i = 0; i < length; ++i)
                        dot += (double) audio.getSample (0, lag + i) * sound[i];

                    if (dot > best)
                    {
                        best = dot;
                        at = lag;
                    }
                }

                CHECK (best > 0.0);
                CHECK (std::abs ((at - expected) / rate * 1000.0) < 2.5);
            }
        };

        // A warp marker where its audio plays moves nothing: it plays straight on at its own speed, four seconds long.
        REQUIRE (phazite::addWarpMarker (song, loop, 1.0));
        REQUIRE (phazite::followsTempoChanges (song, loop));
        CHECK (playedSecondsOf (song, loop) == doctest::Approx (4.0));
        CHECK (phazite::getClipRange (song, loop).getLength().inBeats() == doctest::Approx (8.0));
        checkHits ([] (int hit) { return hit * 0.5; });

        // Quantized to quarter notes, on which every hit is already: nothing moves.
        phazite::quantizeClipAudio (song, loop, { 0.0, 0.5, 1.0, 1.5, 2.0, 2.5, 3.0, 3.5 }, phazite::GridLines(), 1.0);
        CHECK (playedSecondsOf (song, loop) == doctest::Approx (4.0));

        for (int hit = 0; hit < 8; ++hit)
            CHECK (phazite::getBeatOfFileTime (song, loop, hit * 0.5).inBeats() == doctest::Approx ((double) hit));

        // Without markers, the tempo down to 90 BPM two quarter notes in (a second): after it, each quarter note of the loop
        // two thirds of a second, the loop five seconds long. (A step to half the tempo would do as well but for Rubber Band,
        // which puts a hit stretched to twice as long after silence 5 to 8 ms early.)
        phazite::removeWarpMarkers (song, loop);
        phazite::addTempoChange (song, phazite::test::at (2.0), 90.0);
        REQUIRE (phazite::followsTempoChanges (song, loop));
        CHECK (playedSecondsOf (song, loop) == doctest::Approx (5.0));
        CHECK (phazite::getClipRange (song, loop).getLength().inBeats() == doctest::Approx (8.0));
        checkHits ([] (int hit) { return hit <= 2 ? hit * 0.5 : 1.0 + (hit - 2) * 2.0 / 3.0; });
    }
}

TEST_CASE ("A MIDI file's tempo changes come into a song without clips; a song with clips keeps its tempo")
{
    phazite::test::TemporaryFolder temp;

    // Tempos, each from a tick, 960 to a beat; a note over eight beats.
    const auto write = [&temp] (const char* name, std::initializer_list<std::pair<double, double>> tempos)
    {
        juce::MidiMessageSequence events;

        for (const auto& [tick, bpm] : tempos)
            events.addEvent (juce::MidiMessage::tempoMetaEvent (juce::roundToInt (60.0e6 / bpm)), tick);

        events.addEvent (juce::MidiMessage::noteOn (1, 60, (juce::uint8) 100), 0.0);
        events.addEvent (juce::MidiMessage::noteOff (1, 60), 8.0 * 960.0);
        events.updateMatchedPairs();
        juce::MidiFile midi;
        midi.setTicksPerQuarterNote (960);
        midi.addTrack (events);
        const auto written = temp.folder.getChildFile (name);
        juce::FileOutputStream out (written);
        REQUIRE (out.openedOk());
        REQUIRE (midi.writeTo (out));
        return written;
    };
    const auto file = write ("Tempo changes.mid", { { 0.0, 120.0 }, { 4.0 * 960.0, 60.0 }, { 6.0 * 960.0, 90.0 } });

    // Into a song without clips, from where it is dropped.
    const auto emptyPtr = phazite::createSong();
    auto& empty = *emptyPtr;
    REQUIRE (phazite::importFile (empty, phazite::getTrackIDs (empty)[0], file, phazite::test::at (4.0)).isValid());
    const auto changes = phazite::getTempoChanges (empty);
    REQUIRE (changes.size() == 3);
    CHECK (changes[0].bpm == doctest::Approx (120.0));
    CHECK (changes[1].beat.inBeats() == doctest::Approx (8.0));
    CHECK (changes[1].bpm == doctest::Approx (60.0));
    CHECK (changes[2].beat.inBeats() == doctest::Approx (10.0));
    CHECK (changes[2].bpm == doctest::Approx (90.0).epsilon (0.001));
    CHECK (changes[1].curve == doctest::Approx (phazite::tempoJump));

    // A song that has clips already keeps its tempo.
    const auto songPtr = phazite::createSong();
    auto& song = *songPtr;
    const auto track = phazite::getTrackIDs (song)[0];
    REQUIRE (phazite::insertMidiClip (song, track, { phazite::BeatPosition(), phazite::test::at (4.0) }, nullptr).isValid());
    REQUIRE (phazite::importFile (song, track, file, phazite::test::at (8.0)).isValid());
    CHECK_FALSE (phazite::hasTempoChanges (song));

    // One whose only tempo comes a beat in plays at 120 BPM until then, MIDI's own, whatever the song's was. One that says its
    // first some ticks late has it from its start.
    const auto importInto90 = [] (const juce::File& imported)
    {
        const auto into = phazite::createSong();
        phazite::setTempo (*into, 90.0);
        REQUIRE (phazite::importFile (*into, phazite::getTrackIDs (*into)[0], imported, {}).isValid());
        juce::StringArray tempos;

        for (const auto& change : phazite::getTempoChanges (*into))
            tempos.add (juce::String (change.beat.inBeats()) + ":" + juce::String (juce::roundToInt (change.bpm)));

        return tempos.joinIntoString (" ");
    };
    CHECK (importInto90 (write ("Later.mid", { { 960.0, 90.0 } })) == juce::String ("0:120 1:90"));
    CHECK (importInto90 (write ("Late.mid", { { 15.0, 100.0 }, { 4.0 * 960.0, 60.0 } })) == juce::String ("0:100 4:60"));
}

TEST_CASE ("Capture in 6/8 makes a clip of whole bars of the song's, three quarter notes each, at the bar where playback starts")
{
    // A song in 6/8 at 120 BPM with a clip in its first bar, playback starting a quarter note and a half into its second.
    phazite::test::TestSong song;
    song.setTempo (120.0);
    song.setTimeSignature (6, 8);
    song.setInstrument (song.firstTrack, phazite::devices::Synth::typeID);
    song.setSwitch ("transport.countIn", false);
    song.addMidiClip (song.firstTrack, 0.0, 3.0);
    phazite::routeLiveMidiInput (*phazite::findSong (song.context)); // live MIDI plays the track with an instrument
    phazite::test::EnginePlayback playback;
    playback.play (0.01);
    REQUIRE (phazite::getLiveMidiTrack (song.context) == song.firstTrack);
    phazite::movePlayhead (song.context, phazite::test::at (4.5));

    // Four eighths played while stopped, two quarter notes in all: one bar of 6/8, from the start of the second bar.
    auto& audio = phazite::getAudioIO (phazite::test::getEngineContext());

    for (const auto pitch : { 60, 62, 64, 65 })
    {
        playback.play (0.125);
        audio.playLive (juce::MidiMessage::noteOn (1, pitch, 0.8f));
        playback.play (0.125);
        audio.playLive (juce::MidiMessage::noteOff (1, pitch));
    }

    song.run ("transport.capture");
    const auto clips = phazite::getClips (song.context, song.firstTrack);
    REQUIRE (clips.size() == 2);
    CHECK (clips[1].range.getStart().inBeats() == doctest::Approx (3.0));
    CHECK (clips[1].range.getLength().inBeats() == doctest::Approx (3.0));

    auto notes = phazite::getNotes (song.context, { clips[1].id });
    std::sort (notes.begin(), notes.end(), [] (const auto& a, const auto& b) { return a.start < b.start; });
    REQUIRE (notes.size() == 4);

    for (size_t i = 0; i < notes.size(); ++i)
    {
        CAPTURE (i);
        CHECK (notes[i].start.inBeats() == doctest::Approx (3.0 + 0.5 * (double) i).epsilon (0.01));
    }
}

TEST_CASE ("Every edit of the tempo map is one exact undo step, with a loop that follows the tempo, notes and automation, and the walk "
           "back and forth gives each song again")
{
    // Tempo.h's edits (and TempoModel.h's typed tempo), each through the undo check, on a song with a loop that follows the
    // tempo, a clip of notes and a volume curve, none of which may move off its beats: the clips' starts, the note's and the
    // curve's points are checked at the end.
    phazite::test::TemporaryFolder temp;
    const auto songPtr = phazite::createSong();
    auto& song = *songPtr;
    phazite::ProjectContext context { phazite::test::getEngineContext() };
    phazite::setSong (context, songPtr.get());
    const auto tracks = phazite::ensureTracks (song, 2);
    const auto loop = phazite::importFile (song, tracks[0], writeClicks (temp.folder, 8, 120.0), phazite::BeatPosition());
    REQUIRE (isAudioClip (song, loop));
    const auto clip = phazite::test::addMidiClip (song, tracks[1], { phazite::test::at (4.0), phazite::test::at (12.0) });
    phazite::test::addMidiNote (song, clip, 60, phazite::test::at (1.0), phazite::test::lasting (1.0));
    const auto volume = phazite::getVolume (context, tracks[1]).getRef();
    phazite::addPoint (song, volume, { phazite::test::at (0.0), 0.2f });
    phazite::addPoint (song, volume, { phazite::test::at (16.0), 0.8f });
    song.getHistory().clear();
    phazite::test::UndoCheck undo (song);

    const auto inStep = [&undo, &song] (const char* name, const std::function<void()>& edit)
    {
        undo.check (name,
                    [&]
                    {
                        const phazite::UndoStep step (song, name);
                        edit();
                    });
    };

    undo.check ("Change Tempo", [&] { phazite::setTempo (song, 100.0); });
    undo.check ("Add Tempo Change", [&] { CHECK (phazite::addTempoChange (song, phazite::test::at (8.0)) == 1); });
    undo.check ("Add Tempo Change at a tempo", [&] { CHECK (phazite::addTempoChange (song, phazite::test::at (16.0), 140.0) == 2); });
    undo.check ("Move Tempo Change", [&] { CHECK (phazite::moveTempoChange (song, 1, phazite::test::at (6.0), 110.0) == 1); });
    undo.check ("Change Tempo Ramp", [&] { phazite::setTempoCurve (song, 1, phazite::tempoRamp); });
    undo.check ("Bend the Ramp", [&] { phazite::bendTempoRamp (context, 1, 0.4f); });
    undo.check ("Change Tempo where a beat is", [&] { phazite::setTempoAt (song, phazite::test::at (20.0), 150.0); });
    undo.check ("Type a Tempo", [&] { phazite::setTempoChangeBpm (context, 1, 112.5); });

    phazite::movePlayhead (song, phazite::test::at (12.0));
    undo.check ("Add Tempo Change at the Playhead", [&] { phazite::addTempoChangeAtPlayhead (song); });
    undo.check ("Delete Tempo Change", [&] { phazite::deleteTempoChange (song, 2); });
    inStep ("Take Tempo Changes",
            [&]
            {
                phazite::takeTempoChanges (
                    song, { { phazite::test::at (0.0), 96.0, phazite::tempoJump }, { phazite::test::at (4.0), 128.0, phazite::tempoRamp } },
                    phazite::test::at (24.0));
            });
    inStep ("Insert Tempo Map Time", [&] { phazite::insertTempoMapTime (song, phazite::test::at (7.0), phazite::test::lasting (4.0)); });
    inStep ("Remove Tempo Map Time", [&] { phazite::removeTempoMapTime (song, { phazite::test::at (14.0), phazite::test::at (18.0) }); });
    undo.check ("Time Signature", [&] { phazite::setTimeSignature (song, { 6, 8 }); });
    inStep ("Samples Follow Tempo", [&] { phazite::toggleSamplesFollowTempo (song); });
    inStep ("Patterns Follow Tempo", [&] { phazite::togglePatternsFollowTempo (song); });
    undo.check ("Delete All Tempo Changes", [&] { phazite::removeTempoChanges (song); });
    CHECK_FALSE (phazite::hasTempoChanges (song));
    CHECK (undo.getNumSteps() == 17);

    // The notes' clip and the note in it, the loop and the curve's points on their beats all the while.
    CHECK (phazite::getClipRange (song, clip).getStart().inBeats() == doctest::Approx (4.0));
    const auto notes = phazite::getClipNotes (song, clip);
    REQUIRE (notes.size() == 1);
    CHECK (notes[0].start.inBeats() == doctest::Approx (5.0));
    CHECK (phazite::getClipRange (song, loop).getStart().inBeats() == doctest::Approx (0.0));
    const auto points = phazite::getPoints (song, volume);
    REQUIRE (points.size() == 2);
    CHECK (points[0].beat.inBeats() == doctest::Approx (0.0));
    CHECK (points[1].beat.inBeats() == doctest::Approx (16.0));

    undo.walkBackAndForth();
    phazite::test::checkSong (song);
    phazite::setSong (context, nullptr);
}

TEST_CASE ("A tempo moved onto or past another stays a gap from it, in its place among them, the first at the song's start and one "
           "without room on its beat, each move one exact undo step")
{
    const auto songPtr = phazite::createSong(); // 120 BPM
    auto& song = *songPtr;
    phazite::addTempoChange (song, phazite::test::at (8.0), 140.0);
    phazite::addTempoChange (song, phazite::test::at (16.0), 150.0);
    phazite::addTempoChange (song, phazite::test::at (24.0), 90.0);
    song.getHistory().clear();
    phazite::test::UndoCheck undo (song);

    const auto gap = phazite::TempoChange::minGap.inBeats();
    const auto moveTo = [&undo, &song] (int index, double beat, double bpm)
    {
        undo.check ("Move Tempo Change " + juce::String (index) + " to " + juce::String (beat),
                    [&] { CHECK (phazite::moveTempoChange (song, index, phazite::test::at (beat), bpm) == index); });
    };
    const auto checkTempos = [&song] (const std::vector<double>& beats, const std::vector<double>& bpms)
    {
        const auto tempos = phazite::getTempoChanges (song);
        REQUIRE (tempos.size() == beats.size());

        for (size_t i = 0; i < tempos.size(); ++i)
        {
            CAPTURE (i);
            CHECK (tempos[i].beat.inBeats() == doctest::Approx (beats[i]));
            CHECK (tempos[i].bpm == doctest::Approx (bpms[i]));
        }
    };

    // Onto the next one's beat; past the one before; and one that isn't the first to the song's start.
    moveTo (1, 16.0, 145.0);
    checkTempos ({ 0.0, 16.0 - gap, 16.0, 24.0 }, { 120.0, 145.0, 150.0, 90.0 });
    moveTo (3, 10.0, 95.0);
    checkTempos ({ 0.0, 16.0 - gap, 16.0, 16.0 + gap }, { 120.0, 145.0, 150.0, 95.0 });
    moveTo (1, 0.0, 145.0);
    checkTempos ({ 0.0, gap, 16.0, 16.0 + gap }, { 120.0, 145.0, 150.0, 95.0 });

    // The last goes as far as it is taken, and the first nowhere.
    moveTo (3, 1000.0, 95.0);
    moveTo (0, 5.0, 100.0);
    checkTempos ({ 0.0, gap, 16.0, 1000.0 }, { 100.0, 145.0, 150.0, 95.0 });

    // Between two that leave no room for a gap on either side, as a file can bring them: on its beat, wherever it is taken, and
    // its bpm alone changes.
    undo.check ("Add Tempo Change", [&] { phazite::addTempoChange (song, phazite::test::at (16.0 + 1.5 * gap), 160.0); });
    undo.check ("Add Tempo Change", [&] { phazite::addTempoChange (song, phazite::test::at (16.0 + 0.5 * gap), 155.0); });

    for (const auto& [beat, bpm] : { std::pair (16.0 + 0.5 * gap, 156.0), std::pair (200.0, 157.0), std::pair (0.0, 158.0) })
    {
        moveTo (3, beat, bpm);
        checkTempos ({ 0.0, gap, 16.0, 16.0 + 0.5 * gap, 16.0 + 1.5 * gap, 1000.0 }, { 100.0, 145.0, 150.0, bpm, 160.0, 95.0 });
    }

    // At the tempo it has, that is no change.
    const auto steps = undo.getNumSteps();
    moveTo (3, 200.0, 158.0);
    CHECK (undo.getNumSteps() == steps);

    // Room for the two gaps and no more is a place to go.
    undo.check ("Add Tempo Change", [&] { phazite::addTempoChange (song, phazite::test::at (1000.0 - 2.0 * gap), 97.0); });
    undo.check ("Add Tempo Change", [&] { phazite::addTempoChange (song, phazite::test::at (1000.0 - 0.5 * gap), 96.0); });
    moveTo (6, 0.0, 96.0);
    checkTempos ({ 0.0, gap, 16.0, 16.0 + 0.5 * gap, 16.0 + 1.5 * gap, 1000.0 - 2.0 * gap, 1000.0 - gap, 1000.0 },
                 { 100.0, 145.0, 150.0, 158.0, 160.0, 97.0, 96.0, 95.0 });

    undo.walkBackAndForth();
    phazite::test::checkSong (song);
}

TEST_CASE ("A ramp bends only so far that it still runs from one tempo to the next, however far it is dragged, never into a step")
{
    const auto songPtr = phazite::createSong(); // 120 BPM
    auto& song = *songPtr;
    phazite::addTempoChange (song, phazite::test::at (8.0), 140.0);
    phazite::setTempoCurve (song, 0, phazite::tempoRamp);
    const auto getCurve = [&song] { return phazite::getTempoChanges (song)[0].curve; };
    const auto most = phazite::TempoChange::maxBend;

    phazite::bendTempoRamp (song, 0, -0.3f);
    CHECK (getCurve() == doctest::Approx (-0.3f));
    CHECK (song.getHistory().getUndoName() == juce::String ("Change Tempo Ramp"));

    // Past the most a ramp bends, at a step's 1 and past it, as far as a drag goes.
    for (const auto bend : { 0.7f, 1.0f, 30.0f })
    {
        CAPTURE (bend);
        phazite::bendTempoRamp (song, 0, bend);
        CHECK (getCurve() == doctest::Approx (most));
        phazite::bendTempoRamp (song, 0, -bend);
        CHECK (getCurve() == doctest::Approx (-most));
    }

    // Bent the most, it holds neither tempo (engine/automation/Curve.h): it is on its way just before the second, and just
    // after the first.
    CHECK (phazite::getTempoAt (song, phazite::test::at (7.75)) < 139.99);
    phazite::bendTempoRamp (song, 0, most);
    CHECK (phazite::getTempoAt (song, phazite::test::at (0.25)) > 120.01);

    // Set, a ramp bends no further either, and a step is a step either way.
    phazite::setTempoCurve (song, 0, -0.7f);
    CHECK (getCurve() == doctest::Approx (-most));

    for (const auto step : { phazite::tempoJump, -1.0f })
    {
        CAPTURE (step);
        phazite::setTempoCurve (song, 0, step);
        CHECK (getCurve() == doctest::Approx (step));
    }
}

TEST_CASE ("A ramp bent further in a file than an edit bends one opens, plays and is written as the file has it, until it is bent")
{
    // The first tempo ramps to 140 BPM at beat 8, and holds for the first half of the way (engine/automation/Curve.h).
    const auto written = phazite::createSong(); // 120 BPM
    phazite::addTempoChange (*written, phazite::test::at (8.0), 140.0);
    phazite::setTempoCurve (*written, 0, phazite::tempoRamp);
    const auto file = phazite::test::copyWholeSong (*written);
    const auto map = file.getChildWithName (phazite::schema::TEMPOMAP);
    map.getChildWithName (phazite::schema::TEMPO).setProperty (phazite::schema::tempoCurve, 0.75, nullptr);

    const auto opened = phazite::makeSong (file);
    REQUIRE (opened != nullptr);
    auto& song = *opened;
    const auto getCurve = [&song] (size_t index) { return phazite::getTempoChanges (song)[index].curve; };
    CHECK (getCurve (0) == doctest::Approx (0.75f));
    CHECK (phazite::getTempoAt (song, phazite::test::at (3.9)) == doctest::Approx (120.0));
    CHECK (phazite::getTempoAt (song, phazite::test::at (6.0)) == doctest::Approx (122.0));
    CHECK (phazite::test::copyWholeSong (song).getChildWithName (phazite::schema::TEMPOMAP).isEquivalentTo (map));
    phazite::test::checkSong (song);

    // Its tempo changed, the next one moved and one added on it, which ramps on as it did, leave the bend as it is.
    phazite::setTempoAt (song, phazite::BeatPosition(), 110.0);
    CHECK (phazite::moveTempoChange (song, 1, phazite::test::at (12.0), 150.0) == 1);
    CHECK (phazite::addTempoChange (song, phazite::test::at (10.0)) == 1);
    CHECK (getCurve (0) == doctest::Approx (0.75f));
    CHECK (getCurve (1) == doctest::Approx (0.75f));

    // Bent a little less, it is where an edit's ramps are; undone, as the file had it.
    phazite::bendTempoRamp (song, 0, 0.74f);
    CHECK (getCurve (0) == doctest::Approx (phazite::TempoChange::maxBend));
    phazite::undo (song);
    CHECK (getCurve (0) == doctest::Approx (0.75f));
    phazite::test::checkSong (song);
}

TEST_CASE ("Time taken out from the song's start gives the first tempo the values of the one that lands on it, one exact undo step")
{
    const auto songPtr = phazite::createSong();
    auto& song = *songPtr;
    phazite::addTempoChange (song, phazite::test::at (4.0), 100.0);
    phazite::addTempoChange (song, phazite::test::at (8.0), 140.0);
    phazite::setTempoCurve (song, 2, phazite::tempoRamp);
    phazite::addTempoChange (song, phazite::test::at (12.0), 160.0);
    phazite::setTimeSignatureChanges (song, { { phazite::BeatPosition(), { 4, 4 } }, { phazite::test::at (8.0), { 3, 4 } } });
    song.getHistory().clear();
    phazite::test::UndoCheck undo (song);

    undo.check ("Remove Time",
                [&]
                {
                    const phazite::UndoStep step (song, "Remove Time");
                    phazite::removeTempoMapTime (song, { phazite::test::at (0.0), phazite::test::at (8.0) });
                });

    // The tempo at 8, at the range's end, landed on the start: the first took its bpm and its ramp; the one in the range went;
    // the one after moved back. And the same of the time signatures.
    const auto tempos = phazite::getTempoChanges (song);
    REQUIRE (tempos.size() == 2);
    CHECK (tempos[0].beat == phazite::BeatPosition());
    CHECK (tempos[0].bpm == doctest::Approx (140.0));
    CHECK (juce::exactlyEqual (tempos[0].curve, phazite::tempoRamp));
    CHECK (tempos[1].beat == phazite::test::at (4.0));
    CHECK (tempos[1].bpm == doctest::Approx (160.0));
    const auto signatures = phazite::getTimeSignatureChanges (song);
    REQUIRE (signatures.size() == 1);
    CHECK (signatures[0].signature == phazite::TimeSignature { 3, 4 });

    undo.walkBackAndForth();
    phazite::test::checkSong (song);
}
