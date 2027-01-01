// SPDX-License-Identifier: AGPL-3.0-or-later
// The Amp (src/devices/amp/Amp.h): what each of its parts does to a sound, alone; its capture at another rate as late as it
// says; and its captures handed over live, made off the audio thread, faded one into the other, let go of and freed. In a
// project (src/model/devices/internal/AmpSound.h): a capture and a cabinet put on it, each an undo step, copied into the
// project, saved and opened with it and carried by its preset. And its editor (src/ui/devices/AmpEditor.h). The captures are
// made here (TestCaptures.h), so that each test knows what its capture does to a sound; AmpCaptureTests.cpp compares the
// library's.
#include "DspProbe.h"
#include "SongCheck.h"
#include "TestCaptures.h"
#include "TestDeviceValues.h"
#include "TestHelpers.h"
#include "TestSong.h"
#include "UiTestHelpers.h"
#include "UndoCheck.h"
#include "devices/amp/Amp.h"
#include "devices/amp/RateMatch.h"
#include "devices/delay/Delay.h"
#include "devices/reverb/ImpulseResponse.h"
#include "engine/nodes/DeviceRunner.h"
#include "model/base/internal/Schema.h"
#include "model/base/internal/SongHistory.h"
#include "model/commands/internal/Undo.h"
#include "model/devices/DeviceHandle.h"
#include "model/devices/internal/AmpSound.h"
#include "model/devices/internal/DeviceFiles.h"
#include "model/devices/internal/Parameters.h"
#include "model/presets/internal/Presets.h"
#include "model/project/internal/ProjectContext.h"
#include "ui/devices/AmpEditor.h"
#include "ui/devices/DeviceEditors.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <functional>
#include <initializer_list>
#include <memory>
#include <utility>
#include <vector>

namespace
{
namespace amps = phazite::devices::amp;
namespace impulse = phazite::devices::impulse;
namespace probe = phazite::test::probe;
using phazite::devices::Amp;
using phazite::test::AmpScreen;
using phazite::test::makeDrivenCapture;
using phazite::test::makeLinearText;
using phazite::test::makePassingCapture;
using phazite::test::playAmp;
using Slot = phazite::ui::AmpEditor::Slot;

constexpr double rate = 48000.0;
constexpr int usualBlock = 256;

std::vector<float> withValues (std::initializer_list<std::pair<Amp::Parameter, float>> changes)
{
    auto values = probe::getDefaultValues (Amp::info);

    for (const auto& change : changes)
        values[(size_t) change.first] = change.second;

    return values;
}

// An amp ready to play, given a capture and a cabinet first (or none).
std::unique_ptr<Amp> makeAmp (const std::vector<float>& values, std::shared_ptr<const amps::Capture> capture = nullptr,
                              std::shared_ptr<const impulse::Sound> cabinet = nullptr, double sampleRate = rate)
{
    auto made = std::make_unique<Amp>();
    made->setCapture (std::move (capture));
    made->setCabinet (std::move (cabinet));
    made->takeValuesBeforePrepare (values);
    made->prepare (sampleRate, usualBlock);
    return made;
}

probe::Sound playThrough (Amp& device, const std::vector<float>& values, probe::Sound sound, int blockSize = usualBlock)
{
    playAmp (device, values, sound, blockSize);
    return sound;
}

// A cabinet's response: a few taps on one side, at the rate the tests play at.
std::shared_ptr<const impulse::Sound> makeCabinet()
{
    auto sound = std::make_shared<impulse::Sound>();
    sound->sampleRate = rate;
    sound->audio.setSize (1, 480);
    sound->audio.clear();
    sound->audio.setSample (0, 0, 0.8f);
    sound->audio.setSample (0, 1, 0.4f);
    sound->audio.setSample (0, 5, -0.2f);
    sound->audio.setSample (0, 479, 0.1f);
    return sound;
}

// Plays silence live, freeing and making what the device wants between blocks, until a test holds.
bool playLiveUntil (Amp& device, const std::vector<float>& values, const std::function<bool()>& holds)
{
    return phazite::test::runTimersUntil (
        [&]
        {
            device.releaseUnused();
            auto silence = probe::makeSilence (usualBlock);
            playAmp (device, values, silence, usualBlock, false);
            return holds();
        });
}
} // namespace

TEST_CASE ("The Amp with nothing loaded passes what comes in at its defaults, bit for bit, both sides apart, at no latency")
{
    const auto values = withValues ({});
    const auto device = makeAmp (values);
    CHECK (device->getLatencySamples() == 0);
    CHECK (device->getLatencySamplesFor (values) == 0);
    const auto noise = probe::makeNoise (4096, 11);
    CHECK (probe::getLargestDifference (playThrough (*device, values, noise), noise) == 0.0);

    // Its Gain and its Output are levels.
    const auto louder = withValues ({ { Amp::inputGain, 12.0f }, { Amp::outputGain, -6.0f } });
    const auto played = playThrough (*makeAmp (louder), louder, noise);
    CHECK (probe::inDecibels (probe::getRms (played, 0) / probe::getRms (noise, 0)) == doctest::Approx (6.0).epsilon (0.001));
}

TEST_CASE ("The Amp's Gate is silent under its Threshold, opens at once over it, and falls 60 dB in its Release once a note is over")
{
    const auto values = withValues ({ { Amp::gate, 1.0f }, { Amp::gateThreshold, -40.0f }, { Amp::gateRelease, 100.0f } });
    const auto device = makeAmp (values);

    // Hum 20 dB under it: nothing.
    CHECK (probe::getPeak (playThrough (*device, values, probe::makeSine (50.0, 9600, rate, 0.001f))) == 0.0);

    // A note 34 dB over it, a tenth of a second, then the hum again.
    const auto note = probe::join (probe::makeSine (440.0, 4800, rate, 0.5f), probe::makeSine (50.0, 24000, rate, 0.001f));
    const auto played = playThrough (*device, values, note);

    // Open within two milliseconds, and wide open after ten.
    CHECK (probe::getPeak (played, 0, 96) > 0.4);
    CHECK (probe::getLargestDifference (played, note, 480, 4320) < 1.0e-3);

    // Held for 30 ms, then falling: 60 dB down a Release later, and silent soon after.
    const auto closes = 4800 + (int) (Amp::gateHoldSeconds * rate);
    CHECK (probe::getPeak (played, 4800, closes - 4800 - 480) > 0.0009);
    CHECK (probe::getPeak (played, closes + 4800, 480) < 0.001 * 0.0015);
    CHECK (probe::getPeak (played, closes + 9600) == 0.0);
    CHECK (device->getGateOpening() == 0.0f);

    // Off, it passes the hum.
    const auto off = withValues ({ { Amp::gateThreshold, -40.0f } });
    const auto hum = probe::makeSine (50.0, 4800, rate, 0.001f);
    CHECK (probe::getLargestDifference (playThrough (*makeAmp (off), off, hum), hum) == 0.0);
}

TEST_CASE ("The Amp's Bass, Middle and Treble move their own part of the sound, and leave the rest")
{
    const auto measure = [] (Amp::Parameter which, const std::vector<double>& hertz)
    {
        const auto values = withValues ({ { which, 9.0f } });
        return probe::getResponse ([&] (const probe::Sound& sound) { return playThrough (*makeAmp (values), values, sound); }, hertz, rate,
                                   0.1f, 9600, 9600);
    };

    const auto bass = measure (Amp::bass, { 30.0, 5000.0 });
    CHECK (std::abs (bass[0] - 9.0) < 0.5);
    CHECK (std::abs (bass[1]) < 0.1);
    const auto middle = measure (Amp::middle, { 30.0, 500.0, 12000.0 });
    CHECK (std::abs (middle[0]) < 0.5);
    CHECK (std::abs (middle[1] - 9.0) < 0.1);
    CHECK (std::abs (middle[2]) < 0.5);
    const auto treble = measure (Amp::treble, { 100.0, 15000.0 });
    CHECK (std::abs (treble[0]) < 0.1);
    CHECK (std::abs (treble[1] - 9.0) < 0.5);
}

TEST_CASE ("The Amp's capture hears both sides as one and plays the same on both; after a reset it remembers nothing")
{
    const auto values = withValues ({});
    const auto device = makeAmp (values, makeDrivenCapture());
    const auto noise = probe::makeNoise (2048, 5);
    const auto played = playThrough (*device, values, noise);
    const auto heardAt = [&noise] (int at)
    { return at >= 0 ? 0.5 * ((double) noise.getSample (0, at) + (double) noise.getSample (1, at)) : 0.0; };

    auto furthest = 0.0;

    for (int i = 0; i < noise.getNumSamples(); ++i)
    {
        const auto expected = std::tanh (2.0 * (heardAt (i) + 0.25 * heardAt (i - phazite::test::TestCapture::memory)));
        furthest = std::max (
            { furthest, std::abs ((double) played.getSample (0, i) - expected), std::abs ((double) played.getSample (1, i) - expected) });
    }

    CHECK (furthest < 1.0e-6);

    // Again from the start, and in other blocks: the same to the bit.
    device->reset();
    CHECK (probe::getLargestDifference (playThrough (*device, values, noise), played) == 0.0);
    device->reset();
    CHECK (probe::getLargestDifference (playThrough (*device, values, noise, 37), played) == 0.0);

    // A mono track.
    device->reset();
    const auto one = playThrough (*device, values, probe::makeNoise (512, 6, 0.5f, 1));
    CHECK (probe::isFinite (one));
    CHECK (probe::getPeak (one) > 0.1);
}

TEST_CASE ("A capture at another rate than the engine's plays as late as the Amp says, and otherwise as at its own")
{
    for (const auto sampleRate : { 44100.0, 88200.0, 96000.0, 192000.0 })
    {
        CAPTURE (sampleRate);
        const auto values = withValues ({});
        const auto device = makeAmp (values, makePassingCapture (48000.0), nullptr, sampleRate);
        const auto latency = device->getLatencySamples();
        REQUIRE (latency > 0);
        CHECK (latency == amps::RateMatch::getLatency (48000.0, sampleRate));
        CHECK (latency < (int) (0.01 * sampleRate)); // under 10 ms

        // Noise well inside what the resamplers keep, the same on both sides.
        constexpr int length = 16384;
        auto noise = probe::makeNoiseBelow (12000.0, length, sampleRate, 21);
        noise.copyFrom (1, 0, noise, 0, 0, length);
        const auto played = playThrough (*device, values, noise);
        const auto delay = probe::findDelay (noise, played, 0, 2 * latency);
        CHECK (std::abs (delay.samples - latency) < 0.1);

        // Past the filters' run-in, the sound itself.
        const auto settled = 4 * latency, compared = length - settled - latency;
        const auto before = probe::getPart (noise, settled, compared);
        const auto after = probe::getPart (played, settled + latency, compared);
        CHECK (probe::inDecibels (probe::getLargestDifference (before, after) / probe::getPeak (before)) < -70.0);

        // How it is cut into blocks changes nothing.
        const auto again = makeAmp (values, makePassingCapture (48000.0), nullptr, sampleRate);
        CHECK (probe::getLargestDifference (playThrough (*again, values, noise, 101), played) < 1.0e-6);
    }

    CHECK (amps::RateMatch::getLatency (rate, rate) == 0);
}

TEST_CASE ("The Amp's Cabinet plays its response from the sample that comes in, as loud as the sound, and its switch passes the sound by")
{
    const auto values = withValues ({});
    const auto cabinet = makeCabinet();
    const auto device = makeAmp (values, nullptr, cabinet);
    CHECK (device->getLatencySamples() == 0);

    // The switch's glide over, a click plays the response, at one level throughout.
    const auto played = playThrough (*device, values, probe::join (probe::makeSilence (4800), probe::makeImpulse (2400)));
    const auto gain = played.getSample (0, 4800) / cabinet->audio.getSample (0, 0);
    CHECK (gain > 0.0f);
    auto furthest = 0.0f;

    for (int i = 0; i < 480; ++i)
        furthest = std::max (furthest, std::abs (played.getSample (1, 4800 + i) - gain * cabinet->audio.getSample (0, i)));

    CHECK (furthest < 1.0e-3f);

    // Noise as loud as it went in, within half a decibel.
    const auto noise = probe::makeNoise (48000, 8);
    device->reset();
    const auto through = playThrough (*device, values, noise);
    CHECK (std::abs (probe::inDecibels (probe::getRms (through, 0, 4800) / probe::getRms (noise, 0, 4800))) < 0.5);

    // Off: what comes in, bit for bit.
    const auto off = withValues ({ { Amp::cabinet, 0.0f } });
    CHECK (probe::getLargestDifference (playThrough (*makeAmp (off, nullptr, cabinet), off, noise), noise) == 0.0);
}

TEST_CASE ("Live, the Amp's captures are made off the audio thread, silent until the first is ready, one faded into the next, and freed")
{
    const auto values = withValues ({});
    const auto first = makePassingCapture();
    const auto device = makeAmp (values, first);
    const auto& stage = device->getCaptureStage();

    // Nothing is made on the audio thread.
    auto sound = probe::makeSine (110.0, 1024, rate);
    playAmp (*device, values, sound, usualBlock, false);
    CHECK (probe::getPeak (sound) == 0.0);
    CHECK (first->getModelsMade() == 0);

    REQUIRE (playLiveUntil (*device, values, [&] { return stage.isSettled(); }));
    CHECK (first->getModelsMade() == 1);

    // Another capture, half as loud, while a tone plays: no step larger than the tone's own and the fade's.
    const auto second = std::make_shared<const phazite::test::TestCapture> ([] (double now, double) { return 0.5 * now; }, rate);
    auto last = 0.0f, largestStep = 0.0f, loudest = 0.0f;
    auto at = 0;
    const auto playTone = [&]
    {
        probe::Sound tone (2, usualBlock);

        for (int i = 0; i < usualBlock; ++i, ++at)
        {
            // 110 Hz, eleven whole cycles every 4,800 samples.
            const auto sample = 0.5f * std::sin (juce::MathConstants<float>::twoPi * 110.0f * (float) (at % 4800) / (float) rate);
            tone.setSample (0, i, sample);
            tone.setSample (1, i, sample);
        }

        playAmp (*device, values, tone, usualBlock, false);
        loudest = 0.0f;

        for (int i = 0; i < usualBlock; ++i)
        {
            largestStep = std::max (largestStep, std::abs (tone.getSample (0, i) - last));
            last = tone.getSample (0, i);
            loudest = std::max (loudest, std::abs (last));
        }
    };

    for (int i = 0; i < 20; ++i)
        playTone();

    device->setCapture (second);
    REQUIRE (phazite::test::runTimersUntil (
        [&]
        {
            device->releaseUnused();
            playTone();
            return second->getModelsMade() > 0 && stage.isSettled();
        }));

    for (int i = 0; i < 20; ++i)
        playTone();

    CHECK (loudest <= 0.2501f);
    CHECK (loudest > 0.2f);
    CHECK (largestStep < 0.01f);

    // What it let go of is freed: the one that plays, and one ready for a reset, are left.
    REQUIRE (playLiveUntil (*device, values, [&] { return stage.isSettled() && stage.getModelsHeld() == 2; }));

    // A reset takes the one ready, which has heard nothing: no part of the tone is left in it.
    const auto driven = makeDrivenCapture();
    device->setCapture (driven);
    REQUIRE (playLiveUntil (*device, values, [&] { return driven->getModelsMade() > 0 && stage.isSettled(); }));

    for (int i = 0; i < 20; ++i)
        playTone();

    REQUIRE (playLiveUntil (*device, values, [&] { return stage.isSettled() && stage.getModelsHeld() == 2; }));
    playTone();
    device->reset();
    auto silence = probe::makeSilence (512);
    playAmp (*device, values, silence, usualBlock, false);
    CHECK (probe::getPeak (silence) == 0.0);

    // None at all: the sound as it is, once what played has faded out.
    device->setCapture (nullptr);
    REQUIRE (playLiveUntil (*device, values, [&] { return stage.isSettled(); }));
    auto quiet = probe::makeSilence (4800);
    playAmp (*device, values, quiet, usualBlock, false);
    const auto noise = probe::makeNoise (512, 3);
    auto passed = noise;
    playAmp (*device, values, passed, usualBlock, false);
    CHECK (probe::getLargestDifference (passed, noise) == 0.0);
}

TEST_CASE ("An Amp that rests in the silence before its capture is made plays through it as the first sound comes")
{
    const auto values = withValues ({});
    auto made = makeAmp (values, std::make_shared<const phazite::test::TestCapture> ([] (double now, double) { return 0.5 * now; }, rate));
    auto& device = *made;
    phazite::engine::DeviceRunner runner (Amp::info, std::move (made));
    runner.prepare (rate, usualBlock);
    phazite::engine::DeviceRunner::Block block;
    block.values = values;

    const auto play = [&] (probe::Sound sound)
    {
        for (int from = 0; from < sound.getNumSamples(); from += usualBlock)
            runner.process (sound, from, usualBlock, block);

        return sound;
    };

    // Silence for longer than it takes to rest: it isn't asked to play any more.
    play (probe::makeSilence (400 * usualBlock));
    const auto worked = runner.getBlocksWorked();
    play (probe::makeSilence (usualBlock));
    REQUIRE (runner.getBlocksWorked() == worked);

    // Its model made meanwhile waits for it, however much more silence comes.
    REQUIRE (phazite::test::runTimersUntil (
        [&]
        {
            device.releaseUnused();
            return device.getCaptureStage().hasPending();
        }));
    play (probe::makeSilence (usualBlock));
    CHECK (device.getCaptureStage().hasPending());

    // The first sound goes through it, faded in over its first samples.
    constexpr int length = 8 * usualBlock;
    const auto tone = probe::makeSine (110.0, length, rate, 0.5f);
    const auto played = play (tone);
    CHECK_FALSE (device.getCaptureStage().hasPending());
    auto expected = tone;
    expected.applyGain (0.5f);
    const auto faded = (int) std::ceil (amps::CaptureStage::fadeSeconds * rate);
    CHECK (probe::getLargestDifference (probe::getPart (played, faded, length - faded), probe::getPart (expected, faded, length - faded))
           < 1.0e-6);
}

TEST_CASE ("A capture that would play later than the Amp was prepared for waits until it is prepared again")
{
    const auto values = withValues ({});
    const auto device = makeAmp (values, makePassingCapture());
    const auto other = makePassingCapture (44100.0);
    device->setCapture (other);
    CHECK (device->getLatencySamples() == 0);
    CHECK (device->getLatencySamplesFor (values) == amps::RateMatch::getLatency (44100.0, rate));

    // Asked again and again, nothing is made of it.
    auto asked = 0;
    REQUIRE (playLiveUntil (*device, values, [&asked] { return ++asked > 20; }));
    CHECK (other->getModelsMade() == 0);

    device->prepare (rate, usualBlock);
    CHECK (device->getLatencySamples() == device->getLatencySamplesFor (values));
    playThrough (*device, values, probe::makeNoise (512, 4));
    CHECK (other->getModelsMade() == 1);
}

TEST_CASE ("The Amp destroyed while a capture's model is being made waits for that alone, and takes no harm")
{
    const auto values = withValues ({});

    for (int i = 0; i < 20; ++i)
    {
        const auto device = makeAmp (values, makeDrivenCapture());
        device->releaseUnused();
    }
}

//==============================================================================
TEST_CASE ("A capture and a cabinet put on the Amp are an undo step each, copied into the project, and the engine plays them")
{
    AmpScreen screen;
    auto& song = screen.getSong();
    const auto capture = makeDrivenCapture();
    const auto captureFile = screen.writeCapture ("Plexi.nam", makeLinearText());
    const auto cabinetFile = phazite::test::writeSound (screen.temp.folder.getChildFile ("Greenback.wav"), 0.1);
    REQUIRE (phazite::getCaptureName (song, screen.amp).isEmpty());
    screen.song.setParameter (screen.amp, "cabinet", 0.0f);
    song.getHistory().clear();

    phazite::test::UndoCheck undo (song);
    undo.check ("Put Plexi on the Amp", [&] { REQUIRE (phazite::setCaptureFile (song, screen.amp, captureFile, capture)); });
    CHECK (phazite::describeUndo (&song) == juce::String ("Undo Put Plexi on the Amp"));
    CHECK (phazite::getCaptureName (song, screen.amp) == juce::String ("Plexi"));
    CHECK (screen.getPlayed().getCapture().get() == capture.get());

    undo.check ("Put Greenback on the Amp", [&] { REQUIRE (phazite::setCabinetFile (song, screen.amp, cabinetFile)); });
    CHECK (phazite::getCabinetName (song, screen.amp) == juce::String ("Greenback"));
    CHECK (phazite::getValueSetByHand (song, phazite::ParameterRef { screen.amp, "cabinet" }) == 1.0f); // heard at once
    CHECK (screen.getPlayed().getCabinet() != nullptr);

    // Both kept in the project, whose device names them by where they are in it.
    const auto sounds = phazite::test::copyDevice (song, screen.amp).getChildWithName (phazite::schema::SOUNDS);

    for (const auto& file : { sounds[phazite::schema::ampCaptureFile].toString(), sounds[phazite::schema::ampCabinetFile].toString() })
    {
        CAPTURE (file);
        CHECK (file.startsWith ("Audio/"));
        CHECK (phazite::findProjectFile (song, file).existsAsFile());
    }

    phazite::test::checkSong (song);

    // Taken off, each a step; and back.
    undo.check ("Take the Capture off the Amp", [&] { phazite::removeCapture (song, screen.amp); });
    CHECK (screen.getPlayed().getCapture() == nullptr);
    undo.check ("Take the Cabinet off the Amp", [&] { phazite::removeCabinet (song, screen.amp); });
    CHECK (screen.getPlayed().getCabinet() == nullptr);
    undo.walkBackAndForth();
    phazite::undo (song);
    phazite::undo (song);
    CHECK (screen.getPlayed().getCapture().get() == capture.get());
    CHECK (screen.getPlayed().getCabinet() != nullptr);

    // What is neither, each in the other's place, a damaged one and another device change nothing.
    const auto text = screen.temp.folder.getChildFile ("Notes.txt");
    REQUIRE (text.replaceWithText ("not a capture"));
    CHECK_FALSE (phazite::setCaptureFile (song, screen.amp, text));
    CHECK_FALSE (phazite::setCaptureFile (song, screen.amp, cabinetFile));
    CHECK_FALSE (phazite::setCabinetFile (song, screen.amp, captureFile));
    CHECK_FALSE (phazite::setCaptureFile (song, screen.amp, screen.writeCapture ("Broken.nam", "{ \"version\": 1 }")));
    const auto delay = screen.song.addEffect (screen.song.firstTrack, phazite::devices::Delay::typeID);
    CHECK_FALSE (phazite::setCaptureFile (song, delay, captureFile, capture));
}

TEST_CASE ("A capture at another rate makes the Amp anew in the engine's plan, as late as it then plays")
{
    AmpScreen screen;
    auto& song = screen.getSong();
    CHECK (screen.getPlayed().getLatencySamples() == 0);

    // At a rate no engine plays at here.
    const auto capture = makePassingCapture (32000.0);
    REQUIRE (phazite::setCaptureFile (song, screen.amp, screen.writeCapture ("Old.nam", makeLinearText ("32000")), capture));
    const auto& played = screen.getPlayed();
    CHECK (played.getCapture().get() == capture.get());
    CHECK (played.getLatencySamples() > 0);
    CHECK (played.getLatencySamples() == played.getLatencySamplesFor (probe::getDefaultValues (Amp::info)));

    phazite::undo (song);
    CHECK (screen.getPlayed().getLatencySamples() == 0);
}

TEST_CASE ("The Amp's files are saved with the project and opened with it, and its preset carries them; one that is missing plays nothing")
{
    AmpScreen screen;
    REQUIRE (
        phazite::setCaptureFile (screen.getSong(), screen.amp, screen.writeCapture ("Plexi.nam", makeLinearText()), makePassingCapture()));
    REQUIRE (phazite::setCabinetFile (screen.getSong(), screen.amp,
                                      phazite::test::writeSound (screen.temp.folder.getChildFile ("Greenback.wav"), 0.1)));

    // From the project's own copies: what was put on it is gone.
    REQUIRE (screen.temp.folder.getChildFile ("Plexi.nam").deleteFile());
    REQUIRE (screen.temp.folder.getChildFile ("Greenback.wav").deleteFile());
    screen.song.reopen();
    auto& song = screen.getSong();
    CHECK (phazite::getCaptureName (song, screen.amp) == juce::String ("Plexi"));
    CHECK (phazite::getCabinetName (song, screen.amp) == juce::String ("Greenback"));
    CHECK (screen.getPlayed().getCabinet() != nullptr);
    phazite::test::checkSong (song);

    // Read from the copy, by the library that plays it.
    REQUIRE (screen.getPlayed().getCapture() != nullptr);
    CHECK (screen.getPlayed().getCapture()->getDetails().architecture == juce::String ("Linear"));

    // Its preset names both whole, and an amp made from it has them.
    const auto preset = phazite::makeDevicePreset (song, screen.amp);
    const auto sounds = preset[phazite::schema::preset::device][phazite::schema::preset::sounds];

    for (const auto& path : { sounds[phazite::schema::ampCaptureFile].toString(), sounds[phazite::schema::ampCabinetFile].toString() })
    {
        CAPTURE (path);
        REQUIRE (juce::File::isAbsolutePath (path));
        CHECK (juce::File (path).existsAsFile());
    }

    const auto other = screen.song.addTrack ("Other");
    phazite::DeviceID made;
    {
        const phazite::UndoStep step (song, "Add Device");
        made = phazite::addDeviceFromPreset (song, {}, other, preset, nullptr);
    }
    REQUIRE (made.isValid());
    phazite::test::waitForAudioWork();
    CHECK (phazite::getCaptureName (song, made) == juce::String ("Plexi"));
    CHECK (phazite::getCabinetName (song, made) == juce::String ("Greenback"));

    // The project's copies gone: the names stay, so that a file put back is found, and the sound passes as it is.
    const auto held = phazite::test::copyDevice (song, screen.amp).getChildWithName (phazite::schema::SOUNDS);
    REQUIRE (phazite::findProjectFile (song, held[phazite::schema::ampCaptureFile].toString()).deleteFile());
    REQUIRE (phazite::findProjectFile (song, held[phazite::schema::ampCabinetFile].toString()).deleteFile());
    screen.song.reopen();
    CHECK (screen.getPlayed().getCapture() == nullptr);
    CHECK (screen.getPlayed().getCabinet() == nullptr);
    phazite::test::checkSong (screen.getSong());
}

//==============================================================================
TEST_CASE ("The Amp's editor shows its files and what they say of themselves, takes one of either kind anywhere on it, and takes them off")
{
    AmpScreen screen;
    auto& song = screen.getSong();
    screen.getPlayed();
    CHECK (dynamic_cast<phazite::ui::AmpEditor*> (phazite::ui::createDeviceEditor (screen.getHandle()).get()) != nullptr);

    phazite::ui::AmpEditor editor (screen.getHandle());
    phazite::test::TestWindow window (editor, editor.getWidth(), editor.getHeight());
    phazite::test::checkChildrenApart (editor);

    // Every parameter has its control.
    for (const auto& parameter : Amp::info.parameters)
    {
        CAPTURE (juce::String::fromUTF8 (parameter.id.data(), (int) parameter.id.size()));
        CHECK (editor.findControlForTests (parameter.id) != nullptr);
    }

    // With no files it offers to choose them and says what to drop, and there is nothing to take off.
    CHECK (editor.getShownName (Slot::capture).isEmpty());
    CHECK (editor.getChooseButton (Slot::capture).getButtonText() == juce::String ("Choose..."));
    CHECK (editor.getDetails (Slot::capture) == juce::String ("Drop a .nam capture here"));
    CHECK (editor.getShownName (Slot::cabinet).isEmpty());
    CHECK (editor.getChooseButton (Slot::cabinet).getButtonText() == juce::String ("Choose..."));
    CHECK (editor.getDetails (Slot::cabinet) == juce::String ("Drop a cabinet's response here"));
    CHECK_FALSE (editor.getRemoveButton (Slot::capture).isVisible());
    CHECK_FALSE (editor.getRemoveButton (Slot::cabinet).isVisible());

    // A capture: its name, on the button that chooses another, what its file calls it, its gear and its maker, and its rate.
    REQUIRE (phazite::setCaptureFile (song, screen.amp, screen.writeCapture ("Plexi.nam", makeLinearText ("32000")),
                                      makePassingCapture (32000.0)));
    screen.getPlayed();
    editor.refresh();
    CHECK (editor.getShownName (Slot::capture) == juce::String ("Plexi"));
    CHECK (editor.getChooseButton (Slot::capture).getButtonText() == juce::String ("Plexi"));
    CHECK (editor.getDetails (Slot::capture) == juce::String ("Test Amp  Test Works Mark I  By A Tester"));
    CHECK (editor.getNote (Slot::capture).startsWith ("Made at 32 kHz"));

    // Held over the editor, each kind lights its own row, and nothing else is taken.
    const auto cabinet = phazite::test::writeSound (screen.temp.folder.getChildFile ("Greenback.wav"), 0.1).getFullPathName();
    const auto capture = screen.temp.folder.getChildFile ("Plexi.nam").getFullPathName();
    const auto text = screen.temp.folder.getChildFile ("Notes.txt").getFullPathName();
    CHECK (editor.isInterestedInFileDrag (juce::StringArray { cabinet }));
    CHECK (editor.isInterestedInFileDrag (juce::StringArray { capture }));
    CHECK_FALSE (editor.isInterestedInFileDrag (juce::StringArray { cabinet, capture }));
    CHECK_FALSE (editor.isInterestedInFileDrag (juce::StringArray { text }));
    editor.fileDragEnter (juce::StringArray { capture }, 5, 5);
    CHECK (editor.isOutlined (Slot::capture));
    CHECK_FALSE (editor.isOutlined (Slot::cabinet));
    editor.fileDragExit (juce::StringArray { capture });
    CHECK_FALSE (editor.isOutlined (Slot::capture));
    editor.fileDragEnter (juce::StringArray { cabinet }, 5, 5);
    CHECK (editor.isOutlined (Slot::cabinet));

    // A cabinet dropped: read in the background, and put on as one step.
    editor.filesDropped (juce::StringArray { cabinet }, 5, 5);
    CHECK_FALSE (editor.isOutlined (Slot::cabinet));
    phazite::test::waitForAudioWork();
    screen.getPlayed();
    editor.refresh();
    CHECK (phazite::describeUndo (&song) == juce::String ("Undo Put Greenback on the Amp"));
    CHECK (editor.getShownName (Slot::cabinet) == juce::String ("Greenback"));
    CHECK (editor.getDetails (Slot::cabinet).endsWith ("ms long"));
    phazite::test::checkChildrenApart (editor);

    // Taken off by its button, and put back by Undo.
    auto& remove = editor.getRemoveButton (Slot::cabinet);
    REQUIRE (remove.isVisible());
    phazite::test::Mouse mouse (remove);
    mouse.click (remove.getLocalBounds().getCentre());
    screen.getPlayed();
    editor.refresh();
    CHECK (phazite::getCabinetName (song, screen.amp).isEmpty());
    CHECK_FALSE (remove.isVisible());
    phazite::undo (song);
    screen.getPlayed();
    editor.refresh();
    CHECK (editor.getShownName (Slot::cabinet) == juce::String ("Greenback"));

    // Painted with its outline, for what only painting runs.
    editor.fileDragEnter (juce::StringArray { capture }, 5, 5);
    juce::ignoreUnused (editor.createComponentSnapshot (editor.getLocalBounds()));
}

TEST_CASE ("A cabinet that is missing keeps its name in the Amp's editor, which says so, and can be taken off there")
{
    AmpScreen screen;
    REQUIRE (phazite::setCabinetFile (screen.getSong(), screen.amp,
                                      phazite::test::writeSound (screen.temp.folder.getChildFile ("Greenback.wav"), 0.1)));
    const auto held = phazite::test::copyDevice (screen.getSong(), screen.amp).getChildWithName (phazite::schema::SOUNDS);
    REQUIRE (phazite::findProjectFile (screen.getSong(), held[phazite::schema::ampCabinetFile].toString()).deleteFile());
    screen.song.reopen();
    screen.getPlayed();

    phazite::ui::AmpEditor editor (screen.getHandle());
    CHECK (editor.getShownName (Slot::cabinet) == juce::String ("Greenback"));
    CHECK (editor.getDetails (Slot::cabinet).startsWith ("Missing"));

    // The amp plays no cabinet before and after: its name alone changes.
    phazite::removeCabinet (screen.getSong(), screen.amp);
    screen.getPlayed();
    editor.refresh();
    CHECK (editor.getShownName (Slot::cabinet).isEmpty());
    CHECK (editor.getChooseButton (Slot::cabinet).getButtonText() == juce::String ("Choose..."));
    CHECK (editor.getDetails (Slot::cabinet) == juce::String ("Drop a cabinet's response here"));
    phazite::undo (screen.getSong());
    screen.getPlayed();
    editor.refresh();
    CHECK (editor.getShownName (Slot::cabinet) == juce::String ("Greenback"));
}

TEST_CASE ("A file dropped on the Amp that is no capture, whatever its name says, changes nothing")
{
    AmpScreen screen;
    auto& song = screen.getSong();
    const auto handle = screen.getHandle();
    const auto broken = screen.writeCapture ("Broken.nam", "{ \"version\": \"0.5.4\"");
    CHECK (handle.canTakeAmpFile (broken)); // by its name
    CHECK (phazite::DeviceHandle::isCaptureFile (broken));
    REQUIRE (handle.setAmpFile (broken)); // read in the background, and then refused
    phazite::test::waitForAudioWork();
    CHECK (phazite::getCaptureName (song, screen.amp).isEmpty());
    CHECK_FALSE (song.getHistory().canUndo());
    phazite::test::checkSong (song);
}
