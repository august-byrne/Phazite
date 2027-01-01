// SPDX-License-Identifier: AGPL-3.0-or-later
// A version's bounce, and hearing it in place of the song (docs/design/versions.md: Bounces and hearing them; step V3): a bounce
// made as Export Song renders the song, deleted with the room it took, and heard through Phazite's engine as the app plays
// the song, a block at a time: at once, on the same beat, and as loud as the song.
#include "EnginePlayback.h"
#include "RealTimePlayback.h"
#include "TestPlugin.h"
#include "TestSong.h"
#include "engine/nodes/LoudnessMeter.h"
#include "model/commands/CommandRegistry.h"
#include "model/mixer/MixerModel.h"
#include "model/project/internal/Project.h"
#include "model/project/internal/ProjectContext.h"
#include "model/transport/internal/Playhead.h"
#include "model/versions/VersionsModel.h"
#include "model/versions/internal/VersionHistory.h"
#include "player/playback/internal/PlaybackSession.h"
#include "player/project/Export.h"
#include "player/project/internal/Export.h"
#include "player/transport/internal/Playback.h"
#include "player/transport/internal/Recording.h"

#include <juce_audio_formats/juce_audio_formats.h>

namespace
{
using namespace phazite::test;

// Whether a commit, by its id, has its bounce.
bool hasBounceOf (const phazite::ProjectContext& context, const juce::String& id)
{
    for (const auto& version : phazite::getVersions (context))
        if (version.id == id)
            return version.hasBounce;

    return false;
}

juce::String keepVersion (phazite::ProjectContext& context, const juce::String& name)
{
    REQUIRE (waitForVersionHistory (context));
    phazite::setVersionDraft (context, name, {});
    std::optional<juce::Result> result;
    REQUIRE (phazite::saveVersion (context, [&result] (juce::Result r) { result = r; }));
    REQUIRE (dispatchMessagesUntil ([&result] { return result.has_value(); }, versionHistoryTimeout));
    REQUIRE (result->wasOk());
    REQUIRE (waitForVersionHistory (context));
    return phazite::getLastVersion (context)->id;
}

// Bounce, as the command runs it in its host, waited for: it must work.
void bounce (TestSong& s, const juce::String& version)
{
    phazite::bounceVersion (s.context, version, s.renders);
    REQUIRE (dispatchMessagesUntil ([&s] { return ! s.renders.finished.isEmpty(); }));
    INFO (s.renders.finished.joinIntoString ("\n").toStdString());
    REQUIRE (s.renders.finished[s.renders.finished.size() - 1].endsWith (": ok"));
    s.renders.finished.clear();
    REQUIRE (waitForVersionHistory (s.context));
}

// A hit at the start of each beat at 120 BPM, a burst of 64 samples, for so many seconds: a file at 44.1 kHz whose name
// doesn't follow the song's tempo.
juce::File writeHits (const juce::File& file, double seconds, float level)
{
    constexpr double rate = 44100.0;
    constexpr int beat = 22050;
    juce::AudioBuffer<float> buffer (1, (int) (seconds * rate));
    buffer.clear();

    for (int start = 0; start < buffer.getNumSamples(); start += beat)
        for (int i = start; i < std::min (start + 64, buffer.getNumSamples()); ++i)
            buffer.setSample (0, i, level);

    file.getParentDirectory().createDirectory();
    file.deleteFile();
    std::unique_ptr<juce::OutputStream> stream = std::make_unique<juce::FileOutputStream> (file);

    if (auto writer = juce::WavAudioFormat().createWriterFor (
            stream, juce::AudioFormatWriterOptions {}.withSampleRate (rate).withNumChannels (1).withBitsPerSample (24)))
        writer->writeFromAudioSampleBuffer (buffer, 0, buffer.getNumSamples());

    return file;
}

// Where each hit starts in what was played: the first sample over a level after a stretch of silence.
std::vector<int> findHits (const juce::AudioBuffer<float>& audio)
{
    std::vector<int> hits;
    auto quietFor = 1000;

    for (int i = 0; i < audio.getNumSamples(); ++i)
    {
        const auto loud = std::abs (audio.getSample (0, i)) > 0.01f;

        if (loud && quietFor >= 1000)
            hits.push_back (i);

        quietFor = loud ? 0 : quietFor + 1;
    }

    return hits;
}

juce::AudioBuffer<float> join (std::initializer_list<const juce::AudioBuffer<float>*> parts)
{
    auto length = 0;

    for (const auto* part : parts)
        length += part->getNumSamples();

    juce::AudioBuffer<float> all (2, length);
    auto at = 0;

    for (const auto* part : parts)
    {
        for (int channel = 0; channel < 2; ++channel)
            all.copyFrom (channel, at, *part, channel, 0, part->getNumSamples());

        at += part->getNumSamples();
    }

    return all;
}

// A file's audio, whole, on two channels.
juce::AudioBuffer<float> readAudio (const juce::File& file)
{
    juce::AudioFormatManager formats;
    formats.registerBasicFormats();
    const std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (file));
    REQUIRE (reader != nullptr);
    juce::AudioBuffer<float> audio (2, (int) reader->lengthInSamples);
    reader->read (&audio, 0, audio.getNumSamples(), 0, true, true);
    return audio;
}

// The largest step from one sample to the next in what was played, on its first channel.
float findLargestStep (const juce::AudioBuffer<float>& audio)
{
    auto largest = 0.0f;

    for (int i = 1; i < audio.getNumSamples(); ++i)
        largest = std::max (largest, std::abs (audio.getSample (0, i) - audio.getSample (0, i - 1)));

    return largest;
}

// The integrated loudness of a stretch of what was played, in LUFS.
float measureLoudness (const juce::AudioBuffer<float>& audio, int start, int length)
{
    phazite::engine::LoudnessMeter meter;
    meter.prepare (EnginePlayback::sampleRate, 512);

    for (int done = 0; done < length; done += 512)
    {
        const auto count = std::min (512, length - done);
        const float* channels[] = { audio.getReadPointer (0, start + done), audio.getReadPointer (1, start + done) };
        meter.process (channels, 2, count);
    }

    return meter.getReadings().integrated.value_or (-100.0f);
}
} // namespace

TEST_CASE ("Bounce renders the version the song is now, once, as Export Song does, and Delete Bounce frees its room")
{
    TestSong s;
    TemporaryFolder sounds;
    const auto track = s.addTrack ("Hits");
    s.addAudioClip (track, writeHits (sounds.folder.getChildFile ("Hits.wav"), 4.0, 0.5f), 0.0);
    const auto first = keepVersion (s.context, "First");
    CHECK (phazite::getVersionsRoom (s.context).bounces == 0);
    CHECK (phazite::getVersionsRoom (s.context).songs > 0);
    REQUIRE (phazite::canBounce (s.context, first));
    bounce (s, first);

    CHECK (phazite::getLastVersion (s.context)->hasBounce);
    CHECK_FALSE (phazite::canBounce (s.context, first)); // once
    const auto file = phazite::getVersionHistory (s.context)->getBounceFile (first);
    REQUIRE (file.existsAsFile());
    CHECK (phazite::getVersionsRoom (s.context).bounces == file.getSize());

    // FLAC of 16 bits, at the rate the song plays at, from the song's start to its end and its tails.
    {
        juce::AudioFormatManager formats;
        formats.registerBasicFormats();
        const std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (file));
        REQUIRE (reader != nullptr);
        CHECK (reader->getFormatName() == "FLAC file");
        CHECK (reader->bitsPerSample == 16);
        CHECK (juce::exactlyEqual (reader->sampleRate, phazite::getSession (s.context)->getEngine().getSampleRate()));
        CHECK (reader->lengthInSamples >= (juce::int64) std::lround (4.0 * reader->sampleRate));
    }

    // Once the song changed, a version is bounced from its own song (an old version's bounce, below); one with a bounce, not
    // again.
    s.setVolume (track, -3.0f); // a version records a change: one of none isn't written
    const auto second = keepVersion (s.context, "Second");
    CHECK (phazite::canBounce (s.context, second));
    s.setVolume (track, -12.0f);
    CHECK (phazite::canBounce (s.context, second));
    CHECK_FALSE (phazite::canBounce (s.context, first));

    // Delete Bounce: its file, and the room it took, go; the version stays.
    REQUIRE (phazite::deleteBounce (s.context, first));
    CHECK (dispatchMessagesUntil ([&file] { return ! file.existsAsFile(); }));
    CHECK (phazite::getVersionsRoom (s.context).bounces == 0);
    REQUIRE (phazite::getVersions (s.context).size() == 3); // and the initial commit
    CHECK_FALSE (hasBounceOf (s.context, first));
}

TEST_CASE ("An old version's bounce is its song alone, rendered in the background with plug-ins of its own, as an export of it")
{
    TestPlugin plugin; // before the songs that hold it
    TestSong s;
    TemporaryFolder sounds;
    const auto track = s.addTrack ("Hits");
    s.addAudioClip (track, writeHits (sounds.folder.getChildFile ("Hits.wav"), 4.0, 0.5f), 0.0);
    const auto effect = TestPlugin::add (*phazite::findSong (s.context), track);
    s.setParameter (effect, TestPlugin::gainID, 0.25f);
    const auto quiet = keepVersion (s.context, "Quiet");
    phazite::removeDevice (s.context, effect);
    keepVersion (s.context, "Loud");

    // While the song plays on, the session keeping its plug-ins: the old version's own, in their helper.
    phazite::playOrStop (*phazite::findSong (s.context));
    REQUIRE (phazite::canBounce (s.context, quiet));
    REQUIRE (phazite::startBackgroundBounce (s.context, quiet));
    CHECK (phazite::getBounceProgress (s.context, quiet).has_value());
    CHECK (phazite::isSongPlaying (*phazite::findSong (s.context)));
    CHECK_FALSE (phazite::getSession (s.context)->isLentToRender());
    CHECK_FALSE (phazite::canBounce (s.context, phazite::getLastVersion (s.context)->id)); // one at a time

    REQUIRE (dispatchMessagesUntil ([&s, &quiet] { return hasBounceOf (s.context, quiet); }));
    CHECK (phazite::getBounceProblem (s.context).isEmpty());
    CHECK_FALSE (phazite::getBounceProgress (s.context, quiet).has_value());
    CHECK (phazite::isSongPlaying (*phazite::findSong (s.context)));
    phazite::stopAndReturn (*phazite::findSong (s.context));

    // The same as an export of that version's song, brought back, written as a bounce is.
    REQUIRE (phazite::test::finished (s.context, [&] { return phazite::bringBackVersion (s.context, quiet); }));
    s.waitForPlugins(); // its plug-in, back, loads in the background
    phazite::ExportSettings settings;
    settings.format = phazite::ExportSettings::Format::flac;
    settings.bitDepth = 16;
    settings.sampleRate = phazite::getSession (s.context)->getEngine().getSampleRate();
    const auto exported = sounds.folder.getChildFile ("Quiet.flac");
    std::optional<phazite::ExportReport> report;
    const auto exporting = phazite::startExport (*phazite::findSong (s.context), exported, settings,
                                                 [&report] (const phazite::ExportReport& r) { report = r; });
    REQUIRE (dispatchMessagesUntil ([&report] { return report.has_value(); }));
    REQUIRE (report->result.wasOk());

    const auto bounced = readAudio (phazite::getVersionHistory (s.context)->getBounceFile (quiet)), wanted = readAudio (exported);
    REQUIRE (bounced.getNumSamples() == wanted.getNumSamples());
    CHECK (bounced.getMagnitude (0, 0, bounced.getNumSamples()) > 0.01f); // through the plug-in at its gain, as the export

    for (int channel = 0; channel < 2; ++channel)
    {
        auto differs = 0;

        for (int i = 0; i < bounced.getNumSamples(); ++i)
            differs += juce::exactlyEqual (bounced.getSample (channel, i), wanted.getSample (channel, i)) ? 0 : 1;

        CHECK (differs == 0);
    }
}

TEST_CASE ("The song plays in real time while an old version renders in the background, no block held up")
{
    TestSong s;
    TemporaryFolder sounds;
    const auto track = s.addTrack ("Hits");
    s.addAudioClip (track, writeHits (sounds.folder.getChildFile ("Hits.wav"), 90.0, 0.5f), 0.0);
    const auto old = keepVersion (s.context, "Old");
    s.setVolume (track, -6.0f);
    keepVersion (s.context, "New");

    RealTimePlayback playback;
    auto& engine = phazite::getSession (s.context)->getEngine();
    phazite::playOrStop (*phazite::findSong (s.context));
    REQUIRE (playback.waitForBlocks (RealTimePlayback::blocksFor (0.3))); // playing
    engine.takeBlockTimes();                                              // from here on
    playback.takeLongestCall();

    REQUIRE (phazite::startBackgroundBounce (s.context, old));

    // A second and a half of the song played while it renders, or until the render is done if it ends sooner (an optimised
    // build renders the song faster than it plays: CI's windows-release did, 2026-11-06), and at least a quarter of a
    // second of it whatever: counted in the blocks the device played, not by the clock, so that a loaded machine, which
    // plays them later, plays as many (known bug 139: a full run saw no block played in its window).
    const auto start = playback.getBlocksPlayed();
    REQUIRE (dispatchMessagesUntil (
        [&]
        {
            const auto played = playback.getBlocksPlayed() - start;
            return played >= RealTimePlayback::blocksFor (1.5)
                   || (played >= RealTimePlayback::blocksFor (0.25) && hasBounceOf (s.context, old));
        }));
    const auto done = hasBounceOf (s.context, old);
    const auto times = engine.takeBlockTimes();
    const auto longestCall = playback.takeLongestCall();
    INFO ("longest call " << longestCall * 1000.0 << " ms, longest block " << times.longestBlock * 1000.0 << " ms, longest gap "
                          << times.longestGap * 1000.0 << " ms, " << times.late << " late");
    CHECK ((done || phazite::getBounceProgress (s.context, old).has_value())); // rendering all the while, or done

    // Blocks played meanwhile, by the device's count: the engine's longest block is the host's timer's to take too
    // (PlaybackHost::timerCallback()), so it is none where the timer took it just before (CI's linux-release, 2026-11-14).
    CHECK (playback.getBlocksPlayed() - start >= RealTimePlayback::blocksFor (0.25));

    // The render held no block up: each of the device's calls played its block, with whatever it waited on, in less than a
    // block's length. A call that came late was the machine's: CI's windows-debug, running four tests at once, kept the
    // device's thread from a core for 33 ms while no block took a millisecond (2026-11-12), counted as late blocks. That
    // bound is the wall clock's, so this file runs alone in ctest (RUN_SERIAL, CMakeLists.txt).
    CHECK (longestCall < times.blockLength);
    phazite::stopAndReturn (*phazite::findSong (s.context));
    REQUIRE (phazite::deleteBounce (s.context, old)); // stops it
}

TEST_CASE ("No bounce starts while the song records, and one going on in the background stops as recording starts")
{
    TestSong s;
    TemporaryFolder sounds;
    const auto track = s.addTrack ("Hits");
    s.addAudioClip (track, writeHits (sounds.folder.getChildFile ("Hits.wav"), 90.0, 0.5f), 0.0); // long, to be rendering still
    const auto old = keepVersion (s.context, "Old");
    s.setVolume (track, -6.0f);
    keepVersion (s.context, "New");
    auto& song = *phazite::findSong (s.context);
    phazite::getSession (s.context)->setLiveTrack (track); // live MIDI plays it: it can record

    // Recording: none starts.
    phazite::startRecording (song);
    REQUIRE (phazite::isRecording (song));
    CHECK_FALSE (phazite::canBounce (s.context, old));
    phazite::stopRecording (song);
    REQUIRE (phazite::canBounce (s.context, old));

    // One going on stops as recording starts, and says so.
    REQUIRE (phazite::startBackgroundBounce (s.context, old));
    phazite::startRecording (song);
    REQUIRE (phazite::isRecording (song));
    CHECK (dispatchMessagesUntil ([&s, &old] { return ! phazite::getBounceProgress (s.context, old).has_value(); }));
    CHECK (phazite::getBounceProblem (s.context) == "Bouncing \"Old\" stopped for recording.");
    CHECK_FALSE (hasBounceOf (s.context, old));
    phazite::stopRecording (song);

    // Deleting a bounce that renders stops it, leaving nothing.
    REQUIRE (phazite::startBackgroundBounce (s.context, old));
    REQUIRE (phazite::deleteBounce (s.context, old));
    CHECK_FALSE (phazite::getBounceProgress (s.context, old).has_value());
    CHECK_FALSE (phazite::getVersionHistory (s.context)->getBounceFile (old).existsAsFile());
}

TEST_CASE ("Save Version with a bounce bounces the version it saves, in the host, as the box says")
{
    TestSong s;
    TemporaryFolder sounds;
    s.addAudioClip (s.addTrack ("Hits"), writeHits (sounds.folder.getChildFile ("Hits.wav"), 2.0, 0.5f), 0.0);
    phazite::CommandRegistry commands;
    phazite::addVersionCommands (
        commands, s.context, [&s] (std::function<void (bool)> then) { then (s.getProject().save().wasOk()); }, s.renders);
    REQUIRE (waitForVersionHistory (s.context));

    phazite::setBounceWithVersion (s.context, true);
    phazite::setVersionDraft (s.context, "Take one", {});
    REQUIRE (commands.invoke ("version.save"));
    REQUIRE (dispatchMessagesUntil ([&s] { return ! s.renders.finished.isEmpty(); }));
    CHECK (s.renders.finished[0] == "Bouncing \"Take one\": ok");
    CHECK (phazite::getLastVersion (s.context)->hasBounce);

    // The commands on the version selected: Hear It, and Delete Bounce.
    phazite::selectVersion (s.context, phazite::getLastVersion (s.context)->id);
    CHECK (commands.find ("version.hear")->isEnabled());
    CHECK_FALSE (commands.find ("version.bounce")->isEnabled()); // it has one
    REQUIRE (commands.invoke ("version.deleteBounce"));
    CHECK_FALSE (phazite::getLastVersion (s.context)->hasBounce);
    CHECK_FALSE (commands.find ("version.hear")->isEnabled());
}

TEST_CASE ("Hearing a version switches at once while the song plays, and every hit stays on its beat")
{
    TestSong s;
    TemporaryFolder sounds;
    const auto track = s.addTrack ("Hits");
    s.addAudioClip (track, writeHits (sounds.folder.getChildFile ("Hits.wav"), 8.0, 0.5f), 0.0);
    const auto loud = keepVersion (s.context, "Loud");
    bounce (s, loud);
    s.setVolume (track, -12.0f); // the song quieter than the version now

    // The version first, playing from where playback starts; then Now, the song itself; then the version again.
    EnginePlayback playback;
    REQUIRE (phazite::hearVersion (s.context, loud));
    CHECK (phazite::isSongPlaying (*phazite::findSong (s.context)));
    CHECK (phazite::getHeardVersion (s.context) == loud);
    CHECK (phazite::describeHearing (s.context) == "Hearing: Loud");
    EnginePlayback::waitForFiles();
    const auto first = playback.play (1.25);

    REQUIRE (phazite::hearVersion (s.context, {}));
    CHECK (phazite::getHeardVersion (s.context).isEmpty());
    CHECK (phazite::describeHearing (s.context).isEmpty());
    const auto second = playback.play (1.0);

    REQUIRE (phazite::hearVersion (s.context, loud));
    const auto third = playback.play (1.0);

    // A hit every half second, 24,000 samples apart at 48 kHz, through all three, the switches between beats.
    const auto hits = findHits (join ({ &first, &second, &third }));
    REQUIRE (hits.size() == 7);

    for (size_t i = 0; i < hits.size(); ++i)
    {
        INFO ("hit " << i << " at " << hits[i]);
        CHECK (std::abs (hits[i] - (int) i * 24000) <= 4);
    }

    // Playback from another beat: the version from the same beat of its own.
    phazite::stopAndReturn (*phazite::findSong (s.context));
    phazite::movePlayhead (*phazite::findSong (s.context), phazite::BeatPosition::fromBeats (3.0));
    phazite::playOrStop (*phazite::findSong (s.context));
    const auto later = findHits (playback.play (1.2));
    REQUIRE (later.size() >= 2);
    CHECK (later[0] <= 4);
    CHECK (std::abs (later[1] - 24000) <= 4);
}

TEST_CASE ("After a switch, the version and the song are heard within half a LU of each other")
{
    TestSong s;
    TemporaryFolder sounds;
    const auto track = s.addTrack ("Tone");
    s.addAudioClip (track, writeSound (sounds.folder.getChildFile ("Tone.wav"), 10.0, 220.0, 0.5f), 0.0);
    const auto loud = keepVersion (s.context, "Loud");
    bounce (s, loud);
    s.setVolume (track, -9.0f);

    EnginePlayback playback;
    REQUIRE (phazite::hearVersion (s.context, loud));
    EnginePlayback::waitForFiles();
    const auto version = playback.play (3.0);
    REQUIRE (phazite::hearVersion (s.context, {}));
    const auto song = playback.play (3.0);

    // Measured as they play, before their gains, they are 9 LU apart; heard, over the last two seconds of each, as loud.
    const auto* comparison = phazite::getSession (s.context)->getPlayer().getComparisonState();
    REQUIRE (comparison != nullptr);
    REQUIRE (comparison->getSongLoudness().integrated.has_value());
    REQUIRE (comparison->getVersionLoudness().integrated.has_value());
    CHECK (*comparison->getVersionLoudness().integrated - *comparison->getSongLoudness().integrated
           == doctest::Approx (9.0f).epsilon (0.05));

    const auto heardVersion = measureLoudness (version, 48000, 96000), heardSong = measureLoudness (song, 48000, 96000);
    INFO ("version " << heardVersion << " LUFS, song " << heardSong << " LUFS");
    CHECK (std::abs (heardVersion - heardSong) < 0.5f);
}

TEST_CASE ("The song turned down to a quieter version stays so from switch to switch, and an edit brings its own level back")
{
    // Known bug 294: heard again after a version whose bounce is quieter, the song stayed turned down to it, whatever was
    // edited, until another bounce was heard or the project closed.
    TestSong s;
    TemporaryFolder sounds;
    const auto track = s.addTrack ("Tone");
    s.addAudioClip (track, writeSound (sounds.folder.getChildFile ("Tone.wav"), 30.0, 220.0, 0.5f), 0.0);
    s.setVolume (track, -9.0f);
    const auto quiet = keepVersion (s.context, "Quiet");
    bounce (s, quiet);
    s.setVolume (track, 0.0f);
    keepVersion (s.context, "Loud"); // the last version, without a bounce

    // The song alone, before anything is compared with it: its own level, and its largest step between two samples.
    EnginePlayback playback;
    phazite::playOrStop (*phazite::findSong (s.context));
    EnginePlayback::waitForFiles();
    const auto alone = playback.play (2.0);
    const auto ownLevel = measureLoudness (alone, 48000, 48000);
    const auto ownStep = findLargestStep (alone);

    // The version, at its own level, as it is the quieter; and the song, as loud as it, at each switch back to it.
    REQUIRE (phazite::hearVersion (s.context, quiet));
    EnginePlayback::waitForFiles();
    const auto quietLevel = measureLoudness (playback.play (2.0), 48000, 48000);
    CHECK (ownLevel - quietLevel == doctest::Approx (9.0f).epsilon (0.05));

    for (int i = 0; i < 2; ++i)
    {
        REQUIRE (phazite::hearVersion (s.context, {}));
        const auto turnedDown = measureLoudness (playback.play (1.5), 24000, 48000);
        INFO ("switch " << i << ": the song at " << turnedDown << " LUFS, the version at " << quietLevel);
        CHECK (std::abs (turnedDown - quietLevel) < 0.5f);
        REQUIRE (phazite::hearVersion (s.context, quiet));
        playback.play (0.5);
    }

    REQUIRE (phazite::hearVersion (s.context, {}));
    playback.play (0.5);

    // An edit that no sound changes with: the song at its own level again, moving there without a step.
    s.rename (track, "Lead");
    const auto edited = playback.play (1.5);
    CHECK (measureLoudness (edited, 24000, 48000) == doctest::Approx (ownLevel).epsilon (0.005));
    CHECK (findLargestStep (edited) < ownStep * 1.2f);

    // The version stays the one A/B opens; and the song asked for, which is what is heard, isn't turned down for it.
    CHECK (phazite::getCompareVersion (s.context) == quiet);
    REQUIRE (phazite::hearVersion (s.context, {}));
    CHECK (measureLoudness (playback.play (1.5), 24000, 48000) == doctest::Approx (ownLevel).epsilon (0.005));

    // An edit while the version is heard, the same: the song, at its own level.
    REQUIRE (phazite::hearVersion (s.context, quiet));
    playback.play (0.5);
    s.rename (track, "Tone");
    CHECK (phazite::getHeardVersion (s.context).isEmpty());
    const auto editedAgain = playback.play (1.5);
    CHECK (measureLoudness (editedAgain, 24000, 48000) == doctest::Approx (ownLevel).epsilon (0.005));
    CHECK (findLargestStep (editedAgain) < ownStep * 1.2f);
    phazite::stopAndReturn (*phazite::findSong (s.context));
}

TEST_CASE ("A version heard again after an edit is matched with the song as it is now, not as it was before the edit")
{
    TestSong s;
    TemporaryFolder sounds;
    const auto track = s.addTrack ("Tone");
    s.addAudioClip (track, writeSound (sounds.folder.getChildFile ("Tone.wav"), 30.0, 220.0, 0.5f), 0.0);
    s.setVolume (track, -9.0f);
    const auto quiet = keepVersion (s.context, "Quiet");
    bounce (s, quiet);
    s.setVolume (track, 0.0f);

    EnginePlayback playback;
    REQUIRE (phazite::hearVersion (s.context, quiet));
    EnginePlayback::waitForFiles();
    playback.play (6.0);

    // The song 9 LU louder than the version until now, and 3 LU louder from here.
    s.setVolume (track, -6.0f);
    playback.play (1.0);
    REQUIRE (phazite::hearVersion (s.context, quiet));
    const auto version = measureLoudness (playback.play (1.5), 24000, 48000);
    REQUIRE (phazite::hearVersion (s.context, {}));
    const auto song = measureLoudness (playback.play (1.5), 24000, 48000);
    INFO ("version " << version << " LUFS, song " << song << " LUFS");
    CHECK (std::abs (version - song) < 0.5f);
    phazite::stopAndReturn (*phazite::findSong (s.context));
}

TEST_CASE ("A version saved while the song is turned down to an older one brings the song's own level back")
{
    // The version saved is the one A/B compares with from then on: nothing is left to turn the song down for.
    TestSong s;
    TemporaryFolder sounds;
    const auto track = s.addTrack ("Tone");
    s.addAudioClip (track, writeSound (sounds.folder.getChildFile ("Tone.wav"), 30.0, 220.0, 0.5f), 0.0);
    s.setVolume (track, -9.0f);
    const auto quiet = keepVersion (s.context, "Quiet");
    bounce (s, quiet);
    s.setVolume (track, 0.0f);

    EnginePlayback playback;
    phazite::playOrStop (*phazite::findSong (s.context));
    EnginePlayback::waitForFiles();
    const auto ownLevel = measureLoudness (playback.play (2.0), 48000, 48000);
    REQUIRE (phazite::hearVersion (s.context, quiet));
    EnginePlayback::waitForFiles();
    playback.play (2.0);
    REQUIRE (phazite::hearVersion (s.context, {}));
    CHECK (measureLoudness (playback.play (1.5), 24000, 48000) < ownLevel - 8.0f);

    const auto loud = keepVersion (s.context, "Loud");
    CHECK (phazite::getCompareVersion (s.context) == loud);
    CHECK (measureLoudness (playback.play (1.5), 24000, 48000) == doctest::Approx (ownLevel).epsilon (0.005));
    phazite::stopAndReturn (*phazite::findSong (s.context));
}

TEST_CASE ("Stop while a version is heard fades it out over a block, as a switch does, rather than cut it")
{
    TestSong s;
    TemporaryFolder sounds;
    const auto track = s.addTrack ("Tone");
    s.addAudioClip (track, writeSound (sounds.folder.getChildFile ("Tone.wav"), 30.0, 220.0, 0.5f), 0.0);
    const auto version = keepVersion (s.context, "Tone");
    bounce (s, version);

    EnginePlayback playback;
    REQUIRE (phazite::hearVersion (s.context, version));
    EnginePlayback::waitForFiles();
    auto playing = playback.play (1.0);
    const auto ownStep = findLargestStep (playing);
    const auto peak = playing.getMagnitude (0, 0, playing.getNumSamples());

    // Up to a block that ends far from silence, where a cut would show whole.
    REQUIRE (phazite::test::runTimersUntil (
        [&playback, &playing, peak]
        {
            playing = playback.playSamples (EnginePlayback::blockSize);
            return std::abs (playing.getSample (0, EnginePlayback::blockSize - 1)) > 0.8f * peak;
        }));

    phazite::stopAndReturn (*phazite::findSong (s.context));
    const auto stopped = playback.play (0.2);
    CHECK (findLargestStep (join ({ &playing, &stopped })) < ownStep * 1.2f);
    CHECK (stopped.getMagnitude (0, 4800, stopped.getNumSamples() - 4800) == 0.0f);
    CHECK (phazite::getHeardVersion (s.context) == version); // which the next Play plays
}

TEST_CASE ("An edit to the song switches back to it, so that what is heard is what is shown; moving the playhead doesn't")
{
    TestSong s;
    TemporaryFolder sounds;
    const auto track = s.addTrack ("Hits");
    s.addAudioClip (track, writeHits (sounds.folder.getChildFile ("Hits.wav"), 4.0, 0.5f), 0.0);
    const auto first = keepVersion (s.context, "First");
    bounce (s, first);

    REQUIRE (phazite::hearVersion (s.context, first));
    phazite::movePlayhead (*phazite::findSong (s.context), phazite::BeatPosition::fromBeats (2.0));
    CHECK (phazite::getHeardVersion (s.context) == first);

    s.setVolume (track, -3.0f);
    CHECK (phazite::getHeardVersion (s.context).isEmpty());
    CHECK (phazite::describeHearing (s.context).isEmpty());
    CHECK_FALSE (phazite::getSession (s.context)->getPlayer().getComparisonState()->isHearingVersion());

    // A version without a bounce isn't heard.
    const auto second = keepVersion (s.context, "Second");
    CHECK_FALSE (phazite::hearVersion (s.context, second));
    phazite::stopAndReturn (*phazite::findSong (s.context));
}

TEST_CASE ("A/B opens the last version live, without a bounce, and brings the song back exactly at the next press")
{
    TestSong s;
    const auto track = s.addTrack ("Tone");
    s.addAudioClip (track, writeSound (s.getSoundsFolder().getChildFile ("Tone.wav"), 2.0, 440.0, 0.25f), 0.0);
    const auto saved = keepVersion (s.context, "Tone");

    // Nothing to compare while the song is its last version.
    CHECK (phazite::getCompareVersion (s.context) == saved);
    CHECK_FALSE (phazite::canCompare (s.context));

    s.setVolume (track, -6.0f);
    const auto now = phazite::test::copyWholeSong (*phazite::findSong (s.context));
    REQUIRE (phazite::canCompare (s.context));
    CHECK (phazite::describeCompare (s.context).contains ("live"));

    // A press: the version open in the song's place once it is read, nothing bounced; another, Now again, exactly.
    phazite::toggleCompare (s.context);
    REQUIRE (dispatchMessagesUntil ([&s, &saved] { return phazite::getOpenVersion (s.context) == saved; }));
    CHECK_FALSE (phazite::getBounceProgress (s.context, saved).has_value());
    CHECK (phazite::getHeardVersion (s.context).isEmpty());
    CHECK (phazite::describeOpenVersion (s.context).startsWith ("Looking at \"Tone\" ("));
    CHECK (phazite::getCompareVersion (s.context) == saved);

    phazite::toggleCompare (s.context);
    CHECK (phazite::getOpenVersion (s.context).isEmpty());
    CHECK (phazite::test::copyWholeSong (*phazite::findSong (s.context)).isEquivalentTo (now));

    // Again: at once this time, its song kept from the first read.
    phazite::toggleCompare (s.context);
    CHECK (phazite::getOpenVersion (s.context) == saved);
    phazite::toggleCompare (s.context);
    CHECK (phazite::test::copyWholeSong (*phazite::findSong (s.context)).isEquivalentTo (now));
    phazite::stopAndReturn (*phazite::findSong (s.context));
}

TEST_CASE ("A/B, while a version's bounce is heard, hears the song again; nothing bounces by itself")
{
    TestSong s;
    TemporaryFolder sounds;
    const auto track = s.addTrack ("Hits");
    s.addAudioClip (track, writeHits (sounds.folder.getChildFile ("Hits.wav"), 4.0, 0.5f), 0.0);
    const auto first = keepVersion (s.context, "First");
    bounce (s, first);
    s.setVolume (track, -3.0f);
    const auto second = keepVersion (s.context, "Second"); // no bounce
    s.setVolume (track, -6.0f);

    REQUIRE (phazite::hearVersion (s.context, first));
    REQUIRE (phazite::canCompare (s.context));
    phazite::toggleCompare (s.context);
    CHECK (phazite::getHeardVersion (s.context).isEmpty());
    CHECK (phazite::getOpenVersion (s.context).isEmpty());

    // Hear It on a version without a bounce: greyed, nothing started.
    phazite::selectVersion (s.context, second);
    CHECK_FALSE (phazite::canHearSelected (s.context));
    CHECK (phazite::describeHearSelected (s.context) == "Hear It (No bounce: Open Version plays it live)");
    phazite::hearSelectedVersion (s.context);
    CHECK_FALSE (phazite::getBounceProgress (s.context, second).has_value());
    phazite::stopAndReturn (*phazite::findSong (s.context));
}
