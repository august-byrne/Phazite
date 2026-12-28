// SPDX-License-Identifier: AGPL-3.0-or-later
// Golden renders of the mixer (tests/golden/renders, RenderHarness.h): a sidechain, a send before the fader, a send's lane,
// mute and solo, delay compensation across two paths, each of Phazite's effects, a frozen track and an export's stems, in songs
// made through the model (TestSong.h). Most are renders of a change, whose check compares the song before and after it.
#include "RenderHarness.h"
#include "TestSong.h"
#include "devices/age/Age.h"
#include "devices/delay/Delay.h"
#include "devices/drums/DrumSampler.h"
#include "devices/dsp/NoteValues.h"
#include "devices/dynamics/Compressor.h"
#include "devices/dynamics/Limiter.h"
#include "devices/dynamics/Multiband.h"
#include "devices/eq/Equalizer.h"
#include "devices/filter/FilterEffect.h"
#include "devices/motion/Motion.h"
#include "devices/pitch/Pitch.h"
#include "devices/reverb/Reverb.h"
#include "devices/saturation/Saturator.h"
#include "devices/stereo/Stereo.h"
#include "devices/synth/Synth.h"
#include "devices/time/Time.h"
#include "devices/vocoder/Vocoder.h"
#include "model/arrangement/PlaylistModel.h"
#include "model/base/internal/Schema.h"
#include "model/mixer/ContainerModel.h"
#include "model/mixer/FreezeModel.h"
#include "model/mixer/MixerModel.h"
#include "model/mixer/internal/Mixer.h"
#include "model/project/internal/ProjectContext.h"
#include "player/mixer/PlayedLevels.h"
#include "player/project/Export.h"
#include "player/project/internal/Export.h"

#include <algorithm>
#include <optional>
#include <utility>
#include <vector>

using phazite::test::Fingerprint;
using phazite::test::TestSong;

namespace
{
using phazite::test::changesLevel;
using phazite::test::differSomewhere;
using phazite::test::floorDb;
using phazite::test::isBetween;
using phazite::test::isLouder;

juce::String aboutGolden (const juce::String& about)
{
    return "Golden render (tests/GoldenMixerTests.cpp): " + about + " Regenerate with PHAZITE_UPDATE_GOLDEN=1 (CLAUDE.md).";
}

void checkChange (TestSong& song, const std::function<void()>& change, const char* name, const juce::String& about,
                  const phazite::test::ChangeCheck& check, const juce::String& liveDiffers = {})
{
    phazite::test::checkGoldenChange (song.context, change, { name, aboutGolden (about), 4.0, {} }, check, liveDiffers);
}

juce::File writeTone (TestSong& song, const char* name, double frequency)
{
    return phazite::test::writeSound (song.getSoundsFolder().getChildFile (juce::String (name) + ".wav"), 4.0, frequency, 0.25f);
}

// Clicks every half second for 4 s, each a single sample at half of full scale, written as writeSound() writes tones. Its
// name has no tempo in it, so its clip plays it as it is.
juce::File writeTicks (const juce::File& file)
{
    constexpr double sampleRate = 44100.0;
    juce::AudioBuffer<float> buffer (1, (int) (4.0 * sampleRate));
    buffer.clear();

    for (int tick = 0; tick < 8; ++tick)
        buffer.setSample (0, (int) (tick * 0.5 * sampleRate) + 100, 0.5f);

    file.getParentDirectory().createDirectory();
    file.deleteFile();
    std::unique_ptr<juce::OutputStream> stream = std::make_unique<juce::FileOutputStream> (file);
    auto writer = juce::WavAudioFormat().createWriterFor (
        stream, juce::AudioFormatWriterOptions {}.withSampleRate (sampleRate).withNumChannels (1).withBitsPerSample (24));
    REQUIRE (writer != nullptr);
    writer->writeFromAudioSampleBuffer (buffer, 0, buffer.getNumSamples());
    return file;
}

// The source that each effect's golden render plays through the effect, on the master: at 120 BPM, two bars of kick and
// snare on the drum sampler, and stabs of a chord on the synth, panned a little right, off the beat with silence between.
void addEffectSource (TestSong& song)
{
    song.setTempo (120.0);
    const auto drums = song.firstTrack;
    song.rename (drums, "Drums");
    song.setInstrument (drums, phazite::devices::DrumSampler::typeID);
    const auto beat = song.addMidiClip (drums, 0.0, 8.0);

    for (int beatNumber = 0; beatNumber < 8; ++beatNumber)
        song.addNote (beat, beatNumber % 2 == 0 ? 36 : 38, beatNumber, 0.25);

    const auto synth = song.addTrack ("Synth");
    song.setInstrument (synth, phazite::devices::Synth::typeID);
    song.setPan (synth, 0.3f);
    const auto stabs = song.addMidiClip (synth, 0.0, 8.0);

    for (int beatNumber = 0; beatNumber < 8; beatNumber += 2)
        song.addChord (stabs, { 60, 64, 67 }, beatNumber + 0.5, 0.5);
}

// One of Phazite's effects on the master, as it is made but for the settings given, which make it audible on the source.
// One that can't sound live as its render does says why (RenderHarness.h: liveDiffers).
void checkEffect (const char* typeID, const char* name, std::initializer_list<std::pair<const char*, float>> settings,
                  const juce::String& about, const juce::String& liveDiffers = {})
{
    TestSong song;
    addEffectSource (song);
    checkChange (
        song,
        [&song, typeID, settings]
        {
            const auto effect = song.addEffect ({}, typeID);

            for (const auto& [parameter, value] : settings)
                song.setParameter (effect, parameter, value);
        },
        name, about,
        [] (const Fingerprint& before, const Fingerprint& after)
        {
            const auto changes = differSomewhere (before, after, 1.0f);
            CHECK_MESSAGE (changes, "the effect should change the sound somewhere by more than 1 dB");
            return isBetween (after, 1, -60.0f, 6.0f, "the song plays through it") && changes;
        },
        liveDiffers);
}

// Reads the first seconds of a WAV file in stereo (a mono file on both sides).
juce::AudioBuffer<float> readStart (const juce::File& file, double seconds)
{
    const std::unique_ptr<juce::AudioFormatReader> reader (
        juce::WavAudioFormat().createReaderFor (file.createInputStream().release(), true));
    REQUIRE (reader != nullptr);
    const auto samples = (int) (seconds * reader->sampleRate);
    REQUIRE (reader->lengthInSamples >= samples);
    juce::AudioBuffer<float> audio (2, samples);
    REQUIRE (reader->read (&audio, 0, samples, 0, true, true));
    return audio;
}
} // namespace

TEST_SUITE ("golden")
{
    TEST_CASE ("Golden render: a tone ducks under a kick it listens to through its compressor's sidechain")
    {
        TestSong song;
        song.setTempo (120.0);
        const auto bass = song.firstTrack;
        song.rename (bass, "Bass");
        song.addAudioClip (bass, writeTone (song, "Bass", 110.0), 0.0);

        // The drum sampler's default kit, as one click on Duck Under hears it: its kick's long boom mustn't hold the tone down
        // through the beat.
        const auto kick = song.addTrack ("Kick");
        song.setInstrument (kick, phazite::devices::DrumSampler::typeID);
        const auto clip = song.addMidiClip (kick, 0.0, 8.0);

        for (int beatNumber = 0; beatNumber < 8; ++beatNumber)
            song.addNote (clip, 36, beatNumber, 0.25);

        phazite::toggleMute (song.context, kick); // only the ducking is heard: a sidechain hears its source muted too
        checkChange (
            song, [&song, bass, kick] { REQUIRE (phazite::duckUnder (song.context, bass, kick).isValid()); }, "sidechain",
            "a 110 Hz tone ducking under a kick, muted, that its compressor's sidechain listens to.",
            [] (const Fingerprint& before, const Fingerprint& after)
            {
                auto ok = changesLevel (before, after, 10, -3.0f, "the tone ducks as the kick hits");
                return isLouder (after, 8, 10, 3.0f, "the tone comes back up between the kicks") && ok;
            });
    }

    TEST_CASE ("Golden render: a tone ducks under a kick it listens to through the sidechain of a compressor in a container")
    {
        // As the render above, the compressor in the second chain of a container, the first muted (so that what is heard
        // is the compressor's): in a later chain, it hears the kick as it would on the tone's channel.
        TestSong song;
        song.setTempo (120.0);
        const auto bass = song.firstTrack;
        song.rename (bass, "Bass");
        song.addAudioClip (bass, writeTone (song, "Bass", 110.0), 0.0);
        const auto kick = song.addTrack ("Kick");
        song.setInstrument (kick, phazite::devices::DrumSampler::typeID);
        const auto clip = song.addMidiClip (kick, 0.0, 8.0);

        for (int beatNumber = 0; beatNumber < 8; ++beatNumber)
            song.addNote (clip, 36, beatNumber, 0.25);

        phazite::toggleMute (song.context, kick);
        const auto container = phazite::addContainer (song.context, bass);
        REQUIRE (container.isValid());
        const auto second = phazite::addChain (song.context, container);
        REQUIRE (second.isValid());
        phazite::toggleChainMute (song.context, phazite::getChains (song.context, container).front().id);
        phazite::addEffectToChain (song.context, second, song.findDeviceType (phazite::devices::Compressor::typeID));
        const auto inSecond = phazite::getChain (song.context, second);
        REQUIRE (inSecond.has_value());
        REQUIRE (inSecond->devices.size() == 1);
        const auto compressor = inSecond->devices.front().id;

        checkChange (
            song, [&song, compressor, kick] { phazite::setSidechainSource (song.context, compressor, kick); }, "sidechain-in-container",
            "a 110 Hz tone ducking under a kick, muted, that the sidechain of a compressor in the second chain of a container on "
            "the tone listens to, its first chain muted.",
            [] (const Fingerprint& before, const Fingerprint& after)
            {
                auto ok = changesLevel (before, after, 10, -3.0f, "the tone ducks as the kick hits");
                return isLouder (after, 8, 10, 3.0f, "the tone comes back up between the kicks") && ok;
            });
    }

    TEST_CASE ("Golden render: a send before the fader feeds the track it goes to with the fader down")
    {
        TestSong song;
        song.setTempo (120.0);
        const auto track = song.firstTrack;
        song.addAudioClip (track, writeTone (song, "Tone", 440.0), 0.0);
        song.addEffectTrack (track, phazite::devices::Reverb::typeID, 0.0f);
        song.setVolume (track, -100.0f);
        const auto sends = phazite::getSends (song.context, track);
        REQUIRE (sends.size() == 1);

        checkChange (
            song, [&song, send = sends.front().id] { phazite::setPreFader (song.context, send, true); }, "send-pre-fader",
            "a tone with its fader down, its send to a reverb's track switched to before the fader.",
            [] (const Fingerprint& before, const Fingerprint& after)
            {
                auto ok = isBetween (before, 20, -100.0f, floorDb, "after the fader, the send sends nothing");
                return isBetween (after, 20, -40.0f, 6.0f, "before the fader, it sends the tone to the reverb") && ok;
            });
    }

    TEST_CASE ("Golden render: a send's lane brings its reverb's track in from silence, along the fader's travel")
    {
        // Known bug 192: the engine played a send at its level set by hand, whatever its lane drew.
        TestSong song;
        song.setTempo (120.0);
        const auto track = song.firstTrack;
        song.addAudioClip (track, writeTone (song, "Tone", 440.0), 0.0);
        song.addEffectTrack (track, phazite::devices::Reverb::typeID, 0.0f);
        song.setVolume (track, -100.0f);
        const auto sends = phazite::getSends (song.context, track);
        REQUIRE (sends.size() == 1);
        phazite::setPreFader (song.context, sends.front().id, true);
        const phazite::ParameterRef level { sends.front().id, phazite::schema::sendLevelParameter };

        checkChange (
            song,
            [&song, &level]
            {
                song.addAutomation (level, { { phazite::BeatPosition(), 0.0f },
                                             { phazite::BeatPosition::fromBeats (6.0), phazite::decibelsToFaderPosition (0.0f) } });
            },
            "send-automated",
            "a tone with its fader down, sent before the fader to a reverb's track, the send's lane a straight line from silence to "
            "0 dB over three seconds.",
            [] (const Fingerprint& before, const Fingerprint& after)
            {
                auto ok = changesLevel (before, after, 5, -20.0f, "early on, the lane holds the send nearly silent");
                return isLouder (after, 35, 10, 10.0f, "the return comes up as the lane rises") && ok;
            });
    }

    TEST_CASE ("Golden render: a bus sends to a reverb's track before its fader, which is down")
    {
        TestSong song;
        song.setTempo (120.0);
        const auto track = song.firstTrack;
        song.addAudioClip (track, writeTone (song, "Tone", 440.0), 0.0);
        const auto bus = song.addBus ("Bus", { track });
        song.setVolume (bus, -100.0f);

        checkChange (
            song,
            [&song, bus]
            {
                song.addEffectTrack (bus, phazite::devices::Reverb::typeID, 0.0f);
                const auto sends = phazite::getSends (song.context, bus);
                REQUIRE (sends.size() == 1);
                phazite::setPreFader (song.context, sends.front().id, true);
            },
            "bus-send", "a tone in a bus with its fader down, the bus given a send before its fader to a reverb's track.",
            [] (const Fingerprint& before, const Fingerprint& after)
            {
                auto ok = isBetween (before, 20, -100.0f, floorDb, "the bus's fader down, nothing plays");
                return isBetween (after, 20, -40.0f, 6.0f, "the bus sends the tone to the reverb") && ok;
            });
    }

    TEST_CASE ("Golden render: a track plays into another through its filter, and a reverb's track into a bus whose fader is down")
    {
        // Lead, a 1760 Hz tone in the middle; Fed, a 220 Hz tone hard right through a low-pass at 400 Hz, sending to a reverb's
        // track. Lead played into Fed goes right, through the filter; the sent-to track played into a bus whose fader is
        // down goes quiet: the left side falls silent.
        TestSong song;
        song.setTempo (120.0);
        const auto fed = song.firstTrack;
        song.rename (fed, "Fed");
        song.addAudioClip (fed, writeTone (song, "Low", 220.0), 0.0);
        song.setPan (fed, 1.0f);
        const auto filter = song.addEffect (fed, phazite::devices::FilterEffect::typeID);
        song.setParameter (filter, "cutoff", 400.0f);
        const auto lead = song.addTrack ("Lead");
        song.addAudioClip (lead, writeTone (song, "High", 1760.0), 0.0);
        const auto reverb = song.addEffectTrack (fed, phazite::devices::Reverb::typeID, 0.0f);
        const auto quiet = song.addBus ("Quiet", { song.addTrack ("Silent") });
        song.setVolume (quiet, -100.0f);

        checkChange (
            song,
            [&song, lead, fed, reverb, quiet]
            {
                phazite::setOutput (song.context, lead, fed);
                phazite::setOutput (song.context, reverb, quiet);
                REQUIRE (phazite::getOutput (*phazite::findSong (song.context), lead) == fed);
                REQUIRE (phazite::getOutput (*phazite::findSong (song.context), reverb) == quiet);
            },
            "track-into-track",
            "a high tone in the middle played into a low tone's track hard right, through its low-pass, and the "
            "reverb's track it sends to played into a bus whose fader is down.",
            [] (const Fingerprint& before, const Fingerprint& after)
            {
                const auto leftBefore = before[20].rms[0] > -40.0f;
                const auto leftSilent = after[20].rms[0] < floorDb;
                const auto rightPlays = after[20].rms[1] > -40.0f;
                CHECK_MESSAGE (leftBefore, "before, the high tone and the reverb play on the left");
                CHECK_MESSAGE (leftSilent, "into Fed, it plays on the right alone, and the reverb no more");
                CHECK_MESSAGE (rightPlays, "Fed plays, with what comes into it");
                return leftBefore && leftSilent && rightPlays;
            });
    }

    TEST_CASE ("Golden render: a track without an output is heard through its sends, into a track that plays its own synth and into a "
               "bus, and under a solo of each")
    {
        // Lead, a 1760 Hz tone; Fed, its own synth's low note hard right, through a low-pass at 1 kHz; In, a 220 Hz tone in
        // a bus hard left at -6 dB. Lead given no output, and a send into Fed and one into the bus: it is heard on the
        // right through Fed's filter, with Fed's note, and on the left through the bus, with In. Then Lead soloed, Fed's
        // note and In silent; Fed, the left side silent; and the bus, the right.
        TestSong song;
        song.setTempo (120.0);
        const auto fed = song.firstTrack;
        song.rename (fed, "Fed");
        song.setInstrument (fed, phazite::devices::Synth::typeID);
        song.addNote (song.addMidiClip (fed, 0.0, 8.0), 45, 0.0, 8.0);
        song.setPan (fed, 1.0f);
        const auto filter = song.addEffect (fed, phazite::devices::FilterEffect::typeID);
        song.setParameter (filter, "cutoff", 1000.0f);
        const auto lead = song.addTrack ("Lead");
        song.addAudioClip (lead, writeTone (song, "High", 1760.0), 0.0);
        const auto in = song.addTrack ("In");
        song.addAudioClip (in, writeTone (song, "Low", 220.0), 0.0);
        const auto bus = song.addBus ("Bus", { in });
        song.setVolume (bus, -6.0f);
        song.setPan (bus, -1.0f);

        const auto sideOf = [] (const Fingerprint& played, size_t side) { return played[20].rms[side]; };

        checkChange (
            song,
            [&song, lead, fed, bus]
            {
                phazite::setNoOutput (song.context, lead);
                song.addSend (lead, fed, 0.0f);
                song.addSend (lead, bus, 0.0f);
            },
            "no-output-sends",
            "a high tone's track without an output, sending to a track that plays a low note on its own synth hard right, through its "
            "low-pass, and into a bus hard left that holds a low tone.",
            [&sideOf] (const Fingerprint& before, const Fingerprint& after)
            {
                const auto bothSides = sideOf (after, 0) > -40.0f && sideOf (after, 1) > -40.0f;
                CHECK_MESSAGE (bothSides, "the tone and what it is sent beside play on both sides");
                return bothSides && differSomewhere (before, after, 1.0f);
            });

        const auto solo = [&] (phazite::TrackID track, const char* name, const juce::String& about, bool left, bool right)
        {
            checkChange (
                song, [&song, track] { phazite::toggleSoloAlone (song.context, track); }, name, about,
                [&] (const Fingerprint&, const Fingerprint& after)
                {
                    const auto isLeftRight = (sideOf (after, 0) > floorDb) == left && (sideOf (after, 1) > floorDb) == right;
                    CHECK_MESSAGE (isLeftRight, "the soloed channel plays where its sound goes, and nothing else");
                    return isLeftRight;
                });
        };

        solo (lead, "solo-through-sends",
              "the render before (no-output-sends) with the high tone soloed: heard through both it is sent to, the synth's note and the "
              "low tone silent.",
              true, true);
        solo (fed, "solo-sent-to", "the same with the track of the synth soloed: its note and the tone sent to it, the bus silent.", false,
              true);
        solo (bus, "solo-bus-sent-to", "the same with the bus soloed: its tone and the one sent to it, the synth silent.", true, false);
    }

    TEST_CASE ("Golden render: a soloed track plays alone, and a muted one never")
    {
        TestSong song;
        song.setTempo (120.0);
        const auto left = song.firstTrack;
        song.rename (left, "Left");
        song.addAudioClip (left, writeTone (song, "Low", 220.0), 0.0);
        song.setPan (left, -1.0f);
        const auto right = song.addTrack ("Right");
        song.addAudioClip (right, writeTone (song, "High", 440.0), 0.0);
        song.setPan (right, 1.0f);
        const auto middle = song.addTrack ("Middle");
        song.addAudioClip (middle, writeTone (song, "Higher", 660.0), 0.0);

        checkChange (
            song,
            [&song, right, middle]
            {
                phazite::toggleSolo (song.context, right);
                phazite::toggleMute (song.context, middle);
            },
            "mute-solo", "three tones, left, right and in the middle: the right one soloed, the middle one muted.",
            [] (const Fingerprint& before, const Fingerprint& after)
            {
                const auto leftBefore = before[20].rms[0] > -40.0f;
                const auto leftSilent = after[20].rms[0] < floorDb;
                const auto rightPlays = after[20].rms[1] > -40.0f;
                CHECK_MESSAGE (leftBefore, "before, the left side plays");
                CHECK_MESSAGE (leftSilent, "with the right track soloed and the middle one muted, the left side is silent");
                CHECK_MESSAGE (rightPlays, "the soloed track plays");
                return leftBefore && leftSilent && rightPlays;
            });
    }

    TEST_CASE ("Golden render: delay compensation lines up a path through a device that looks ahead with one without")
    {
        TestSong song;
        song.setTempo (120.0);
        const auto ticks = writeTicks (song.getSoundsFolder().getChildFile ("Ticks.wav"));
        const auto through = song.firstTrack;
        song.rename (through, "Through");
        song.addAudioClip (through, ticks, 0.0);
        const auto straight = song.addTrack ("Straight");
        song.addAudioClip (straight, ticks, 0.0);

        checkChange (
            song, [&song, through] { song.addEffect (through, phazite::devices::Limiter::typeID); }, "latency",
            "clicks on two tracks, one through Phazite's limiter, which looks ahead, lined up by delay compensation.",
            [] (const Fingerprint& before, const Fingerprint& after)
            {
                const auto lined = ! differSomewhere (before, after, 0.2f);
                CHECK_MESSAGE (lined, "the two paths' clicks should add up as they did without the limiter");
                return lined;
            });

        // Both clicks come out together, and on time: all of the song waits for the limiter, and a render plays ahead by as
        // much (Engine::render()).
        CHECK (phazite::getDelayCompensation (song.context).seconds > 0.001);
        const auto audio = phazite::test::makeReferenceEngine()->render (song.context, 4.0);
        auto first = 0;

        while (first < audio.getNumSamples() && std::abs (audio.getSample (0, first)) < 1.0e-3f)
            ++first;

        CHECK (first == 100);
    }

    TEST_CASE ("Golden render: Phazite's delay on a beat and stabs")
    {
        checkEffect (phazite::devices::Delay::typeID, "effect-delay", {}, "Phazite's delay as it is made, on a beat and chord stabs.");
    }

    TEST_CASE ("Golden render: Phazite's compressor on a beat and stabs")
    {
        // Its curve turning down from -36 dB, its corner there: about 1.6:1 to -13.5 dB out at 0 dB, then 4:1.
        const auto corner = phazite::devices::curves::axisForDecibels (-36.0f);
        const auto zero = phazite::devices::curves::axisForDecibels (0.0f);
        checkEffect (phazite::devices::Compressor::typeID, "effect-compressor",
                     { { "points", 4.0f },
                       { "point2X", corner },
                       { "point2Y", corner },
                       { "point3X", zero },
                       { "point3Y", 0.6454643f },
                       { "point3Tension", 0.0013359f },
                       { "point4X", 1.0f },
                       { "point4Y", 0.6872495f } },
                     "Phazite's compressor turning down from -36 dB, on a beat and chord stabs.");
    }

    TEST_CASE ("Golden render: Phazite's limiter on a beat and stabs")
    {
        checkEffect (phazite::devices::Limiter::typeID, "effect-limiter", { { "gain", 18.0f } },
                     "Phazite's limiter, 18 dB of gain into it, on a beat and chord stabs.");
    }

    TEST_CASE ("Golden render: Phazite's multiband on a beat and stabs")
    {
        checkEffect (phazite::devices::Multiband::typeID, "effect-multiband", { { "masterPre", 12.0f } },
                     "Phazite's multiband, 12 dB into its master band's limiter at 0 dB, on a beat and chord stabs.");
    }

    TEST_CASE ("Golden render: Phazite's EQ on a beat and stabs")
    {
        checkEffect (phazite::devices::Equalizer::typeID, "effect-eq", { { "band2On", 1.0f }, { "band2Gain", 12.0f } },
                     "Phazite's EQ, its second band raised 12 dB, on a beat and chord stabs.");
    }

    TEST_CASE ("Golden render: Phazite's filter on a beat and stabs")
    {
        checkEffect (phazite::devices::FilterEffect::typeID, "effect-filter", { { "cutoff", 500.0f } },
                     "Phazite's filter at 500 Hz, on a beat and chord stabs.");
    }

    TEST_CASE ("Golden render: Phazite's Motion as a flanger on a beat and stabs")
    {
        // The flanger as it was made before it was Motion's mode: its delay swept down from 3 ms by 70 % in time with the
        // song, two bars a sweep, the right side a quarter of a cycle ahead, fed back 30 %, at the default Mix.
        using phazite::devices::Motion;
        checkEffect (Motion::typeID, "effect-motion-flanger",
                     { { "mode", (float) Motion::Mode::flanger },
                       { "delay", 3.0f },
                       { "depth", 0.7f },
                       { "sync", 1.0f },
                       { "division", (float) phazite::devices::dsp::twoBarsNoteValue },
                       { "feedback", 0.3f },
                       { "stereo", 0.5f } },
                     "Phazite's Motion as a flanger, swept down from 3 ms in time with the song, on a beat and chord stabs.");
    }

    TEST_CASE ("Golden render: Phazite's Motion as a chorus on a beat and stabs")
    {
        // The string machines' ensemble: three copies a side, a third of a cycle apart, with their shimmer.
        checkEffect (phazite::devices::Motion::typeID, "effect-motion-chorus", { { "voices", 2.0f }, { "shimmer", 1.0f } },
                     "Phazite's Motion as a chorus in Ensemble, its three copies a side, on a beat and chord stabs.");
    }

    TEST_CASE ("Golden render: Phazite's Motion as a phaser on a beat and stabs")
    {
        // The phaser as it was made before it was Motion's mode: two notches swept around 800 Hz by 60 % in time with the
        // song, a bar a sweep, by a sine, the right side a quarter of a cycle ahead, fed back 30 %, at the default Mix.
        using phazite::devices::Motion;
        checkEffect (Motion::typeID, "effect-motion-phaser",
                     { { "mode", (float) Motion::Mode::phaser },
                       { "depth", 0.6f },
                       { "sync", 1.0f },
                       { "shape", 0.0f },
                       { "feedback", 0.3f / Motion::phaserFeedback },
                       { "stereo", 0.5f } },
                     "Phazite's Motion as a phaser, two notches swept around 800 Hz in time with the song, on a beat and chord stabs.");
    }

    TEST_CASE ("Golden render: Phazite's reverb on a beat and stabs")
    {
        checkEffect (phazite::devices::Reverb::typeID, "effect-reverb", {}, "Phazite's reverb as it is made, on a beat and chord stabs.");
    }

    TEST_CASE ("Golden render: Phazite's reverb in its Impulse space, a Reverse swell, on a beat and stabs")
    {
        checkEffect (phazite::devices::Reverb::typeID, "effect-reverb-reverse",
                     { { "mode", (float) phazite::devices::Reverb::impulse },
                       { "source", (float) phazite::devices::impulse::Source::reverse },
                       { "decay", 1.5f } },
                     "Phazite's reverb in its Impulse space, a Reverse swell of 1.5 s (noise from a fixed seed), on a beat and chord "
                     "stabs.",
                     "live, the Impulse space's response is made on the reverb's own thread, which the message thread wakes, and glides in "
                     "once it is ready, where a render makes it as it starts (ImpulseSpace.h); the harness plays live with no turn "
                     "of the message loop, so its wet side stays silent there (RealtimeAuditTests.cpp and ReverbImpulseTests.cpp "
                     "play it live with one)");
    }

    TEST_CASE ("Golden render: Phazite's saturator on a beat and stabs")
    {
        checkEffect (phazite::devices::Saturator::typeID, "effect-saturator", { { "drive", 24.0f } },
                     "Phazite's saturator driven 24 dB, on a beat and chord stabs.");
    }

    TEST_CASE ("Golden render: Phazite's saturator's band, driven and lifted, on a beat and stabs")
    {
        checkEffect (
            phazite::devices::Saturator::typeID, "effect-saturator-band",
            { { "band", 1.0f }, { "bandLow", 2000.0f }, { "drive", 24.0f }, { "colour", 0.5f }, { "output", 9.5f }, { "quality", 1.0f } },
            "Phazite's saturator with its band from 2 kHz driven 24 dB, lopsided, and lifted 9.5 dB, at 4x, on a beat and chord "
            "stabs: what the exciter did.");
    }

    TEST_CASE ("Golden render: Phazite's Age, a record, on a beat and stabs")
    {
        checkEffect (
            phazite::devices::Age::typeID, "effect-age",
            { { "wow", 15.0f },
              { "flutter", 4.0f },
              { "distortion", 0.6f },
              { "highCut", 5000.0f },
              { "crackle", -18.0f },
              { "density", 20.0f },
              { "hiss", -50.0f } },
            "Phazite's Age, a record with a deep wow and some flutter, its groove distorting and its band to 5 kHz, crackling 20 times a "
            "second, on a beat and chord stabs.");
    }

    TEST_CASE ("Golden render: Phazite's Age, a record at half mix, its Bass Mono on, on a beat and stabs")
    {
        checkEffect (phazite::devices::Age::typeID, "effect-age-half-mix",
                     { { "wow", 8.0f }, { "distortion", 0.5f }, { "bassMono", 150.0f }, { "mix", 0.5f } },
                     "Phazite's Age, a record half and half with the sound, its wow and groove distortion on and the lows mono under "
                     "150 Hz, on a beat and chord stabs.");
    }

    TEST_CASE ("Golden render: Phazite's Age, a tape, on a beat and stabs")
    {
        checkEffect (phazite::devices::Age::typeID, "effect-age-tape",
                     { { "medium", 1.0f },
                       { "wow", 8.0f },
                       { "flutter", 3.0f },
                       { "distortion", 0.7f },
                       { "headBump", 3.0f },
                       { "hiss", -50.0f },
                       { "dropouts", 0.6f },
                       { "highCut", 9000.0f } },
                     "Phazite's Age, a tape drifting and fluttering, driven, its head bump at 3 dB, hissing and dropping out, its band to "
                     "9 kHz, on a beat and chord stabs.");
    }

    TEST_CASE ("Golden render: Phazite's compressor driven in Tube at half mix, on a beat and stabs")
    {
        // Its curve turning down from -24 dB (about 2.3:1 to -13.5 dB out at 0 dB, then 4:1), Tube's colour and the drive's
        // curve in, half and half with the sound.
        const auto corner = phazite::devices::curves::axisForDecibels (-24.0f);
        checkEffect (phazite::devices::Compressor::typeID, "effect-compressor-driven",
                     { { "points", 4.0f },
                       { "point2X", corner },
                       { "point2Y", corner },
                       { "point3X", phazite::devices::curves::axisForDecibels (0.0f) },
                       { "point3Y", 0.6454643f },
                       { "point4X", 1.0f },
                       { "point4Y", 0.6872495f },
                       { "character", (float) phazite::devices::Compressor::Character::tube },
                       { "drive", 0.6f },
                       { "mix", 0.5f } },
                     "Phazite's compressor in Tube, turning down from -24 dB and driven 60 %, at half mix, on a beat and chord stabs.");
    }

    TEST_CASE ("Golden render: Phazite's multiband with its bands' saturation on, on a beat and stabs")
    {
        checkEffect (phazite::devices::Multiband::typeID, "effect-multiband-saturated",
                     { { "midSaturation", 0.6f }, { "highSaturation", -0.5f }, { "midPre", 9.0f }, { "masterSaturation", 0.3f } },
                     "Phazite's multiband, its mid band driven 9 dB into its saturation, its high band and its master saturating too, "
                     "on a beat and chord stabs.");
    }

    TEST_CASE ("Golden render: Phazite's Stereo on a beat and stabs")
    {
        checkEffect (phazite::devices::Stereo::typeID, "effect-stereo", { { "width", 2.0f } },
                     "Phazite's Stereo at twice the width, on a beat and chord stabs panned a little right.");
    }

    TEST_CASE ("Golden render: Phazite's Time in each mode on a beat and stabs")
    {
        checkEffect (phazite::devices::Time::typeID, "effect-time-half-speed", {},
                     "Phazite's Time as it is made, half-note loops at half speed on the song's grid, on a beat and chord stabs.");
        checkEffect (phazite::devices::Time::typeID, "effect-time-stutter",
                     { { "mode", 1.0f }, { "slice", 2.0f }, { "every", 1.0f }, { "gate", 0.7f }, { "pitch", 5.0f } },
                     "Phazite's Time stuttering sixteenths, a new slice each beat, gated to 70 % and climbing a fourth, on a beat and "
                     "chord stabs.");
        checkEffect (phazite::devices::Time::typeID, "effect-time-tape-stop", { { "mode", 2.0f }, { "stop", 4000.0f }, { "curve", 0.5f } },
                     "Phazite's Time stopping like a tape over 4 s, holding its speed and then falling, on a beat and chord stabs.");
    }

    TEST_CASE ("Golden render: Phazite's vocoder on a beat and stabs")
    {
        checkEffect (phazite::devices::Vocoder::typeID, "effect-vocoder", {},
                     "Phazite's vocoder as it is made, its buzz speaking with a beat and chord stabs.");
    }

    TEST_CASE ("Golden render: Phazite's Pitch in Voice and in Bass on lines, and in Chords on a beat and stabs")
    {
        using phazite::devices::Pitch;

        // One voice, as Voice and Bass follow: the Synth as it is made, a line of notes with a rest in it.
        const auto checkLine = [] (std::initializer_list<int> notes, std::initializer_list<std::pair<const char*, float>> settings,
                                   const char* name, const char* about)
        {
            TestSong song;
            song.setTempo (120.0);
            song.setInstrument (song.firstTrack, phazite::devices::Synth::typeID);
            const auto line = song.addMidiClip (song.firstTrack, 0.0, 8.0);
            auto beat = 0.0;

            for (const auto note : notes)
                song.addNote (line, note, beat++, 0.9);

            checkChange (
                song,
                [&song, settings]
                {
                    const auto effect = song.addEffect ({}, Pitch::typeID);

                    for (const auto& [parameter, value] : settings)
                        song.setParameter (effect, parameter, value);
                },
                name, about,
                [] (const Fingerprint& before, const Fingerprint& after)
                {
                    const auto changes = differSomewhere (before, after, 1.0f);
                    CHECK_MESSAGE (changes, "the effect should change the sound somewhere by more than 1 dB");
                    return isBetween (after, 1, -60.0f, 6.0f, "the line plays through it") && changes;
                });
        };

        checkLine ({ 57, 60, 62, 64, 62, 60, 55 }, { { "pitch", 7.0f }, { "formant", -3.0f } }, "effect-pitch-voice",
                   "Phazite's Pitch on a synth's line, a fifth up, its formants three semitones down.");
        checkLine ({ 28, 31, 33, 28, 26, 31, 40 },
                   { { "mode", (float) Pitch::Mode::bass }, { "pitch", 12.0f }, { "keepFormants", 0.0f }, { "mix", 0.4f } },
                   "effect-pitch-bass", "Phazite's Pitch in Bass on a synth's low line, an octave above it beside it.");
        checkEffect (Pitch::typeID, "effect-pitch-chords", { { "mode", (float) Pitch::Mode::chords }, { "pitch", -5.0f } },
                     "Phazite's Pitch in Chords, a fourth down, on a beat and chord stabs.");
    }

    TEST_CASE ("Golden render: a frozen track plays its file as it played live")
    {
        TestSong song;
        song.setTempo (120.0);
        const auto track = song.firstTrack;
        song.setInstrument (track, phazite::devices::Synth::typeID);
        song.addEffect (track, phazite::devices::Reverb::typeID);
        const auto clip = song.addMidiClip (track, 0.0, 4.0);
        song.addChord (clip, { 60, 64, 67 }, 0.0, 2.0);
        song.addChord (clip, { 62, 65, 69 }, 2.0, 2.0);

        checkChange (
            song,
            [&song, track]
            {
                song.context.getSongSelection().selectOnly (track);
                song.run ("track.freeze");
                REQUIRE (phazite::test::dispatchMessagesUntil ([&song] { return ! song.renders.finished.isEmpty(); }));
                CHECK (song.renders.finished[0].endsWith (": ok"));
                REQUIRE (phazite::isFrozen (song.context, track));
            },
            "frozen", "two chords on Phazite's synth through its reverb, frozen: the track plays the file of its sound.",
            [] (const Fingerprint& before, const Fingerprint& after)
            {
                // Phazite's engine renders the frozen file as it plays the track, its tail cut below -70 dB: as loud, a tenth
                // of a second at a time, to within 0.5 dB, where it is above -60 dB.
                auto same = before.size() == after.size();

                for (size_t i = 0; i < std::min (before.size(), after.size()); ++i)
                    for (size_t channel = 0; channel < 2; ++channel)
                        if (before[i].rms[channel] > -60.0f)
                            same = same && std::abs (before[i].rms[channel] - after[i].rms[channel]) <= 0.5f;

                CHECK_MESSAGE (same, "the frozen track should sound as it did live");
                return isBetween (after, 5, -40.0f, 6.0f, "the frozen track plays") && same;
            });
    }

    TEST_CASE ("Golden render: an export's stems, each its channel's sound, adding up to the song")
    {
        TestSong song;
        addEffectSource (song);
        const auto synth = phazite::getAllPlaylistTracks (song.context).back();
        song.addEffectTrack (synth, phazite::devices::Reverb::typeID, -6.0f);
        phazite::test::dispatchPendingMessages();

        // The song exported, and then its stems (both Phazite's engine's renders).
        const auto exportSong = [&song] (bool stems, const char* name)
        {
            phazite::ExportSettings settings;
            settings.stems = stems;
            settings.bitDepth = 32;
            settings.sampleRate = phazite::test::renderSampleRate;
            std::optional<phazite::ExportReport> report;
            auto* exported = phazite::findSong (song.context);
            REQUIRE (exported != nullptr);
            auto running = phazite::startExport (*exported, song.getSoundsFolder().getChildFile (name), settings,
                                                 [&report] (const phazite::ExportReport& finished) { report = finished; });
            REQUIRE (running != nullptr);
            REQUIRE (phazite::test::dispatchMessagesUntil ([&report] { return report.has_value(); }));
            REQUIRE_MESSAGE (report->result.wasOk(), report->result.getErrorMessage().toStdString());
            return *report;
        };

        exportSong (false, "Mix.wav");
        const auto mix = readStart (song.getSoundsFolder().getChildFile ("Mix.wav"), 4.0);
        const auto report = exportSong (true, "Song.wav");
        REQUIRE (report.stems.size() == 3);

        const char* names[] = { "stems-drums", "stems-synth", "stems-reverb" };
        const char* abouts[] = { "the stem of a beat on Phazite's drum sampler.", "the stem of chord stabs on Phazite's synth.",
                                 "the stem of a reverb's track the synth's chords are sent to." };
        juce::AudioBuffer<float> sum (2, mix.getNumSamples());
        sum.clear();

        for (int i = 0; i < 3; ++i)
        {
            const auto stem = readStart (report.stems[i], 4.0);

            for (int channel = 0; channel < 2; ++channel)
                sum.addFrom (channel, 0, stem, channel, 0, stem.getNumSamples());

            phazite::test::checkGoldenAudio (stem, phazite::test::renderSampleRate,
                                             { names[i], aboutGolden (abouts[i]), 4.0,
                                               [] (const Fingerprint& fingerprint, const juce::AudioBuffer<float>&)
                                               { return isBetween (fingerprint, 15, -60.0f, 6.0f, "the stem has its channel's sound"); } });
        }

        // Stems leave out the master's devices, its fader too (at -3 dB in a new song): at its level, they add up to the song.
        const auto master = phazite::getMasterVolume (song.context);
        sum.applyGain (juce::Decibels::decibelsToGain (phazite::faderPositionToDecibels (master.getValue())));
        const auto differences =
            phazite::test::compareFingerprints (phazite::test::writeFingerprint (phazite::test::getFingerprint (mix), "the song"),
                                                phazite::test::writeFingerprint (phazite::test::getFingerprint (sum), "its stems"));
        INFO (("The stems, at the master's fader's level, should add up to the song:\n  " + differences.joinIntoString ("\n  "))
                  .toStdString());
        CHECK (differences.isEmpty());
    }
}
