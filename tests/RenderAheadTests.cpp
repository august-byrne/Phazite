// SPDX-License-Identifier: AGPL-3.0-or-later
// Render-ahead (engine/core/Engine.h: setRenderAhead()): the devices of the tracks that may play ahead played ahead of the
// audio device, by the workers between its blocks or, to choose when and how far, by the tests' own call between them
// (Engine::playAheadForTest()). With nothing asked meanwhile the song sounds the same to the bit with it on and off, however
// far ahead the tracks were played when, across the loop's wraps and a jump; a new plan that changes nothing heard changes
// no bit; a note added to a track played ahead is heard within the lead, with no step; a stop lets what was made play
// out, its notes ending where it ends, with no step; an edit that keeps the plan played (a track deleted, a send removed)
// changes no bit of the tracks it doesn't touch, their containers' chains included, nor does a track that stops playing
// ahead (an LFO put on its fader, a new one or its own played ahead); render-ahead turned off plays out what was made and
// lets go of the rings, and a device started again fades in nothing made before; live notes into a track played ahead
// are heard and end, and a flood of them keeps their ends; off, nothing is prepared; a block waits for one piece of a slow
// track at most (and, as a benchmark gate, keeps its time as live does); and an audio clip, a container, a plug-in in its
// helper and four workers with an edit every eight blocks play alike both ways. A track plays live by itself, never
// ahead: a knob turned on a track nobody plays is heard within what was made, its next moves at once, and the track
// plays ahead again 2 s after with no seam, and so does a chain's volume in a container; a modulator's value, a macro's
// and a parameter written by touch make the track live; a plug-in's own value told as it plays keeps it ahead, one in its
// window's gesture makes it live; the track live MIDI goes to, one played live into, one that holds a note played live
// into it after live MIDI went elsewhere and an armed one play live; and a worker still on the plan before lets go of a
// track that no longer plays ahead, rather than play its modulators while the block reads them.
#include "BenchmarkSong.h"
#include "EnginePlayback.h"
#include "InstrumentFiles.h"
#include "PlaybackConditions.h"
#include "SandboxedPlugins.h"
#include "TestDevices.h"
#include "TestEngine.h"
#include "TestHelpers.h"
#include "TestPlugin.h"
#include "TestSong.h"
#include "devices/delay/Delay.h"
#include "devices/reverb/Reverb.h"
#include "devices/synth/Synth.h"
#include "engine/core/Engine.h"
#include "engine/nodes/AheadSound.h"
#include "engine/nodes/Strip.h"
#include "model/arrangement/TimelineModel.h"
#include "model/arrangement/internal/Tracks.h"
#include "model/commands/internal/Undo.h"
#include "model/mixer/ContainerModel.h"
#include "model/mixer/MixerModel.h"
#include "model/project/internal/ProjectContext.h"
#include "model/transport/TransportModel.h"
#include "player/engine/internal/EngineContext.h"
#include "player/engine/internal/LiveInput.h"
#include "player/playback/internal/PlaybackHost.h"
#include "player/playback/internal/PlaybackSession.h"
#include "player/plugins/internal/PluginInstances.h"
#include "player/transport/RecordingModel.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace
{
namespace engine = phazite::engine;
using phazite::BeatPosition;
using phazite::TrackID;
using phazite::test::EnginePlayback;
using phazite::test::PlaybackCondition;
using phazite::test::TestSong;

engine::Engine& getEngine()
{
    return phazite::getPlaybackHost (phazite::test::getEngineContext()).getEngine();
}

std::int64_t getStripID (TrackID track)
{
    return (std::int64_t) track.getRaw();
}

// Render-ahead on or off, with so many threads playing each block, for as long as it lasts; off, on as many as before,
// after.
class RenderingAhead
{
public:
    explicit RenderingAhead (bool on, int threads = 1)
        : threadsBefore (getEngine().getNumThreads())
    {
        getEngine().setNumThreads (threads);
        getEngine().setRenderAhead (on);
    }

    ~RenderingAhead()
    {
        getEngine().setRenderAhead (false);
        getEngine().setNumThreads (threadsBefore);
    }

private:
    const int threadsBefore;
    JUCE_DECLARE_NON_COPYABLE (RenderingAhead)
};

// A song of three tracks, each through its effects: a lead whose synth's cutoff an LFO moves (with the transport), through
// a delay; chords through a reverb, sent to another with a reverb of its own; both may play ahead. And a bass whose fader
// an LFO moves, which plays live. Looped over a range whose ends fall between blocks.
struct AheadSong
{
    explicit AheadSong (double tempo)
    {
        song.setTempo (tempo);
        lead = song.firstTrack;
        leadSynth = song.setInstrument (lead, phazite::devices::Synth::typeID);
        song.addEffect (lead, phazite::devices::Delay::typeID);
        melody = song.addMidiClip (lead, 0.0, 8.0);

        for (int i = 0; i < 16; ++i)
            song.addNote (melody, 60 + (i * 5) % 12, i * 0.5, 0.4, 70 + i);

        // Its LFO with the transport: one that runs free has no place in the song, and runs on after a jump from where it
        // was played to, ahead or not, so that its phase there differs by as much as was made ahead.
        leadLfo = song.addModulator (lead, phazite::ModulatorType::lfo);
        song.setModulatorParameter (leadLfo, "syncType", 1.0f); // Transport
        song.modulate (leadLfo, { leadSynth, "cutoff" }, 0.3f);

        pad = song.addTrack ("Pad");
        song.setInstrument (pad, phazite::devices::Synth::typeID);
        song.addEffect (pad, phazite::devices::Reverb::typeID);
        const auto chords = song.addMidiClip (pad, 0.0, 8.0);
        song.addChord (chords, { 48, 55, 64 }, 0.0, 1.5);
        song.addChord (chords, { 50, 57, 65 }, 1.5, 6.5);
        song.addEffectTrack (pad, phazite::devices::Reverb::typeID, -6.0f);

        bass = song.addTrack ("Bass");
        song.setInstrument (bass, phazite::devices::Synth::typeID);
        const auto low = song.addMidiClip (bass, 0.0, 8.0);

        for (int i = 0; i < 8; ++i)
            song.addNote (low, 36 + i % 3, i, 0.75);

        song.modulate (song.addModulator (bass, phazite::ModulatorType::lfo), song.getVolumeParameter (bass), 0.4f);
        phazite::loopRange (song.context, { BeatPosition::fromBeats (0.75), BeatPosition::fromBeats (2.6) });
    }

    TestSong song;
    TrackID lead, pad, bass;
    phazite::ClipID melody;
    phazite::ModulatorID leadLfo;
    phazite::DeviceID leadSynth;
};

// The song played from its start in the device's blocks, so many, each after what the test does before it; stopped after.
juce::AudioBuffer<float> playBlocks (TestSong& song, const PlaybackCondition& condition, int blocks,
                                     const std::function<void (int)>& before,
                                     EnginePlayback::Timing timing = EnginePlayback::Timing::realTime)
{
    EnginePlayback playback (condition, EnginePlayback::Input::silence, timing);
    song.run ("transport.playStop");
    juce::AudioBuffer<float> played (2, blocks * condition.blockSize);

    for (int b = 0; b < blocks; ++b)
    {
        before (b);
        const auto audio = playback.playSamples (condition.blockSize);

        for (int channel = 0; channel < 2; ++channel)
            played.copyFrom (channel, b * condition.blockSize, audio, channel, 0, condition.blockSize);
    }

    if (phazite::isPlaying (song.context))
        song.run ("transport.playStop");

    return played;
}

// The first sample at which two differ in any bit, or -1.
int findFirstDifference (const juce::AudioBuffer<float>& a, const juce::AudioBuffer<float>& b)
{
    const auto length = std::min (a.getNumSamples(), b.getNumSamples());

    for (int i = 0; i < length; ++i)
        for (int channel = 0; channel < 2; ++channel)
            if (! juce::exactlyEqual (a.getSample (channel, i), b.getSample (channel, i)))
                return i;

    return a.getNumSamples() == b.getNumSamples() ? -1 : length;
}

// The largest step from one sample to the next, from a sample on.
float findLargestStep (const juce::AudioBuffer<float>& audio, int from = 1, int to = -1)
{
    auto largest = 0.0f;

    for (int i = std::max (1, from); i < (to < 0 ? audio.getNumSamples() : to); ++i)
        for (int channel = 0; channel < 2; ++channel)
            largest = std::max (largest, std::abs (audio.getSample (channel, i) - audio.getSample (channel, i - 1)));

    return largest;
}

// The first sample louder than a level, from a sample on, or -1.
int findSound (const juce::AudioBuffer<float>& audio, int from, float level = 1.0e-4f)
{
    for (int i = from; i < audio.getNumSamples(); ++i)
        if (std::abs (audio.getSample (0, i)) > level || std::abs (audio.getSample (1, i)) > level)
            return i;

    return -1;
}

float getRms (const juce::AudioBuffer<float>& audio, int from, int length)
{
    return audio.getRMSLevel (0, from, length);
}

// The engine's clock a track's sound is made up to.
std::int64_t getMadeTo (TrackID track)
{
    const auto* plan = getEngine().getPlan();

    if (plan == nullptr)
        return 0;

    for (const auto& strip : plan->strips)
        if (strip.id == getStripID (track))
            return strip.state->ahead.getMadeTo();

    return 0;
}

// A track's state in the plan given last, or none.
const engine::StripState* findState (TrackID track)
{
    if (const auto* plan = getEngine().getPlan(); plan != nullptr)
        for (const auto& strip : plan->strips)
            if (strip.id == getStripID (track))
                return strip.state.get();

    return nullptr;
}

// Plays a track ahead by so many samples (as far as its ring lets it) between blocks.
void playAhead (TrackID track, int samples)
{
    getEngine().playAheadForTest (getStripID (track), samples);
}
} // namespace

TEST_CASE ("The tracks that may play ahead are those whose own sound needs nothing the audio device's block plays")
{
    AheadSong ahead (120.0);
    const PlaybackCondition condition { "48 kHz in blocks of 256", 48000, 256, 120 };
    const RenderingAhead switched (true);
    playBlocks (ahead.song, condition, 4, [] (int) {});
    const auto* plan = getEngine().getPlan();
    REQUIRE (plan != nullptr);

    const auto mayPlayAhead = [plan] (std::int64_t id)
    {
        const auto strip = std::find_if (plan->strips.begin(), plan->strips.end(), [id] (const auto& each) { return each.id == id; });
        return strip != plan->strips.end() && strip->mayPlayAhead && strip->state->ahead.isPrepared();
    };

    CHECK (mayPlayAhead (getStripID (ahead.lead)));
    CHECK (mayPlayAhead (getStripID (ahead.pad)));
    CHECK_FALSE (mayPlayAhead (getStripID (ahead.bass))); // its fader moved by its modulator
    CHECK_FALSE (plan->strips.back().mayPlayAhead);       // the master
    CHECK (std::count_if (plan->strips.begin(), plan->strips.end(), [] (const auto& strip) { return strip.mayPlayAhead; }) == 2);
}

TEST_CASE ("The song sounds the same to the bit with render-ahead on and off, however far ahead the tracks are played, across "
           "the loop's wraps and a jump, at every condition")
{
    static constexpr std::array<PlaybackCondition, 1> more { { { "48 kHz in blocks of 128 at 120 BPM", 48000, 128, 120 } } };

    const auto check = [] (const PlaybackCondition& condition)
    {
        // A second and a half, which goes round the loop, with a jump into it a little after half way.
        const auto blocks = (int) std::lround (1.5 * condition.getSampleRate() / condition.blockSize);
        const auto jumpAt = blocks * 5 / 9;
        const auto jump = [jumpAt] (TestSong& song, int block)
        {
            if (block == jumpAt)
                phazite::movePlayhead (song.context, BeatPosition::fromBeats (1.3));
        };

        juce::AudioBuffer<float> off;

        {
            AheadSong ahead (condition.getTempo());
            const RenderingAhead switchedOff (false);
            off = playBlocks (ahead.song, condition, blocks, [&] (int block) { jump (ahead.song, block); });
        }

        REQUIRE (off.getMagnitude (0, off.getNumSamples()) > 0.01f);

        // Each track as far ahead as its ring lets it before every block.
        {
            AheadSong ahead (condition.getTempo());
            const RenderingAhead switchedOn (true);
            const auto on = playBlocks (ahead.song, condition, blocks,
                                        [&] (int block)
                                        {
                                            jump (ahead.song, block);
                                            playAhead (ahead.lead, 1 << 20);
                                            playAhead (ahead.pad, 1 << 20);
                                        });
            CHECK (findFirstDifference (off, on) == -1);
        }

        // By amounts that change from block to block, one track more than the other, some not at all.
        {
            AheadSong ahead (condition.getTempo());
            const RenderingAhead switchedOn (true);
            juce::Random random (17);
            const auto on = playBlocks (ahead.song, condition, blocks,
                                        [&] (int block)
                                        {
                                            static constexpr int amounts[] = { 0, 1, 7, 100, 333, 512, 1500, 4096 };
                                            jump (ahead.song, block);
                                            playAhead (ahead.lead, amounts[random.nextInt (8)]);
                                            playAhead (ahead.pad, amounts[random.nextInt (8)]);
                                        });
            CHECK (findFirstDifference (off, on) == -1);
        }

        // By the workers, as they find the time: which they do, the lead's sound made further between two blocks than a block
        // plays at some time.
        {
            AheadSong ahead (condition.getTempo());
            const RenderingAhead switchedOn (true, 4);
            std::int64_t madeBefore = -1, mostMade = 0;
            const auto on = playBlocks (ahead.song, condition, blocks,
                                        [&] (int block)
                                        {
                                            jump (ahead.song, block);
                                            const auto madeTo = getMadeTo (ahead.lead);

                                            if (madeBefore >= 0)
                                                mostMade = std::max (mostMade, madeTo - madeBefore);

                                            madeBefore = madeTo;
                                        });
            CHECK (findFirstDifference (off, on) == -1);
            CHECK (mostMade > condition.blockSize);
        }
    };

    phazite::test::atEveryCondition (check);

    for (const auto& condition : more)
    {
        const std::string at = condition.name;
        CAPTURE (at);
        check (condition);
    }
}

TEST_CASE ("A new plan that changes nothing heard while the song plays ahead changes no bit of it")
{
    const PlaybackCondition condition { "48 kHz in blocks of 256", 48000, 256, 120 };
    const auto blocks = 300;

    // A clip added far past what plays, as the song plays: a new plan, with the lead's notes in it anew.
    const auto play = [&] (bool on)
    {
        AheadSong ahead (120.0);
        const RenderingAhead switched (on);
        return playBlocks (ahead.song, condition, blocks,
                           [&] (int block)
                           {
                               if (block == 100)
                                   ahead.song.addNote (ahead.song.addMidiClip (ahead.lead, 64.0, 4.0), 72, 64.0, 1.0);

                               playAhead (ahead.lead, 1 << 20);
                               playAhead (ahead.pad, 1 << 20);
                           });
    };

    const auto off = play (false);
    const auto on = play (true);
    CHECK (findFirstDifference (off, on) == -1);
}

TEST_CASE ("A note added to a track played ahead is heard within the lead, with no step larger than its own start")
{
    const PlaybackCondition condition { "48 kHz in blocks of 256", 48000, 256, 120 };
    const auto blocks = 200, addedAt = 80;
    const auto lead = engine::AheadSound::getLead (condition.getSampleRate());

    // A synth playing nothing until a note is added as the song plays, starting 1000 samples after the playhead: live, it
    // starts there; played ahead, where what was made before it ends.
    const auto play = [&] (bool on)
    {
        TestSong song;
        song.setTempo (120.0);
        const auto track = song.firstTrack;
        song.setInstrument (track, phazite::devices::Synth::typeID);
        const auto clip = song.addMidiClip (track, 0.0, 16.0);
        const RenderingAhead switched (on);
        return playBlocks (song, condition, blocks,
                           [&] (int block)
                           {
                               if (block == addedAt)
                                   song.addNote (clip, 64, (addedAt * condition.blockSize + 1000) / condition.getBeatSamples(), 2.0);

                               // As far ahead as the workers keep it: the lead, then a block more before each block.
                               playAhead (track, block == 0 ? lead : condition.blockSize);
                           });
    };

    const auto off = play (false);
    const auto on = play (true);
    const auto heardOff = findSound (off, 0), heardOn = findSound (on, 0);
    REQUIRE (heardOff > 0);
    REQUIRE (heardOn > 0);
    CHECK (heardOff >= addedAt * condition.blockSize + 1000 - 1);
    CHECK (heardOn >= heardOff);
    CHECK (heardOn - heardOff <= lead + condition.blockSize);
    CHECK (findLargestStep (on) <= findLargestStep (off) * 1.5f);
}

TEST_CASE ("Stop with render-ahead on lets what was made play out: the notes of the tracks ahead end where it ends, with no step")
{
    const PlaybackCondition condition { "48 kHz in blocks of 256", 48000, 256, 120 };
    const auto blocks = 160, stoppedAt = 80;
    const auto stop = stoppedAt * condition.blockSize;
    const auto lead = engine::AheadSound::getLead (condition.getSampleRate());

    // A chord held through the stop.
    const auto play = [&] (bool on)
    {
        TestSong song;
        song.setTempo (120.0);
        const auto track = song.firstTrack;
        song.setInstrument (track, phazite::devices::Synth::typeID);
        song.addChord (song.addMidiClip (track, 0.0, 16.0), { 57, 64, 69 }, 0.0, 16.0);
        const RenderingAhead switched (on);
        return playBlocks (song, condition, blocks,
                           [&] (int block)
                           {
                               if (block == stoppedAt)
                                   song.run ("transport.playStop");

                               if (block < stoppedAt)
                                   playAhead (track, 1 << 20);
                           });
    };

    const auto off = play (false);
    const auto on = play (true);

    // The same up to the stop; after it, played ahead, the chord sounds on at its level for as long as was made (the lead
    // at least), then ends as it ends live; never a step larger than the chord's own.
    CHECK (findFirstDifference (off, on) >= stop);
    const auto level = getRms (on, stop - 4096, 4096);
    REQUIRE (level > 0.01f);
    CHECK (getRms (on, stop, lead - condition.blockSize) > 0.8f * level);
    CHECK (getRms (on, stop, lead - condition.blockSize) >= getRms (off, stop, lead - condition.blockSize));
    CHECK (findLargestStep (on, stop - 2048) <= findLargestStep (off, 1, stop) * 1.5f);
}

TEST_CASE ("A tempo changed and a loop set over what was made ahead start the tracks again there, with no step")
{
    // What was made ahead under the old tempo, or past where the new loop goes round, is not what plays: the tracks start
    // again where the block plays, as at a jump, what was made fading out over their start. The song is the same as with
    // render-ahead off up to the change, and has no step larger than its own after it. The loop is set at 0.85 beats, to go
    // round at 0.9, within what was made.
    const PlaybackCondition condition { "48 kHz in blocks of 256", 48000, 256, 120 };
    const auto blocks = 200, changedAt = 80;
    const auto change = changedAt * condition.blockSize;

    for (const auto loop : { false, true })
    {
        const auto play = [&] (bool on)
        {
            AheadSong ahead (120.0);
            phazite::loopRange (ahead.song.context, { BeatPosition::fromBeats (0.0), BeatPosition::fromBeats (16.0) });
            const RenderingAhead switched (on);
            return playBlocks (ahead.song, condition, blocks,
                               [&] (int block)
                               {
                                   if (block == changedAt)
                                   {
                                       if (loop)
                                           phazite::loopRange (ahead.song.context,
                                                               { BeatPosition::fromBeats (0.5), BeatPosition::fromBeats (0.9) });
                                       else
                                           ahead.song.setTempo (132.0);
                                   }

                                   playAhead (ahead.lead, 1 << 20);
                                   playAhead (ahead.pad, 1 << 20);
                               });
        };

        CAPTURE (loop);
        const auto off = play (false);
        const auto on = play (true);
        CHECK (findFirstDifference (off, on) >= change);
        CHECK (findLargestStep (on, change - 2048) <= findLargestStep (off, 1, change) * 1.5f);
        CHECK (getRms (on, change, 9600) > 0.5f * getRms (off, change, 9600));
    }
}

namespace
{
// One track whose devices take 60 % of a block's time (three that each take a fifth: TestBusy), played with render-ahead on
// or off, on four threads, as an audio device asks for blocks of 128 samples at their times, for two seconds: how long
// each block took; and, on, how many of its blocks found a worker playing the track, and the most pieces of its devices
// any of them waited for.
struct SlowTrack
{
    phazite::test::LiveBlockTimes times;
    int claimWaits = 0, mostPiecesWaited = 0;
};

SlowTrack playSlowTrack (bool on)
{
    TestSong song;
    song.setTempo (120.0);
    const auto track = song.firstTrack;
    song.setInstrument (track, phazite::devices::Synth::typeID);
    song.addChord (song.addMidiClip (track, 0.0, 64.0), { 57, 64, 69 }, 0.0, 64.0);

    for (int i = 0; i < 3; ++i)
        phazite::test::addTestDevice (*phazite::findSong (song.context), track, phazite::test::TestBusy::typeID);

    const RenderingAhead switched (on, 4);
    EnginePlayback device (EnginePlayback::Input::silence, EnginePlayback::Timing::realTime, 48000.0, 128);
    song.run ("transport.playStop");
    phazite::test::timeEngineBlocks (100, 128);
    SlowTrack played;
    played.times = phazite::test::timeEngineBlocksLive (750, 128, 48000.0);

    if (const auto* plan = getEngine().getPlan(); plan != nullptr)
    {
        for (const auto& strip : plan->strips)
        {
            if (strip.id == getStripID (track))
            {
                played.claimWaits = strip.state->ahead.getClaimWaits();
                played.mostPiecesWaited = strip.state->ahead.getMostPiecesWaited();
            }
        }
    }

    song.run ("transport.playStop");
    return played;
}
} // namespace

TEST_CASE ("A block that needs a track a worker plays ahead waits for one piece of its devices at most: a slow track, blocks "
           "of 128 at their times on four threads")
{
    // Played ahead, a block reads what the workers made, and where it must play the track itself asks for it, and the
    // worker that plays it lets go after its piece, no longer than the track takes to play a block. Counted, not timed.
    const auto on = playSlowTrack (true);
    MESSAGE ("Blocks that waited for a worker: " << on.claimWaits << ", the most pieces waited for: " << on.mostPiecesWaited);
    CHECK (on.mostPiecesWaited <= 1);
}

// A measure of time: with the benchmark gates, which run nightly on a quiet machine, not in ctest, where other test files
// beside it would fail it.
TEST_CASE ("Benchmark gate: a track that plays ahead keeps the audio device's blocks within their time as played live does"
           * doctest::test_suite ("benchmark-gate") * doctest::skip())
{
    // So render-ahead on has no more blocks over their length, nor ended after the next was due, than off.
    const auto off = playSlowTrack (false).times;
    const auto on = playSlowTrack (true).times;
    const auto length = 128 / 48000.0;
    const auto countOver = [length] (const phazite::test::LiveBlockTimes& times)
    { return std::count_if (times.times.begin(), times.times.end(), [length] (double time) { return time > length; }); };
    const auto describe = [&] (const phazite::test::LiveBlockTimes& times)
    {
        return juce::String (100.0 * phazite::test::meanOf (times.times) / length, 1) + " % mean, "
               + juce::String (100.0 * phazite::test::percentileOf (times.times, 1.0) / length, 1) + " % most, "
               + juce::String ((int) countOver (times)) + " over, " + juce::String (times.late) + " late";
    };

    MESSAGE ("Off: " << describe (off) << "; on: " << describe (on));
    CHECK (countOver (on) <= countOver (off));
    CHECK (on.late <= off.late);
}

TEST_CASE ("A track deleted and a send removed as the song plays ahead change no bit of the tracks that play on, the lead's "
           "delay in a container or not")
{
    // Both keep the plan played while the paths that leave fade out (PlanSwitch.h): a track whose own paths none of that
    // touches plays on what was made of it, as it would live, its container's chains too (each with a delay, which the
    // plan keeps as it is); only a track whose own chains fade or move starts again.
    const PlaybackCondition condition { "48 kHz in blocks of 256", 48000, 256, 120 };

    for (const auto contained : { false, true })
    {
        for (const auto edit : { 0, 1 })
        {
            const auto play = [&] (bool on)
            {
                AheadSong ahead (120.0);

                if (contained)
                {
                    const auto delay = phazite::getEffects (ahead.song.context, ahead.lead).back().id;
                    REQUIRE (phazite::groupIntoContainer (ahead.song.context, { delay }).isValid());
                }

                const RenderingAhead switched (on);
                return playBlocks (ahead.song, condition, 300,
                                   [&] (int block)
                                   {
                                       if (block == 100)
                                       {
                                           auto& song = *phazite::findSong (ahead.song.context);

                                           if (edit == 0)
                                           {
                                               const phazite::UndoStep step (song, "Delete Track");
                                               phazite::deleteTracks (song, { ahead.bass }, nullptr);
                                           }
                                           else
                                           {
                                               phazite::removeSend (ahead.song.context,
                                                                    phazite::getSends (ahead.song.context, ahead.pad).front().id);
                                           }
                                       }

                                       playAhead (ahead.lead, 1 << 20);
                                       playAhead (ahead.pad, 1 << 20);
                                   });
            };

            CAPTURE (contained);
            CAPTURE (edit);
            const auto off = play (false);
            const auto on = play (true);
            REQUIRE (off.getMagnitude (100 * condition.blockSize, 200 * condition.blockSize) > 0.01f);
            CHECK (findFirstDifference (off, on) == -1);
        }
    }
}

TEST_CASE ("A track that stops playing ahead, an LFO put on its fader as it plays, plays out what was made, then its devices, "
           "the same to the bit as with render-ahead off: a new LFO, or its own that was played ahead")
{
    // The lead made well ahead as the LFO comes, then no longer played ahead: its fader reads a new modulator as it is
    // played, and its own as it kept what it played ahead, rather than its devices starting again.
    const PlaybackCondition condition { "48 kHz in blocks of 256", 48000, 256, 120 };

    for (const auto own : { false, true })
    {
        std::int64_t madeAhead = 0;
        std::ptrdiff_t playingAhead = -1;
        const auto play = [&] (bool on)
        {
            AheadSong ahead (120.0);
            const RenderingAhead switched (on);
            return playBlocks (ahead.song, condition, 300,
                               [&] (int block)
                               {
                                   if (block == 100)
                                   {
                                       madeAhead = getMadeTo (ahead.lead) - getEngine().getClock();
                                       const auto lfo =
                                           own ? ahead.leadLfo : ahead.song.addModulator (ahead.lead, phazite::ModulatorType::lfo);
                                       ahead.song.modulate (lfo, ahead.song.getVolumeParameter (ahead.lead), 0.5f);
                                   }

                                   if (const auto* plan = getEngine().getPlan(); block == 299 && plan != nullptr)
                                       playingAhead = std::count_if (plan->strips.begin(), plan->strips.end(),
                                                                     [] (const auto& strip) { return strip.mayPlayAhead; });

                                   playAhead (ahead.lead, 1 << 20);
                                   playAhead (ahead.pad, 1 << 20);
                               });
        };

        CAPTURE (own);
        const auto off = play (false);
        const auto on = play (true);
        CHECK (madeAhead > condition.blockSize);
        CHECK (playingAhead == 1); // the pad
        CHECK (findFirstDifference (off, on) == -1);
    }
}

TEST_CASE ("With render-ahead off no track has a ring; on, those that may play ahead get theirs")
{
    AheadSong ahead (120.0);
    const PlaybackCondition condition { "48 kHz in blocks of 256", 48000, 256, 120 };
    const RenderingAhead switched (false);
    playBlocks (ahead.song, condition, 4, [] (int) {});
    const auto* plan = getEngine().getPlan();
    REQUIRE (plan != nullptr);

    const auto countRings = [plan]
    {
        return std::count_if (plan->strips.begin(), plan->strips.end(), [] (const auto& strip) { return strip.state->ahead.isPrepared(); });
    };

    CHECK (std::count_if (plan->strips.begin(), plan->strips.end(), [] (const auto& strip) { return strip.mayPlayAhead; }) == 2);
    CHECK (countRings() == 0);
    CHECK (plan->maximumBlockSize == condition.blockSize); // made for the device's blocks, as without render-ahead
    getEngine().setRenderAhead (true);
    CHECK (countRings() == 2);
}

TEST_CASE ("Render-ahead turned off as the song plays: each track plays out what was made, then takes no claim, its ring let go "
           "of with the next plan, the same to the bit as off throughout")
{
    const PlaybackCondition condition { "48 kHz in blocks of 256", 48000, 256, 120 };
    const auto offAt = 100, lookAt = 150, editAt = 151, freedAt = 160;
    std::array<bool, 2> retired {}, prepared { true, true };
    std::array<int, 2> ringSamples { -1, -1 };
    const auto play = [&] (bool on)
    {
        AheadSong ahead (120.0);
        const RenderingAhead switched (on);
        phazite::ClipID far;
        return playBlocks (ahead.song, condition, 200,
                           [&] (int block)
                           {
                               const std::array tracks { ahead.lead, ahead.pad };

                               if (block == offAt)
                                   getEngine().setRenderAhead (false);

                               for (size_t i = 0; i < tracks.size(); ++i)
                               {
                                   if (const auto* state = findState (tracks[i]); on && state != nullptr)
                                   {
                                       if (block == lookAt)
                                       {
                                           prepared[i] = state->ahead.isPrepared();
                                           retired[i] = state->ahead.isRetired();
                                       }

                                       if (block == freedAt)
                                           ringSamples[i] = state->ahead.getRingSamples();
                                   }
                               }

                               // Another plan, which changes nothing heard (a note far past what plays).
                               if (block == editAt)
                               {
                                   far = ahead.song.addMidiClip (ahead.song.firstTrack, 64.0, 4.0);
                                   ahead.song.addNote (far, 60, 64.0, 0.25);
                               }

                               if (block < offAt)
                               {
                                   playAhead (ahead.lead, 1 << 20);
                                   playAhead (ahead.pad, 1 << 20);
                               }
                           });
    };

    const auto off = play (false);
    const auto on = play (true);
    CHECK (findFirstDifference (off, on) == -1);

    for (size_t i = 0; i < 2; ++i)
    {
        CAPTURE (i);
        CHECK (! prepared[i]);
        CHECK (retired[i]);
        CHECK (ringSamples[i] == 0);
    }
}

TEST_CASE ("A device started again while tracks play ahead fades nothing in from what was made before it")
{
    // What was made before the engine was prepared again is never heard: the tracks play on from silence where their
    // devices are, as at a start, with nothing of it faded in (Engine::prepare()). So what the lead made before differs
    // (a note added to it after it was made far ahead, heard where what was made ends, or before it was made, heard where
    // it starts: a knob turned would make it play live for a while), and what plays from there doesn't.
    const PlaybackCondition condition { "48 kHz in blocks of 256", 48000, 256, 120 };
    const auto addedAt = 90, aheadAgainAt = 95, startedAt = 100;
    std::int64_t madeAhead = 0;
    const auto play = [&] (bool madeBefore)
    {
        AheadSong ahead (120.0);
        const RenderingAhead switched (true);
        return playBlocks (ahead.song, condition, 200,
                           [&] (int block)
                           {
                               if (block == addedAt)
                                   ahead.song.addNote (ahead.melody, 84, 1.0, 0.5, 100);

                               if (block == startedAt)
                               {
                                   madeAhead = getMadeTo (ahead.lead) - getEngine().getClock();
                                   phazite::getPlaybackHost (phazite::test::getEngineContext())
                                       .prepare (condition.getSampleRate(), condition.blockSize, 2, 0);
                               }

                               if (madeBefore || block >= aheadAgainAt)
                               {
                                   playAhead (ahead.lead, 1 << 20);
                                   playAhead (ahead.pad, 1 << 20);
                               }
                           });
    };

    const auto before = play (true);
    CHECK (madeAhead > condition.blockSize);
    const auto after = play (false);
    CHECK (madeAhead > condition.blockSize);

    // Different as it was made, the same from where the device started again.
    const auto from = startedAt * condition.blockSize;
    REQUIRE (findFirstDifference (before, after) >= 0);
    REQUIRE (findFirstDifference (before, after) < from);
    juce::AudioBuffer<float> restBefore (2, before.getNumSamples() - from), restAfter (2, after.getNumSamples() - from);

    for (int channel = 0; channel < 2; ++channel)
    {
        restBefore.copyFrom (channel, 0, before, channel, from, restBefore.getNumSamples());
        restAfter.copyFrom (channel, 0, after, channel, from, restAfter.getNumSamples());
    }

    REQUIRE (restBefore.getMagnitude (0, 4800) > 0.01f);
    CHECK (findFirstDifference (restBefore, restAfter) == -1);
}

TEST_CASE ("Notes played live into a track that plays ahead, a note's start and its end in one block, are heard and end")
{
    // Held by the sustain pedal, which is let go of later: a note that never started is never heard, and one whose end was
    // lost sounds on after the pedal is up.
    const PlaybackCondition condition { "48 kHz in blocks of 256", 48000, 256, 120 };
    const auto blocks = 260, playedAt = 60, pedalUpAt = 120;

    const auto play = [&] (bool on)
    {
        TestSong song;
        song.setTempo (120.0);
        const auto track = song.firstTrack;
        song.setInstrument (track, phazite::devices::Synth::typeID);
        song.addMidiClip (track, 0.0, 64.0); // nothing in it: what sounds is played live
        const RenderingAhead switched (on);
        return playBlocks (song, condition, blocks,
                           [&] (int block)
                           {
                               using Type = phazite::devices::NoteEvent::Type;

                               if (block == playedAt - 3)
                                   getEngine().playLive (getStripID (track), { Type::controller, 0, 64, 1.0f });

                               if (block == playedAt)
                               {
                                   getEngine().playLive (getStripID (track), { Type::noteOn, 0, 64, 0.8f });
                                   getEngine().playLive (getStripID (track), { Type::noteOff, 0, 64, 0.0f });
                               }

                               if (block == pedalUpAt)
                                   getEngine().playLive (getStripID (track), { Type::controller, 0, 64, 0.0f });

                               playAhead (track, 1 << 20);
                           });
    };

    const auto off = play (false);
    const auto on = play (true);
    const auto late = engine::AheadSound::getRoom (condition.getSampleRate(), condition.blockSize) + condition.blockSize; // as far as made
    const auto heardOff = findSound (off, 0), heardOn = findSound (on, 0);
    REQUIRE (heardOff >= playedAt * condition.blockSize);
    REQUIRE (heardOn >= heardOff);
    CHECK (heardOn - heardOff <= late);

    // As loud as live while the pedal holds it, and silent again once it is let go of.
    CHECK (on.getMagnitude (heardOn, 4800) == doctest::Approx (off.getMagnitude (heardOff, 4800)).epsilon (0.05));
    const auto end = blocks * condition.blockSize;
    REQUIRE (end - 9600 > pedalUpAt * condition.blockSize + late);
    CHECK (on.getMagnitude (end - 4800, 4800) < 1.0e-4f);
    CHECK (off.getMagnitude (end - 4800, 4800) < 1.0e-4f);
}

TEST_CASE ("Played live into a track faster than its devices take it while its sound is made ahead, note ends are kept")
{
    // Its events for the next block its devices play, as many as a block holds: a note's start makes room for an end.
    engine::StripState state;
    state.prepare (48000.0, 256);
    state.prepareAhead (48000.0, 256);
    using Type = phazite::devices::NoteEvent::Type;
    const auto room = state.lateEvents.capacity();

    for (size_t i = 0; i < room; ++i)
        state.addLateEvent ({ Type::noteOn, 0, (int) (i % 128), 0.5f, (int) (i / 128) % 16 });

    REQUIRE (state.lateEvents.size() == room);
    state.addLateEvent ({ Type::noteOn, 0, 1, 0.5f }); // dropped
    state.addLateEvent ({ Type::noteOff, 0, 5, 0.0f });
    state.addLateEvent ({ Type::controller, 0, 64, 0.0f });

    CHECK (state.lateEvents.size() == room);
    const auto count = [&state] (Type type)
    { return std::count_if (state.lateEvents.begin(), state.lateEvents.end(), [type] (const auto& event) { return event.type == type; }); };
    CHECK (count (Type::noteOff) == 1);
    CHECK (count (Type::controller) == 1);
    CHECK (count (Type::noteOn) == (std::ptrdiff_t) room - 2);

    // Full of controllers' values, none a note's start: a note's end takes the place of a value a later one of the same
    // controller supersedes, the earliest such, and the latest value of each is kept; with none superseded, of the
    // earliest value.
    state.lateEvents.clear();

    for (size_t i = 0; i < room; ++i)
        state.addLateEvent ({ Type::controller, 0, (int) (i % 64), (float) i / (float) room });

    REQUIRE (state.lateEvents.size() == room);
    state.addLateEvent ({ Type::noteOff, 0, 60, 0.0f });
    CHECK (state.lateEvents.size() == room);
    CHECK (count (Type::noteOff) == 1);
    CHECK (state.lateEvents[0].number == 1); // the first value of controller 0 gave way
    CHECK (juce::exactlyEqual (state.lateEvents[room - 2].value, (float) (room - 1) / (float) room));

    state.lateEvents.clear();

    for (size_t i = 0; i < room; ++i)
        state.addLateEvent ({ Type::controller, 0, (int) (i % 128), 0.5f, (int) (i / 128) % 16 });

    REQUIRE (state.lateEvents.size() == room);
    state.addLateEvent ({ Type::noteOff, 0, 61, 0.0f });
    CHECK (count (Type::noteOff) == 1);
    CHECK (count (Type::controller) == (std::ptrdiff_t) room - 1);
}

namespace
{
// Plays a song with render-ahead off, then on with the tracks played ahead by amounts that change from block to block
// (some not at all, some partly into a block), each with what the test does before each block; the first bit in which the
// two differ, or -1.
int compareAhead (const std::function<std::shared_ptr<TestSong>()>& make, const std::vector<TrackID>& tracks, int blocks,
                  const std::function<void (TestSong&, int)>& before = {}, EnginePlayback::Timing timing = EnginePlayback::Timing::realTime,
                  int threads = 1)
{
    const PlaybackCondition condition { "48 kHz in blocks of 256", 48000, 256, 120 };
    juce::AudioBuffer<float> off;

    {
        auto song = make();
        const RenderingAhead switched (false, threads);
        off = playBlocks (
            *song, condition, blocks,
            [&] (int block)
            {
                if (before)
                    before (*song, block);
            },
            timing);
    }

    REQUIRE (off.getMagnitude (0, off.getNumSamples()) > 0.01f);
    auto song = make();
    const RenderingAhead switched (true, threads);
    juce::Random random (29);
    const auto on = playBlocks (
        *song, condition, blocks,
        [&] (int block)
        {
            static constexpr int amounts[] = { 0, 1, 77, 256, 300, 1000, 1 << 20 };

            if (before)
                before (*song, block);

            for (const auto track : tracks)
                playAhead (track, amounts[random.nextInt (7)]);
        },
        timing);
    return findFirstDifference (off, on);
}
} // namespace

TEST_CASE ("Guard: an audio clip of a file at another rate, the loop's cut through it, the same to the bit with render-ahead on "
           "and off; after a stop, it fades out where what was made of it ends")
{
    phazite::test::TemporaryFolder folder;
    const auto file = phazite::test::writeTone (folder.folder.getChildFile ("Tone.wav"), 330.0, 3.0); // 44.1 kHz
    TrackID audio;
    const auto make = [&]
    {
        auto song = std::make_shared<TestSong>();
        song->setTempo (120.0);
        audio = song->addTrack ("Audio");
        song->addAudioClip (audio, file, 0.25);
        phazite::loopRange (song->context, { BeatPosition::fromBeats (0.5), BeatPosition::fromBeats (1.7) });
        return song;
    };

    // Waiting for what it reads, as a render does, so that what is read in time is the same both ways.
    CHECK (compareAhead (make, { audio }, 250, {}, EnginePlayback::Timing::asRender) == -1);

    // Stopped after it played ahead: as live up to the stop, then on for as long as was made, then faded out as live.
    const PlaybackCondition condition { "48 kHz in blocks of 256", 48000, 256, 120 };
    const auto stoppedAt = 120, blocks = 200;
    const auto stop = stoppedAt * condition.blockSize;
    const auto play = [&] (bool on)
    {
        auto song = make();
        const RenderingAhead switched (on);
        return playBlocks (
            *song, condition, blocks,
            [&] (int block)
            {
                if (block == stoppedAt)
                    song->run ("transport.playStop");

                if (block < stoppedAt)
                    playAhead (audio, 1 << 20);
            },
            EnginePlayback::Timing::asRender);
    };

    const auto off = play (false);
    const auto on = play (true);
    const auto most = engine::AheadSound::getLead (condition.getSampleRate())
                      + 2 * engine::AheadSound::getBlockSize (condition.getSampleRate()) + condition.blockSize;
    CHECK (findFirstDifference (off, on) >= stop);
    REQUIRE (off.getMagnitude (stop - 4800, 4800) > 0.01f);
    CHECK (findSound (on, stop + most + 2 * condition.blockSize) == -1);
    CHECK (findLargestStep (on, stop - 2048) <= findLargestStep (off, 1, stop) * 1.5f);
}

TEST_CASE ("Guard: a track whose effects are in a container plays the same to the bit with render-ahead on and off, across the "
           "loop's wraps and a jump")
{
    std::vector<TrackID> tracks;
    const auto make = [&]
    {
        auto song = std::make_shared<AheadSong> (120.0);
        auto& context = song->song.context;
        const auto delay = phazite::getEffects (context, song->lead).back().id;
        const auto container = phazite::groupIntoContainer (context, { delay });
        REQUIRE (container.isValid());
        const auto chain = phazite::addChain (context, container);
        phazite::addEffectToChain (context, chain, song->song.findDeviceType (phazite::devices::Reverb::typeID));
        tracks = { song->lead, song->pad };
        return std::shared_ptr<TestSong> (song, &song->song);
    };

    CHECK (compareAhead (make, tracks, 400,
                         [] (TestSong& song, int block)
                         {
                             if (block == 220)
                                 phazite::movePlayhead (song.context, BeatPosition::fromBeats (1.3));
                         })
           == -1);
}

TEST_CASE ("Guard: a plug-in instrument in its helper, handed its blocks early, plays the same to the bit with render-ahead on "
           "and off, where its sound was made, and where part of a block was")
{
    phazite::test::SandboxedPlugins sandboxed;
    TrackID plugin, other;
    auto startsEarly = false;
    const auto make = [&]
    {
        auto song = std::make_shared<TestSong>();
        song->setTempo (120.0);
        plugin = song->firstTrack;
        const auto name = phazite::test::TestPlugins::getDescription (phazite::test::TestPlugins::Kind::synth).name;

        for (const auto& type : phazite::getDeviceTypes (song->context))
            if (! type.isBuiltIn && type.name == name)
                phazite::chooseInstrument (song->context, plugin, type);

        REQUIRE (phazite::getInstrument (song->context, plugin).has_value());
        const auto clip = song->addMidiClip (plugin, 0.0, 16.0);

        for (int i = 0; i < 12; ++i)
            song->addNote (clip, 57 + (i * 7) % 12, i * 0.25, 0.2);

        // Another track, so that the plug-in's block is handed over in a task of its own (Engine::startStrip()).
        other = song->addTrack ("Other");
        song->setInstrument (other, phazite::devices::Synth::typeID);
        song->addChord (song->addMidiClip (other, 0.0, 16.0), { 48, 55 }, 0.0, 4.0);

        // (It loads in the background, as a plug-in added does.)
        const auto& model = *phazite::findSong (song->context);
        REQUIRE (phazite::test::dispatchMessagesUntil ([&model] { return phazite::getPluginsLoading (model).isEmpty(); }));
        return song;
    };

    CHECK (compareAhead (
               make, { plugin, other }, 200,
               [&] (TestSong&, int block)
               {
                   if (const auto* plan = getEngine().getPlan(); block == 10 && plan != nullptr)
                       startsEarly = ! plan->earlyStrips.empty();
               },
               EnginePlayback::Timing::asRender)
           == -1);
    CHECK (startsEarly);
}

TEST_CASE ("Guard: four workers playing ahead as they find the time, with an edit every eight blocks, change no bit")
{
    // Every eighth block a new plan, which changes nothing heard (a note far past what plays): the workers wait two blocks
    // for each before they are offered it, and the audio device's blocks wait for none of them; in between they make the
    // tracks' sound ahead.
    std::vector<TrackID> tracks;
    const auto make = [&]
    {
        auto song = std::make_shared<AheadSong> (120.0);
        tracks = { song->lead, song->pad };
        return std::shared_ptr<TestSong> (song, &song->song);
    };

    phazite::ClipID far;
    std::int64_t mostAhead = 0;
    CHECK (compareAhead (
               make, {}, 300,
               [&] (TestSong& song, int block)
               {
                   if (block == 0)
                       far = song.addMidiClip (song.firstTrack, 64.0, 4.0);

                   if (block % 8 == 0)
                       song.addNote (far, 60 + block % 12, 64.0 + (block % 16) * 0.25, 0.25);

                   if (getEngine().isRenderingAhead())
                       for (const auto track : tracks)
                           mostAhead = std::max (mostAhead, getMadeTo (track) - getEngine().getClock());
               },
               EnginePlayback::Timing::realTime, 4)
           == -1);
    CHECK (mostAhead > 256);
}

namespace
{
// A track's strip in the plan given last, or none.
const engine::Plan::Strip* findStrip (TrackID track)
{
    if (const auto* plan = getEngine().getPlan(); plan != nullptr)
        for (const auto& strip : plan->strips)
            if (strip.id == getStripID (track))
                return &strip;

    return nullptr;
}

// What the master's Test Hook calls in the middle of each block, for as long as it lasts.
class HookedBlocks
{
public:
    explicit HookedBlocks (std::function<void()> call) { phazite::test::TestHook::onBlock = std::move (call); }
    ~HookedBlocks() { phazite::test::TestHook::onBlock = nullptr; }

private:
    JUCE_DECLARE_NON_COPYABLE (HookedBlocks)
};
} // namespace

TEST_CASE ("A worker still on the plan before lets go of a track that no longer plays ahead, rather than play its modulators "
           "while the block reads them for its fader")
{
    // The lead's own LFO put on its fader: the block that plays the new plan first plays the lead (its devices' sound made
    // ahead, read), then its fader reads the LFO outside the lead's claim, while the prediction the workers read is still
    // the one before, in which the lead plays ahead, until the end of the block's part. A worker that takes the lead's claim
    // then (the master's Test Hook, in the middle of that block) finds it played here and plays nothing of it.
    const PlaybackCondition condition { "48 kHz in blocks of 256", 48000, 256, 120 };
    AheadSong ahead (120.0);
    phazite::test::addTestDevice (*phazite::findSong (ahead.song.context), TrackID(), phazite::test::TestHook::typeID);
    const RenderingAhead switched (true);
    auto blocksHere = 0, madeHere = 0;
    const HookedBlocks hooked (
        [&]
        {
            if (const auto* strip = findStrip (ahead.lead); strip != nullptr && ! strip->mayPlayAhead)
            {
                ++blocksHere;
                madeHere += getEngine().playAheadForTest (getStripID (ahead.lead), 1 << 20);
            }
        });

    playBlocks (ahead.song, condition, 140,
                [&] (int block)
                {
                    if (block == 100)
                        ahead.song.modulate (ahead.leadLfo, ahead.song.getVolumeParameter (ahead.lead), 0.5f);

                    if (block < 100)
                        playAhead (ahead.lead, 1 << 20);
                });

    CHECK (blocksHere > 30);
    CHECK (madeHere == 0);
}

TEST_CASE ("A knob turned on a track nobody plays is heard within what was made ahead and its next moves at once: the track "
           "plays live for a while, then ahead again, with no seam")
{
    // The lead's cutoff turned once (at block 100) and again (at 200), the lead played ahead as far as it goes before each
    // block; the same with the lead never played ahead after the first turn, which only the lead's going back to playing
    // ahead could make differ.
    const PlaybackCondition condition { "48 kHz in blocks of 256", 48000, 256, 120 };
    const auto blocks = 800, firstAt = 100, nextAt = 200, liveAt = 400, aheadAt = 750;
    std::int64_t madeWhileLive = 0, madeAfter = 0;
    const auto play = [&] (int turns, bool aheadAfterFirst)
    {
        AheadSong ahead (120.0);
        const RenderingAhead switched (true);
        return playBlocks (ahead.song, condition, blocks,
                           [&] (int block)
                           {
                               if (turns >= 1 && block == firstAt)
                                   ahead.song.setParameter (ahead.leadSynth, "cutoff", 300.0f);

                               if (turns >= 2 && block == nextAt)
                                   ahead.song.setParameter (ahead.leadSynth, "cutoff", 2000.0f);

                               if (block == liveAt)
                                   madeWhileLive = getMadeTo (ahead.lead) - getEngine().getClock();

                               if (block == aheadAt)
                                   madeAfter = getMadeTo (ahead.lead) - getEngine().getClock();

                               if (block < firstAt || aheadAfterFirst)
                               {
                                   playAhead (ahead.lead, 1 << 20);
                                   playAhead (ahead.pad, 1 << 20);
                               }
                           });
    };

    const auto untouched = play (0, true);
    const auto once = play (1, true);
    const auto twice = play (2, true);
    CHECK (madeWhileLive <= 0);              // live: nothing made ahead 2 s after the knob last moved
    CHECK (madeAfter > condition.blockSize); // and ahead again after
    const auto aheadNever = play (2, false);

    // The first turn heard where what was made before it ends, within the room made ahead; the next at once.
    const auto from = firstAt * condition.blockSize;
    const auto heard = findFirstDifference (untouched, once);
    const auto late = heard - from;
    MESSAGE ("The first turn is heard " << late << " samples late, the room made ahead being "
                                        << engine::AheadSound::getRoom (condition.getSampleRate(), condition.blockSize));
    CHECK (heard >= from);
    CHECK (late <= engine::AheadSound::getRoom (condition.getSampleRate(), condition.blockSize));
    const auto next = findFirstDifference (once, twice);
    CHECK (next >= nextAt * condition.blockSize);
    CHECK (next < nextAt * condition.blockSize + condition.blockSize);

    // Back to playing ahead with no seam: the same to the bit as never played ahead again.
    CHECK (findFirstDifference (twice, aheadNever) == -1);
}

TEST_CASE ("The track live MIDI goes to plays live, never ahead, and so does one notes are played live into, for a while")
{
    const PlaybackCondition condition { "48 kHz in blocks of 256", 48000, 256, 120 };
    AheadSong ahead (120.0);
    auto& song = *phazite::findSong (ahead.song.context);
    const RenderingAhead switched (true);
    std::int64_t leadMost = 0, padWhileLive = 0, padAfter = 0;
    using Type = phazite::devices::NoteEvent::Type;
    const auto playedAt = 50, liveAt = 200, aheadAt = 500;

    playBlocks (ahead.song, condition, 520,
                [&] (int block)
                {
                    // Live MIDI to the lead, as the player sends it once the song plays.
                    if (block == 1)
                        REQUIRE (phazite::setLiveMidiTrack (song, ahead.lead));

                    if (block == playedAt)
                        getEngine().playLive (getStripID (ahead.pad), { Type::noteOn, 0, 72, 0.8f });

                    if (block == playedAt + 20)
                        getEngine().playLive (getStripID (ahead.pad), { Type::noteOff, 0, 72, 0.0f });

                    if (block > 20)
                        leadMost = std::max (leadMost, getMadeTo (ahead.lead) - getEngine().getClock());

                    if (block == liveAt)
                        padWhileLive = getMadeTo (ahead.pad) - getEngine().getClock();

                    if (block == aheadAt)
                        padAfter = getMadeTo (ahead.pad) - getEngine().getClock();

                    playAhead (ahead.lead, 1 << 20);
                    playAhead (ahead.pad, 1 << 20);
                });

    CHECK (leadMost <= 0);
    CHECK (padWhileLive <= 0);              // 2 s after the last note played into it
    CHECK (padAfter > condition.blockSize); // then ahead again
}

TEST_CASE ("An armed track plays live, never ahead, and may play ahead again once disarmed")
{
    const PlaybackCondition condition { "48 kHz in blocks of 256", 48000, 256, 120 };
    TestSong song;
    const auto track = song.firstTrack;
    song.addEffect (track, phazite::devices::Delay::typeID);
    phazite::setTrackInput (song.context, track, "1");
    phazite::setInputMonitoring (song.context, track, phazite::InputMonitoring::never);
    const RenderingAhead switched (true);
    const auto mayPlayAhead = [&]
    {
        const auto* strip = findStrip (track);
        return strip != nullptr && strip->mayPlayAhead;
    };
    const auto isArmed = [&]
    {
        const auto* strip = findStrip (track);
        return strip != nullptr && strip->armed;
    };
    bool before = false, armed = false, armedAhead = true, after = false;

    playBlocks (song, condition, 60,
                [&] (int block)
                {
                    if (block == 10)
                        before = mayPlayAhead();

                    if (block == 20)
                    {
                        phazite::setArmed (song.context, track, true);
                        REQUIRE (phazite::isArmed (song.context, track));
                    }

                    if (block == 30)
                    {
                        armed = isArmed();
                        armedAhead = mayPlayAhead();
                        phazite::setArmed (song.context, track, false);
                    }

                    if (block == 40)
                        after = mayPlayAhead() && ! isArmed();
                });

    CHECK (before);
    CHECK (armed);
    CHECK_FALSE (armedAhead);
    CHECK (after);
}

TEST_CASE ("A chain's volume dragged in a container on a track nobody plays: its next moves are heard at once")
{
    // A container's own controls never reach a device: the track counts them as values set by hand all the same.
    const PlaybackCondition condition { "48 kHz in blocks of 256", 48000, 256, 120 };
    const auto firstAt = 100, nextAt = 200;
    const auto play = [&] (int moves)
    {
        AheadSong ahead (120.0);
        auto& context = ahead.song.context;
        const auto delay = phazite::getEffects (context, ahead.lead).back().id;
        const auto container = phazite::groupIntoContainer (context, { delay });
        REQUIRE (container.isValid());
        const auto chains = phazite::getChains (context, container);
        REQUIRE (! chains.empty());
        auto volume = phazite::getChainVolume (context, chains.front().id);
        REQUIRE (volume.exists());
        const RenderingAhead switched (true);
        return playBlocks (ahead.song, condition, 260,
                           [&] (int block)
                           {
                               if (moves >= 1 && block == firstAt)
                                   volume.setValue (0.4f);

                               if (moves >= 2 && block == nextAt)
                                   volume.setValue (0.2f);

                               playAhead (ahead.lead, 1 << 20);
                               playAhead (ahead.pad, 1 << 20);
                           });
    };

    const auto once = play (1);
    const auto twice = play (2);
    const auto next = findFirstDifference (once, twice);
    CHECK (next >= nextAt * condition.blockSize);
    CHECK (next < nextAt * condition.blockSize + condition.blockSize);
}

namespace
{
// The lead of a song played ahead as far as it goes before each block, with something of it set before block 100, once
// the song was made as the test wants it: how far ahead of the playhead its sound was made at block 90, before, and at
// block 150, after (nothing, or less, while it plays live).
std::pair<std::int64_t, std::int64_t> findMadeAhead (const std::function<void (AheadSong&)>& prepare,
                                                     const std::function<void (AheadSong&)>& move)
{
    const PlaybackCondition condition { "48 kHz in blocks of 256", 48000, 256, 120 };
    AheadSong ahead (120.0);
    prepare (ahead);
    const RenderingAhead switched (true);
    std::int64_t before = 0, after = 0;

    playBlocks (ahead.song, condition, 160,
                [&] (int block)
                {
                    if (block == 90)
                        before = getMadeTo (ahead.lead) - getEngine().getClock();

                    if (block == 100)
                        move (ahead);

                    if (block == 150)
                        after = getMadeTo (ahead.lead) - getEngine().getClock();

                    playAhead (ahead.lead, 1 << 20);
                });

    return { before, after };
}
} // namespace

TEST_CASE ("A modulator's value, a macro's and a parameter written by touch, each set by hand, make the track play live")
{
    phazite::ModulatorID macro;
    const auto nothing = [] (AheadSong&) {};

    SUBCASE ("A modulator's value")
    {
        const auto [before, after] =
            findMadeAhead (nothing, [] (AheadSong& ahead) { ahead.song.setModulatorParameter (ahead.leadLfo, "phase", 0.5f); });
        CHECK (before > 256);
        CHECK (after <= 0);
    }

    SUBCASE ("A macro's value")
    {
        const auto [before, after] = findMadeAhead (
            [&macro] (AheadSong& ahead)
            {
                macro = ahead.song.addModulator (ahead.lead, phazite::ModulatorType::macro);
                ahead.song.modulate (macro, { ahead.leadSynth, "resonance" }, 0.3f);
            },
            [&macro] (AheadSong& ahead) { ahead.song.setMacroValue (macro, 0.8f); });
        CHECK (before > 256);
        CHECK (after <= 0);
    }

    SUBCASE ("A parameter written by touch")
    {
        const auto [before, after] = findMadeAhead (nothing,
                                                    [] (AheadSong& ahead)
                                                    {
                                                        auto* session = phazite::getSession (ahead.song.context);
                                                        REQUIRE (session != nullptr);
                                                        session->getPlayer().setWriting ({ ahead.leadSynth, "cutoff" }, true);
                                                    });
        CHECK (before > 256);
        CHECK (after <= 0);
    }
}

TEST_CASE ("A plug-in's value it tells of itself as the song plays keeps its track playing ahead")
{
    // Its Gain set as its own window sets it, outside any gesture, as a plug-in tells a meter or a value it moves itself.
    phazite::test::TestPlugin testPlugin;
    phazite::DeviceID plugin;
    const auto [before, after] = findMadeAhead (
        [&plugin] (AheadSong& ahead)
        {
            plugin = phazite::test::TestPlugin::add (*phazite::findSong (ahead.song.context), ahead.lead);
            ahead.song.waitForPlugins();
        },
        [&plugin] (AheadSong& ahead) { phazite::test::TestPlugin::setGain (*phazite::findSong (ahead.song.context), plugin, 0.5f); });
    CHECK (before > 256);
    CHECK (after > 256);
}

TEST_CASE ("A plug-in's value set in its own window's gesture makes its track play live")
{
    // The stand-in synth turns its Level itself in a gesture held while its note 127 is, as a control of its window would.
    phazite::test::SandboxedPlugins sandboxed;
    const PlaybackCondition condition { "48 kHz in blocks of 256", 48000, 256, 120 };
    TestSong song;
    song.setTempo (120.0);
    const auto track = song.firstTrack;
    const auto name = phazite::test::TestPlugins::getDescription (phazite::test::TestPlugins::Kind::synth).name;

    for (const auto& type : phazite::getDeviceTypes (song.context))
        if (! type.isBuiltIn && type.name == name)
            phazite::chooseInstrument (song.context, track, type);

    REQUIRE (phazite::getInstrument (song.context, track).has_value());
    const auto clip = song.addMidiClip (track, 0.0, 16.0);

    for (int i = 0; i < 16; ++i)
        song.addNote (clip, 57 + (i * 7) % 12, i * 0.5, 0.4);

    song.addNote (clip, 127, 2.0, 1.0); // at 1 s, block 187
    const auto& model = *phazite::findSong (song.context);
    REQUIRE (phazite::test::dispatchMessagesUntil ([&model] { return phazite::getPluginsLoading (model).isEmpty(); }));

    // Its gestures counted as they come, so that the test ends once the gesture has: a parameter goes in no gesture.
    const auto instrument = phazite::getInstrument (song.context, track);
    REQUIRE (instrument.has_value());
    auto* instance = phazite::findPluginInstance (model, instrument->id);
    REQUIRE (instance != nullptr);
    auto held = 0;
    const auto listening = instance->onGesture;
    instance->onGesture = [&held, listening] (int parameter, bool starting)
    {
        held += starting ? 1 : -1;

        if (listening != nullptr)
            listening (parameter, starting);
    };

    const RenderingAhead switched (true);
    std::int64_t before = 0, after = 0;
    auto told = false;

    playBlocks (song, condition, 300,
                [&] (int block)
                {
                    if (block == 150)
                        before = getMadeTo (track) - getEngine().getClock();

                    // Once the helper has told the gesture, which it plays ahead of the playhead.
                    if (block == 200)
                        told = phazite::test::dispatchMessagesUntil ([&track] { return findState (track)->getMovesByHand() > 0; });

                    if (block == 240)
                        after = getMadeTo (track) - getEngine().getClock();

                    playAhead (track, 1 << 20);
                });

    CHECK (phazite::test::dispatchMessagesUntil ([&held] { return held == 0; }));
    instance->onGesture = listening;
    CHECK (before > condition.blockSize);
    CHECK (told);
    CHECK (after <= 0);
}

TEST_CASE ("A track that holds a note played live into it plays live until the note ends, whichever track live MIDI went to "
           "meanwhile")
{
    // Live MIDI to a track whose sound is only what is played live into it, a note held there past the 2 s a note played
    // live keeps it live; then live MIDI moved to another track a block before the held notes are let go of (as the
    // selection moves, a block may come between the two), against the same notes let go of with live MIDI still on the
    // track: the note ends where it ends, within the block its end comes in (a live note is placed in its block by when it
    // came, in real time), not when what was made ahead meanwhile runs out.
    const PlaybackCondition condition { "48 kHz in blocks of 256", 48000, 256, 120 };
    const auto playedAt = 20, movedAt = 420, blocks = 560;
    using Type = phazite::devices::NoteEvent::Type;
    const auto play = [&] (bool moved)
    {
        TestSong song;
        song.setTempo (120.0);
        const auto held = song.firstTrack;
        song.setInstrument (held, phazite::devices::Synth::typeID);
        song.addMidiClip (held, 0.0, 64.0); // nothing in it: what sounds is played live
        const auto other = song.addTrack ("Other");
        song.setInstrument (other, phazite::devices::Synth::typeID);
        song.addMidiClip (other, 0.0, 64.0);
        auto& model = *phazite::findSong (song.context);
        const RenderingAhead switched (true);
        return playBlocks (song, condition, blocks,
                           [&] (int block)
                           {
                               if (block == 1)
                                   REQUIRE (phazite::setLiveMidiTrack (model, held));

                               if (block == playedAt)
                                   getEngine().playLive (getStripID (held), { Type::noteOn, 0, 72, 0.8f });

                               if (moved && block == movedAt)
                                   getEngine().setLiveTrack (getStripID (other));

                               if (block == movedAt + 1)
                                   getEngine().endLive (getStripID (held));

                               playAhead (held, 1 << 20);
                           });
    };

    // The last sample of the note's release.
    const auto findEnd = [] (const juce::AudioBuffer<float>& audio)
    {
        for (int i = audio.getNumSamples(); --i >= 0;)
            if (std::abs (audio.getSample (0, i)) > 1.0e-3f || std::abs (audio.getSample (1, i)) > 1.0e-3f)
                return i;

        return -1;
    };

    const auto stayed = findEnd (play (false));
    const auto moved = findEnd (play (true));
    REQUIRE (stayed > (movedAt + 1) * condition.blockSize);
    REQUIRE (stayed < blocks * condition.blockSize - condition.blockSize);
    CHECK (std::abs (moved - stayed) <= 2 * condition.blockSize);
}
