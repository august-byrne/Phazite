// SPDX-License-Identifier: AGPL-3.0-or-later
// The long run: two songs played through Phazite's engine block by block, as the audio device plays them, for an hour of
// music between them, each while it is edited as a user edits it, from a sequence of edits drawn from a fixed seed (notes,
// clips, values set by hand, effects added and removed, Undo and Redo, the loop and the tempo changed, the playhead moved,
// a save now and then): the busy song of eight tracks of Phazite's instruments (BenchmarkSong.h), then a song of other
// kinds (audio clips at the engine's rate and at another, a clip stretched along a tempo map that ramps, the tests'
// plug-in in its helper, a container of two chains). Along the way it checks that nothing allocates or frees on the audio
// thread (where AudioThreadMonitor.h counts: Windows Debug and Linux builds), that the process's memory doesn't grow past an
// allowance, that what plays stays finite and within reason, and that the song's IDs stay whole (SongIDs.h); at the end,
// that the song saved and opened again is the same song. Under linux-asan and linux-tsan the same run is watched by the
// sanitizers.
//
// ctest skips it. Run it with
//   phazite_tests --test-suite=long-run --no-skip
// PHAZITE_LONG_RUN_SECONDS sets how much music it plays (3600 unless set: 60 tries it quickly), and PHAZITE_LONG_RUN_SEED
// the seed of its edits (1 unless set). The nightly workflow (.github/workflows/nightly.yml) runs it.
#include "AudioThreadMonitor.h"
#include "BenchmarkSong.h"
#include "EnginePlayback.h"
#include "ProcessMemory.h"
#include "SongIDs.h"
#include "TestClips.h"
#include "TestEngine.h"
#include "TestHelpers.h"
#include "TestPlugin.h"
#include "TestSong.h"
#include "TestTracks.h"
#include "UiTestHelpers.h"
#include "devices/delay/Delay.h"
#include "devices/dynamics/Compressor.h"
#include "devices/eq/Equalizer.h"
#include "devices/filter/FilterEffect.h"
#include "devices/fm/FmSynth.h"
#include "devices/synth/Synth.h"
#include "model/arrangement/AudioClipModel.h"
#include "model/arrangement/PlaylistModel.h"
#include "model/base/TempoValues.h"
#include "model/base/internal/SongText.h"
#include "model/commands/internal/Undo.h"
#include "model/mixer/ContainerModel.h"
#include "model/mixer/MixerModel.h"
#include "model/notes/NotesModel.h"
#include "model/project/internal/Project.h"
#include "model/project/internal/ProjectContext.h"
#include "model/transport/internal/Loop.h"
#include "model/transport/internal/Playhead.h"
#include "model/transport/internal/Tempo.h"
#include "player/playback/internal/PlaybackHost.h"
#include "player/transport/internal/Playback.h"

#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <string>
#include <vector>

using phazite::test::at;
using phazite::test::lasting;

namespace
{
namespace dev = phazite::devices;

double getSetting (const char* name, double otherwise)
{
    const auto value = juce::SystemStats::getEnvironmentVariable (name, {});
    return value.isNotEmpty() ? value.getDoubleValue() : otherwise;
}

phazite::Song& getSong (phazite::test::TestSong& s)
{
    auto* song = phazite::findSong (s.context);
    REQUIRE (song != nullptr);
    return *song;
}

juce::String getSongText (const phazite::Song& song)
{
    juce::MemoryOutputStream text;
    phazite::writeProjectText (text, phazite::test::copyWholeSong (song));
    return text.toString();
}

// Where two texts first differ, by line, for a failure's message: the whole of a song is too long to read.
juce::String describeFirstDifference (const juce::String& a, const juce::String& b)
{
    const auto linesOfA = juce::StringArray::fromLines (a), linesOfB = juce::StringArray::fromLines (b);

    for (int i = 0; i < std::max (linesOfA.size(), linesOfB.size()); ++i)
        if (linesOfA[i] != linesOfB[i])
            return "line " + juce::String (i + 1) + ": \"" + linesOfA[i].trim() + "\" before, \"" + linesOfB[i].trim() + "\" after";

    return "none";
}

juce::String megabytes (std::int64_t bytes)
{
    return juce::String ((double) bytes / (1024.0 * 1024.0), 1) + " MB";
}

// The memory the process may gain after the run has warmed up: its undo history keeps every edit (up to the 1000 steps that
// a song keeps by default: Song.h), and the sanitizers keep freed memory aside for a while (AddressSanitizer's quarantine,
// 256 MB by default) and hold their own records of what the program did.
#if defined(__SANITIZE_ADDRESS__) || defined(__SANITIZE_THREAD__)
constexpr std::int64_t memoryAllowance = 512LL * 1024 * 1024;
#elif defined(__has_feature)
#if __has_feature(address_sanitizer) || __has_feature(thread_sanitizer)
constexpr std::int64_t memoryAllowance = 512LL * 1024 * 1024;
#else
constexpr std::int64_t memoryAllowance = 64LL * 1024 * 1024;
#endif
#else
constexpr std::int64_t memoryAllowance = 64LL * 1024 * 1024;
#endif
constexpr std::int64_t memoryPerEdit = 16LL * 1024; // what each edit's undo step may keep, at most, on average

constexpr double rate = 48000.0;
constexpr int blockSize = 256;

// A parameter of one of a song's devices, which the edits set anywhere in its range.
struct Knob
{
    phazite::DeviceID device {};
    juce::String id {};
    float minimum = 0.0f, maximum = 1.0f;
};

// What the edits of a song reach: the tracks that play notes, each with the clip of its notes, which they change and move,
// and a knob of one of its devices, which they turn; the effects they add go on those tracks too.
struct EditedSong
{
    std::vector<phazite::TrackID> tracks;
    std::vector<phazite::ClipID> clips; // a MIDI clip on each track, in their order
    std::vector<Knob> knobs;            // one on each track, in their order
};

// The compressor's first parameter, anywhere in its range.
Knob getCompressorKnob (phazite::DeviceID compressor)
{
    const auto& parameter = dev::Compressor::info.parameters.front();
    return { compressor, juce::String (std::string (parameter.id)), parameter.minimum, parameter.maximum };
}

// The benchmark song of eight tracks (BenchmarkSong.h), busy: a Synth, an FM synth, a Drum Sampler and a Sampler twice
// over, each through an EQ and a compressor (whose knob the edits turn), sends to a reverb and a delay, buses, automation.
EditedSong buildBusySong (phazite::test::TestSong& s)
{
    const auto built = phazite::test::buildBenchmarkSong (s, 8, 32.0);
    EditedSong edited { built.tracks, built.clips, {} };

    for (const auto track : built.tracks)
        edited.knobs.push_back (getCompressorKnob (phazite::getEffects (s.context, track)[1].id));

    return edited;
}

// A song of other kinds, at 48 kHz: audio clips of a sound file at that rate and of one at 44.1 kHz, and a loop of clicks
// made at 120 BPM stretched to follow a tempo map that ramps from 100 BPM up to 140 and holds, then jumps to 120; a Synth
// through the tests' plug-in in its helper (whose gain the edits turn) and a compressor; and an FM synth's bass through a
// container of two chains, an EQ in one and a delay in the other, and a compressor (whose knob the edits turn).
EditedSong buildRichSong (phazite::test::TestSong& s)
{
    auto& song = getSong (s);
    EditedSong edited;

    // The tempo map, which the clips' beats below follow.
    phazite::takeTempoChanges (song,
                               { { phazite::BeatPosition::fromBeats (0.0), 100.0, phazite::tempoRamp },
                                 { phazite::BeatPosition::fromBeats (16.0), 140.0, phazite::tempoJump },
                                 { phazite::BeatPosition::fromBeats (24.0), 120.0, phazite::tempoRamp } },
                               phazite::BeatPosition());

    const auto keys = s.firstTrack;
    s.rename (keys, "Keys");
    s.setInstrument (keys, dev::Synth::typeID);
    const auto plugin = s.addEffect (keys, "PhaziteTestEffect");
    s.addEffect (keys, dev::Compressor::typeID);
    const auto chords = s.addMidiClip (keys, 0.0, 32.0);

    for (int beat = 0; beat < 32; ++beat)
        s.addChord (chords, { 60 + beat % 3, 64, 67 }, beat, 0.75);

    edited.tracks.push_back (keys);
    edited.clips.push_back (chords);
    edited.knobs.push_back ({ plugin, phazite::test::TestPlugin::gainID, 0.25f, 1.0f });

    const auto bass = s.addTrack ("Bass");
    s.setInstrument (bass, dev::FmSynth::typeID);
    const auto container = phazite::addContainer (s.context, bass);
    REQUIRE (phazite::addChain (s.context, container).isValid());
    const auto chains = phazite::getChains (s.context, container);
    REQUIRE (chains.size() == 2);
    phazite::addEffectToChain (s.context, chains[0].id, s.findDeviceType (dev::Equalizer::typeID));
    phazite::addEffectToChain (s.context, chains[1].id, s.findDeviceType (dev::Delay::typeID));
    const auto compressor = s.addEffect (bass, dev::Compressor::typeID);
    const auto line = s.addMidiClip (bass, 0.0, 32.0);

    for (int eighth = 0; eighth < 64; ++eighth)
        s.addNote (line, 36 + (eighth % 8 == 6 ? 7 : 0), eighth * 0.5, 0.4);

    edited.tracks.push_back (bass);
    edited.clips.push_back (line);
    edited.knobs.push_back (getCompressorKnob (compressor));

    // The audio: a tone at the engine's rate twice, one at 44.1 kHz, and the clicks, stretched along the tempo map.
    const auto sounds = s.getSoundsFolder();
    const auto atRate = phazite::test::writeSound (sounds.getChildFile ("Tone at the engine's rate.wav"), 6.0, 330.0, 0.2f);
    phazite::test::writeWavRate (atRate, (std::uint32_t) rate);
    const auto tones = s.addTrack ("Tones");
    s.addAudioClip (tones, atRate, 0.0);
    s.addAudioClip (tones, atRate, 16.0);
    s.addAudioClip (s.addTrack ("Tone"), phazite::test::writeSound (sounds.getChildFile ("Tone at another rate.wav"), 12.0, 440.0, 0.2f),
                    4.0);
    const auto clicks = s.addAudioClip (s.addTrack ("Clicks"), phazite::test::writeClicks (sounds, 16, 120.0), 0.0);
    const auto info = phazite::getAudioClip (s.context, clicks);
    REQUIRE (info.has_value());
    REQUIRE (info->followsTempo);
    s.waitForClipRenders();
    s.waitForPlugins();

    song.getHistory().clear();
    phazite::test::dispatchPendingMessages();
    return edited;
}

// How a song's run went, for the case's message.
juce::String describeRun (double secondsPlayed, int blocks, double elapsed, int edits, int undos, int redos, int saves, float peak,
                          const juce::String& memoryReport, std::int64_t mostMemory)
{
    return "played " + juce::String (secondsPlayed, 1) + " s of music in " + juce::String (blocks) + " blocks, in "
           + juce::String (elapsed, 1) + " s (" + juce::String (secondsPlayed / elapsed, 2) + " times as fast as it plays); "
           + juce::String (edits) + " edits (" + juce::String (undos) + " Undo, " + juce::String (redos) + " Redo), " + juce::String (saves)
           + " saves; peak " + juce::String (juce::Decibels::gainToDecibels (peak), 1)
           + " dBFS; the process's memory at each tenth: " + memoryReport + "(the most " + megabytes (mostMemory) + ")";
}

// A song played block by block for so many seconds of music, looped, while edits drawn from a seed change it, checked as it
// goes and saved and opened again at the end (the file's comment says what is checked). Its message says how it went.
void playWhileEditing (phazite::test::TestSong& s, const EditedSong& edited, double secondsOfMusic, juce::int64 seed,
                       const juce::String& name)
{
    constexpr int blocksPerEdit = 375; // an edit every two seconds of music
    constexpr int editsPerSave = 60;   // a save every two minutes
    constexpr int checkpoints = 10;

    INFO ("the " << name.toStdString());
    auto& song = getSong (s);
    s.saveWithPluginStates();

    // On a device at 48 kHz in blocks of up to 256 samples, which the run plays itself.
    phazite::test::EnginePlayback device (phazite::test::EnginePlayback::Input::silence, phazite::test::EnginePlayback::Timing::realTime,
                                          rate, blockSize);
    auto& engine = phazite::getPlaybackHost (phazite::test::getEngineContext()).getEngine();
    phazite::loopSong (song);
    phazite::playOrStop (song);
    phazite::test::dispatchPendingMessages();
    REQUIRE (phazite::isSongPlaying (song));

    juce::Random random (seed);
    std::vector<phazite::DeviceID> added; // effects the run added, which it removes again
    int edits = 0, saves = 0, undos = 0, redos = 0;
    juce::StringArray editsMade; // the last few, for a failure's message

    // One of the edits, drawn from the seed.
    const auto edit = [&]
    {
        const auto index = (size_t) random.nextInt ((int) edited.tracks.size());
        const auto track = edited.tracks[index];
        const auto clip = edited.clips[index];
        juce::String what;

        switch (random.nextInt (12))
        {
            case 0:
                what = "a note added";
                phazite::addNote (s.context, clip, 48 + random.nextInt (36), at (random.nextInt (128) * 0.25), lasting (0.25), 100);
                break;

            case 1:
                if (const auto notes = phazite::getNotes (s.context, { clip }); ! notes.empty())
                {
                    what = "a note deleted";
                    phazite::deleteNotes (s.context, { notes[(size_t) random.nextInt ((int) notes.size())].getRef() });
                }

                break;

            case 2:
                what = "a clip moved";
                phazite::moveClip (s.context, clip, at (random.nextInt (5) * 1.0), track);
                break;

            case 3:
                what = "a track's volume set";
                s.setVolume (track, -24.0f + 24.0f * random.nextFloat());
                break;

            case 4:
            {
                const auto& knob = edited.knobs[index];
                what = "a device's parameter set";
                s.setParameter (knob.device, knob.id, knob.minimum + (knob.maximum - knob.minimum) * random.nextFloat());
                break;
            }

            case 5:
                if (added.size() < 16)
                {
                    const char* types[] = { dev::Delay::typeID, dev::Equalizer::typeID, dev::FilterEffect::typeID };
                    what = "an effect added";
                    added.push_back (s.addEffect (track, types[random.nextInt (3)]));
                }

                break;

            case 6:
                if (! added.empty())
                {
                    const auto effect = added.back();
                    added.pop_back();

                    // One that an Undo took away already is gone.
                    if (phazite::getDeviceChannel (s.context, effect).has_value())
                    {
                        what = "an effect removed";
                        phazite::removeDevice (s.context, effect);
                    }
                }

                break;

            case 7:
                what = "Undo";
                phazite::undo (song);
                ++undos;
                break;

            case 8:
                what = "Redo";
                phazite::redo (song);
                ++redos;
                break;

            case 9:
            {
                const auto start = random.nextInt (16) * 1.0;
                what = "the loop changed";
                phazite::loopBeatRange (song, start, start + 4.0 + random.nextInt (16));
                break;
            }

            case 10:
                what = "the tempo changed";
                s.setTempo (90.0 + random.nextInt (70));
                break;

            default:
                what = "the playhead moved";
                phazite::movePlayhead (song, at (random.nextInt (32) * 1.0));
                break;
        }

        if (++edits % editsPerSave == 0)
        {
            what << ", and the project saved";
            s.saveWithPluginStates();
            ++saves;
        }

        editsMade.add (what);

        if (editsMade.size() > 8)
            editsMade.remove (0);

        // Whatever the edit did to the transport (an Undo of the loop's change), it plays on.
        phazite::test::dispatchPendingMessages();

        if (! phazite::isSongPlaying (song))
            phazite::playOrStop (song);
    };

    const auto totalSamples = (std::int64_t) (secondsOfMusic * rate);
    const auto checkpointSamples = totalSamples / checkpoints;
    std::int64_t played = 0;
    int blocks = 0, blocksSinceEdit = 0;
    float peak = 0.0f;
    std::int64_t memoryAfterWarmUp = 0, mostMemory = 0;
    int editsAfterWarmUp = 0;
    juce::String memoryReport;
    juce::AudioBuffer<float> output (2, blockSize), input (2, blockSize);
    input.clear();

    phazite::test::AudioThreadMonitor::reset();
    const auto started = std::chrono::steady_clock::now();

    for (int checkpoint = 1; checkpoint <= checkpoints; ++checkpoint)
    {
        for (; played < checkpointSamples * checkpoint; ++blocks)
        {
            // Mostly whole blocks, and now and then a shorter one, as some devices give.
            const auto length = random.nextInt (8) == 0 ? 1 + random.nextInt (blockSize) : blockSize;
            const float* inputs[] = { input.getReadPointer (0), input.getReadPointer (1) };
            float* channels[] = { output.getWritePointer (0), output.getWritePointer (1) };

            {
                const phazite::test::AudioThreadMonitor::ScopedAudioThread audioThread;
                engine.process (inputs, 2, channels, 2, length);
            }

            for (int channel = 0; channel < 2; ++channel)
            {
                for (int i = 0; i < length; ++i)
                {
                    const auto sample = output.getSample (channel, i);

                    if (! std::isfinite (sample))
                    {
                        INFO ("the last edits: " << editsMade.joinIntoString ("; ").toStdString());
                        FAIL ("a sample that isn't a number, at " << played + i << " samples");
                    }

                    peak = std::max (peak, std::abs (sample));
                }
            }

            played += length;

            if (const auto counts = phazite::test::AudioThreadMonitor::getCounts(); counts.allocations + counts.frees > 0)
            {
                INFO ("the last edits: " << editsMade.joinIntoString ("; ").toStdString());
                INFO ("where:\n" << phazite::test::AudioThreadMonitor::describeCallSites().joinIntoString ("\n").toStdString());
                FAIL ("the audio thread allocated " << counts.allocations << " times and freed " << counts.frees << " times, in block "
                                                    << blocks);
            }

            // The message thread's work meanwhile (what the engine let go of, files read), and an edit now and then.
            if (blocks % 16 == 0)
                phazite::test::dispatchPendingMessages();

            if (++blocksSinceEdit >= blocksPerEdit)
            {
                blocksSinceEdit = 0;
                edit();

                // Every few seconds of music, the order of its tracks the song keeps held to one made afresh (the checks of
                // each ask are off in the long run).
                if (edits % 3 == 0)
                {
                    INFO ("the last edits: " << editsMade.joinIntoString ("; ").toStdString());
                    REQUIRE (phazite::test::holdsExactTrackOrder (song));
                }
            }
        }

        // At each tenth of the run: the song whole, and the process's memory.
        phazite::test::checkIDs (song);
        const auto memory = phazite::test::getProcessMemoryBytes();
        memoryReport << megabytes (memory) << " ";

        if (checkpoint == 1)
        {
            memoryAfterWarmUp = memory;
            editsAfterWarmUp = edits;
        }

        mostMemory = std::max (mostMemory, memory);
        const auto allowed = memoryAllowance + memoryPerEdit * (edits - editsAfterWarmUp);
        INFO ("the process's memory at each tenth: " << memoryReport.toStdString());
        CHECK (memory - memoryAfterWarmUp <= allowed);
    }

    const auto elapsed = std::chrono::duration<double> (std::chrono::steady_clock::now() - started).count();
    phazite::stopAndReturn (song);
    phazite::test::dispatchPendingMessages();

    // Loud, but never wild: nothing past +24 dBFS.
    CHECK (peak > 0.001f);
    CHECK (peak < 16.0f);

    // Saved and opened again, the same song: from its start, where a project opens (Project.cpp: open()).
    phazite::movePlayhead (song, at (0.0));
    s.saveWithPluginStates();
    const auto before = getSongText (song);
    s.reopen();
    const auto after = getSongText (getSong (s));
    INFO ("the first line that differs: " << describeFirstDifference (before, after).toStdString());
    CHECK (after == before);
    phazite::test::checkIDs (getSong (s));

    MESSAGE ("The " << name << ": "
                    << describeRun ((double) played / rate, blocks, elapsed, edits, undos, redos, saves, peak, memoryReport, mostMemory));
}
} // namespace

TEST_CASE ("Long run: an hour of music played block by block while the song is edited" * doctest::test_suite ("long-run") * doctest::skip())
{
    // Half of the music each: the busy song of eight tracks, then the song of other kinds.
    const auto secondsOfMusic = getSetting ("PHAZITE_LONG_RUN_SECONDS", 3600.0);
    const auto seed = (juce::int64) getSetting ("PHAZITE_LONG_RUN_SEED", 1.0);
    REQUIRE (secondsOfMusic > 0.0);

    {
        phazite::test::TestSong s;
        const auto edited = buildBusySong (s);
        playWhileEditing (s, edited, secondsOfMusic / 2.0, seed, "busy song");
    }

    {
        const phazite::test::TestPlugin plugin; // before the song that holds one, and gone after it
        phazite::test::TestSong s;
        const auto edited = buildRichSong (s);
        playWhileEditing (s, edited, secondsOfMusic / 2.0, seed, "song of other kinds");
    }

    MESSAGE ((phazite::test::AudioThreadMonitor::isAvailable() ? "Nothing allocated on the audio thread"
                                                               : "Allocations not counted in this build"));
}
