// SPDX-License-Identifier: AGPL-3.0-or-later
// Phazite's drum sampler (src/devices/drums/DrumSampler.h): a pad on every note, the default kit on sixteen of them; its
// pads' one-shots and gated hits, level, pan, velocity, tuning, start, reverse, envelope, sweep, filter, mute, solo and
// choke groups, a pad cutting its own earlier hits, a busy voice taken with a fade, sound files swapped in as it plays, and
// the pads played from its editor; and in a project (src/model/devices/internal/DrumKit.h), putting a file on a pad as an
// undo step, which the project keeps a copy of, its samples that aren't numbers read as silence, and the piano roll's rows
// named after the pads that play.
#include "EnginePlayback.h"
#include "GoldenFiles.h"
#include "TestClips.h"
#include "TestDeviceValues.h"
#include "TestDevices.h"
#include "TestHelpers.h"
#include "TestSong.h"
#include "TestTracks.h"
#include "devices/drums/DrumSampler.h"
#include "devices/drums/FactoryDrums.h"
#include "engine/nodes/DeviceRunner.h"
#include "model/arrangement/internal/Tracks.h"
#include "model/automation/AutomationModel.h"
#include "model/base/internal/Schema.h"
#include "model/commands/internal/Undo.h"
#include "model/devices/DeviceHandle.h"
#include "model/devices/internal/DeviceHandle.h"
#include "model/devices/internal/DrumKit.h"
#include "model/devices/internal/Parameters.h"
#include "model/devices/internal/Wavetables.h"
#include "model/mixer/internal/Mixer.h"
#include "model/mixer/internal/Sidechain.h"
#include "model/notes/internal/Notes.h"
#include "model/project/internal/Project.h"
#include "model/project/internal/ProjectContext.h"
#include "player/devices/PlayedDevice.h"
#include "player/playback/internal/PlaybackSession.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <memory>
#include <span>
#include <vector>

namespace
{
namespace devices = phazite::devices;
using devices::DrumSampler;
using devices::NoteEvent;
constexpr double testRate = 48000.0; // the kit's own rate, so it plays sample for sample
constexpr int testBlockSize = 256;

std::vector<float> getDefaults()
{
    std::vector<float> values;

    for (const auto& parameter : DrumSampler::info.parameters)
        values.push_back (parameter.defaultValue);

    return values;
}

void set (std::vector<float>& values, int pad, DrumSampler::Field field, float value)
{
    values[(size_t) DrumSampler::getParameterIndex (pad, field)] = value;
}

NoteEvent noteOn (int sample, int note, float velocity = 1.0f)
{
    return { NoteEvent::Type::noteOn, sample, note, velocity };
}

struct Stereo
{
    std::vector<float> left, right;
};

// Plays the sampler in blocks, with events at their samples from the start; beforeBlock (the samples done) is called
// before each block. The song plays in the blocks that begin before playingUntil.
template <typename BeforeBlock>
Stereo play (DrumSampler& sampler, const std::vector<float>& values, int numSamples, const std::vector<NoteEvent>& events,
             BeforeBlock beforeBlock, int playingUntil = 0)
{
    juce::AudioBuffer<float> buffer (2, testBlockSize);
    Stereo played;
    std::vector<NoteEvent> inBlock;

    for (int done = 0; done < numSamples; done += testBlockSize)
    {
        const auto length = std::min (testBlockSize, numSamples - done);
        beforeBlock (done);
        buffer.clear();
        inBlock.clear();

        for (auto event : events)
        {
            if (event.sample >= done && event.sample < done + length)
            {
                event.sample -= done;
                inBlock.push_back (event);
            }
        }

        float* channels[] = { buffer.getWritePointer (0), buffer.getWritePointer (1) };
        devices::ProcessContext block;
        block.channels = channels;
        block.numChannels = 2;
        block.numSamples = length;
        block.parameters = values;
        block.events = inBlock;
        block.isPlaying = done < playingUntil;
        sampler.process (block);

        for (int i = 0; i < length; ++i)
        {
            played.left.push_back (buffer.getSample (0, i));
            played.right.push_back (buffer.getSample (1, i));
        }
    }

    return played;
}

Stereo play (DrumSampler& sampler, const std::vector<float>& values, int numSamples, const std::vector<NoteEvent>& events)
{
    return play (sampler, values, numSamples, events, [] (int) {});
}

float peakOf (const std::vector<float>& sound, size_t from, size_t to)
{
    auto peak = 0.0f;

    for (auto i = from; i < to && i < sound.size(); ++i)
        peak = std::max (peak, std::abs (sound[i]));

    return peak;
}

// The last sample that isn't silent, plus one.
size_t soundingUntil (const std::vector<float>& sound)
{
    for (auto i = sound.size(); i-- > 0;)
        if (std::abs (sound[i]) > 1.0e-6f)
            return i + 1;

    return 0;
}

std::unique_ptr<DrumSampler::Sound> makeSine (double frequency, double seconds, double rate)
{
    auto sound = std::make_unique<DrumSampler::Sound>();
    sound->sampleRate = rate;
    sound->audio.setSize (1, (int) (seconds * rate));

    for (int i = 0; i < sound->audio.getNumSamples(); ++i)
        sound->audio.setSample (0, i, (float) (0.5 * std::sin (juce::MathConstants<double>::twoPi * frequency * i / rate)));

    return sound;
}

// A sound that rises from 0 to 1 along its length, at the tests' rate: where a pad reads it shows in what it plays.
std::unique_ptr<DrumSampler::Sound> makeRamp (int frames)
{
    auto sound = std::make_unique<DrumSampler::Sound>();
    sound->sampleRate = testRate;
    sound->audio.setSize (1, frames);

    for (int i = 0; i < frames; ++i)
        sound->audio.setSample (0, i, (float) i / (float) frames);

    return sound;
}

// How many times a sound crosses 0 going up, between two samples.
int countCrossings (const std::vector<float>& sound, size_t from, size_t to)
{
    auto crossings = 0;

    for (auto i = std::max<size_t> (from, 1); i < to && i < sound.size(); ++i)
        if (sound[i - 1] < 0.0f && sound[i] >= 0.0f)
            ++crossings;

    return crossings;
}

void writeWav (const juce::File& file, double seconds)
{
    const auto sine = makeSine (440.0, seconds, 44100.0);
    std::unique_ptr<juce::OutputStream> stream = std::make_unique<juce::FileOutputStream> (file);
    const auto options = juce::AudioFormatWriterOptions {}.withSampleRate (44100.0).withNumChannels (1).withBitsPerSample (24);
    auto writer = juce::WavAudioFormat().createWriterFor (stream, options);
    REQUIRE (writer != nullptr);
    REQUIRE (writer->writeFromAudioSampleBuffer (sine->audio, 0, sine->audio.getNumSamples()));
}
} // namespace

TEST_CASE ("The drum sampler's description holds together, a pad on every note, General MIDI's drums on its kit's and the hats "
           "choking each other")
{
    REQUIRE (devices::isValid (DrumSampler::info));
    CHECK (DrumSampler::info.kind == devices::DeviceKind::instrument);
    CHECK (DrumSampler::info.parameters.size() == (size_t) DrumSampler::outputParameter + 1);
    CHECK (DrumSampler::info.parameters.size() == 128 * 27 + 1);
    CHECK (DrumSampler::info.parameters[(size_t) DrumSampler::getParameterIndex (36, DrumSampler::level)].id == "pad36Level");
    CHECK (DrumSampler::info.parameters[(size_t) DrumSampler::getParameterIndex (127, DrumSampler::sweepTime)].name
           == "Pad 127 Sweep Time");

    // Found by their IDs at once, as a search through them all would find them.
    CHECK (devices::findParameter (DrumSampler::info, "pad51Choke") == DrumSampler::getParameterIndex (51, DrumSampler::choke));
    CHECK (devices::findParameter (DrumSampler::info, "pad0Level") == 0);
    CHECK (devices::findParameter (DrumSampler::info, "output") == DrumSampler::outputParameter);

    for (const auto* missing : { "pad036Level", "pad128Level", "pad36", "pad36Lev", "pad", "Level", "pad-1Level", "pad36Levels" })
    {
        CAPTURE (std::string (missing));
        CHECK (devices::findParameter (DrumSampler::info, missing) == -1);
    }

    for (size_t i = 0; i < DrumSampler::info.parameters.size(); i += 7)
        CHECK (devices::findParameter (DrumSampler::info, DrumSampler::info.parameters[i].id) == (int) i);

    CHECK (devices::getFactoryDrumNames()[0] == "Kick"); // the default kit, in the pads' order
    CHECK (devices::getFactoryDrumNames()[6] == "Closed Hat");

    const auto values = getDefaults();
    CHECK (values[(size_t) DrumSampler::getParameterIndex (42, DrumSampler::choke)] == doctest::Approx (1.0f));
    CHECK (values[(size_t) DrumSampler::getParameterIndex (46, DrumSampler::choke)] == doctest::Approx (1.0f));
    CHECK (values[(size_t) DrumSampler::getParameterIndex (36, DrumSampler::choke)] == doctest::Approx (0.0f));

    // The default kit on its sixteen pads, from the kick; the others empty.
    for (int pad = 0; pad < DrumSampler::numPads; ++pad)
    {
        CAPTURE (pad);
        const auto inKit = pad >= DrumSampler::kitFirstNote && pad < DrumSampler::kitFirstNote + DrumSampler::kitPads;
        CHECK ((DrumSampler::getDefaultSound (pad) != nullptr) == inKit);
    }

    CHECK (DrumSampler::getDefaultSound (36) == devices::getFactoryDrum (0));
    CHECK (DrumSampler::getDefaultSound (51) == devices::getFactoryDrum (15));
}

namespace
{
// The loudest 10 ms of a hit, both sides together, in decibels.
float getLoudest (const juce::AudioBuffer<float>& audio)
{
    constexpr int window = 480, hop = 48;
    auto loudest = 0.0;

    for (int from = 0; from == 0 || from + window <= audio.getNumSamples(); from += hop)
    {
        auto power = 0.0;

        for (int channel = 0; channel < audio.getNumChannels(); ++channel)
            power += juce::square ((double) audio.getRMSLevel (channel, from, std::min (window, audio.getNumSamples() - from)))
                     / audio.getNumChannels();

        loudest = std::max (loudest, power);
    }

    return juce::Decibels::gainToDecibels ((float) std::sqrt (loudest));
}
} // namespace

TEST_CASE ("The drum sampler's factory sounds: the default kit, balanced, then the kits', each at -6 dB, all ending in silence")
{
    const auto names = devices::getFactoryDrumIDs(); // the names they are found and saved by
    REQUIRE (names.size() >= (size_t) DrumSampler::kitPads * 8);
    CHECK (names.size() % (size_t) DrumSampler::kitPads == 0); // kits, each a sound for every pad of the kit
    CHECK (names[15] == "Ride");
    CHECK (devices::findFactoryDrum ("Acoustic Kick") == DrumSampler::kitPads);
    CHECK (devices::findFactoryDrum ("Cowbell 3000") == -1);

    for (size_t i = 0; i < names.size(); ++i)
    {
        CAPTURE (std::string (names[i]));
        CHECK (devices::findFactoryDrum (names[i]) == (int) i); // no name twice

        const auto sound = devices::getFactoryDrum ((int) i);
        REQUIRE (sound != nullptr);
        CHECK (sound == devices::getFactoryDrum ((int) i)); // made once, while it is held
        const auto peak = juce::Decibels::gainToDecibels (sound->audio.getMagnitude (0, sound->audio.getNumSamples()));

        // The default kit's are at levels of their own, as no preset is there to balance them.
        if (i < (size_t) DrumSampler::kitPads)
        {
            CHECK (peak > -20.0f);
            CHECK (peak < -1.0f);
        }
        else
        {
            CHECK (peak == doctest::Approx (-6.0f).epsilon (0.001));
        }

        // Its softer hits are as loud as the hard one: how much quieter one plays is its pad's Velocity to say.
        for (const auto& softer : sound->softer)
            CHECK (std::abs (getLoudest (softer) - getLoudest (sound->audio)) < 0.5f);

        // Each of its hits, the softer ones too, stops without a click, however loud it still was.
        for (size_t hit = 0; hit <= sound->softer.size(); ++hit)
        {
            CAPTURE (hit);
            const auto& audio = hit < sound->softer.size() ? sound->softer[hit] : sound->audio;
            REQUIRE (audio.getNumSamples() > 0);
            auto finite = true;

            for (int channel = 0; channel < audio.getNumChannels(); ++channel)
            {
                for (int at = 0; at < audio.getNumSamples(); ++at)
                    finite = finite && std::isfinite (audio.getSample (channel, at));

                CHECK (std::abs (audio.getSample (channel, audio.getNumSamples() - 1)) < 1.0e-6f);
            }

            CHECK (finite);
        }
    }

    // A real snare, hat and cymbal in stereo, a side apart; a drum machine's kick in the middle.
    for (const auto* name : { "Acoustic Snare", "Acoustic Open Hat", "Acoustic Crash" })
    {
        CAPTURE (std::string (name));
        const auto wide = devices::getFactoryDrum (devices::findFactoryDrum (name));
        REQUIRE (wide->audio.getNumChannels() == 2);
        auto apart = 0.0f;

        for (int at = 0; at < wide->audio.getNumSamples(); ++at)
            apart = std::max (apart, std::abs (wide->audio.getSample (0, at) - wide->audio.getSample (1, at)));

        CHECK (apart > 0.05f);
    }

    CHECK (devices::getFactoryDrum (devices::findFactoryDrum ("808 Kick"))->audio.getNumChannels() == 1);
}

TEST_CASE ("Several factory drums made at once are the ones asked for, in that order, and the same ones asked for alone")
{
    const auto clap = devices::findFactoryDrum ("808 Clap"), kick = devices::findFactoryDrum ("Acoustic Kick");
    const auto sounds = devices::getFactoryDrums (std::array { clap, kick, 0, clap });
    REQUIRE (sounds.size() == 4);
    CHECK (sounds[0] == devices::getFactoryDrum (clap));
    CHECK (sounds[1] == devices::getFactoryDrum (kick));
    CHECK (sounds[2] == devices::getFactoryDrum (0));
    CHECK (sounds[3] == sounds[0]);
    CHECK (devices::getFactoryDrums ({}).empty());
}

TEST_CASE ("A real drum hit softer plays its softer hit, a duller sound, which its pad's Velocity alone turns down")
{
    const auto sound = devices::getFactoryDrum (devices::findFactoryDrum ("Acoustic Snare"));
    REQUIRE (sound->softer.size() == 3); // four hits, a quarter of the velocities each
    const auto values = getDefaults();

    for (const auto& [velocity, hit] :
         { std::pair (0.2f, &sound->softer[0]), std::pair (0.3f, &sound->softer[1]), std::pair (0.6f, &sound->softer[2]),
           std::pair (0.8f, &sound->audio), std::pair (1.0f, &sound->audio) })
    {
        CAPTURE (velocity);
        CHECK (&sound->getHit (velocity) == hit);
        DrumSampler sampler;
        sampler.prepare (testRate, testBlockSize);
        sampler.setSound (60, sound);
        const auto length = hit->getNumSamples();
        const auto played = play (sampler, values, length + 4800, { noteOn (0, 60, velocity) });
        auto differs = 0.0f;

        for (int i = 0; i < length; ++i)
            differs = std::max ({ differs, std::abs (played.left[(size_t) i] - velocity * hit->getSample (0, i)),
                                  std::abs (played.right[(size_t) i] - velocity * hit->getSample (1, i)) });

        CHECK (differs < 1.0e-5f);
        CHECK (soundingUntil (played.left) <= (size_t) length);
    }

    // How bright a hit is: how far it moves from each sample to the next, against how loud it is.
    const auto getBrightness = [] (const juce::AudioBuffer<float>& audio)
    {
        auto moved = 0.0, all = 0.0;

        for (int i = 1; i < audio.getNumSamples(); ++i)
        {
            moved += juce::square ((double) audio.getSample (0, i) - audio.getSample (0, i - 1));
            all += juce::square ((double) audio.getSample (0, i));
        }

        return std::sqrt (moved / all);
    };

    for (const auto* name : { "Acoustic Kick", "Acoustic Low Tom", "Acoustic Ride" })
    {
        CAPTURE (std::string (name));
        const auto drum = devices::getFactoryDrum (devices::findFactoryDrum (name));
        REQUIRE (! drum->softer.empty());
        CHECK (getBrightness (drum->softer[0]) < getBrightness (drum->audio));
    }
}

TEST_CASE ("A drum pad plays its sound once, whole, however short its note")
{
    DrumSampler sampler;
    sampler.prepare (testRate, testBlockSize);
    const auto kit = devices::getFactoryDrum (0);
    const auto& kick = kit->audio;
    const auto played =
        play (sampler, getDefaults(), kick.getNumSamples() + 9600, { noteOn (0, 36), { NoteEvent::Type::noteOff, 10, 36, 0.0f } });

    // The kit's kick, sample for sample, then silence.
    auto differs = 0.0f;

    for (int i = 0; i < kick.getNumSamples(); ++i)
        differs = std::max (differs, std::abs (played.left[(size_t) i] - kick.getSample (0, i)));

    CHECK (differs < 1.0e-5f);
    CHECK (soundingUntil (played.left) <= (size_t) kick.getNumSamples());
    CHECK (soundingUntil (played.left) > (size_t) kick.getNumSamples() - 4800);
}

TEST_CASE ("A drum pad's level, pan, velocity, tuning, hold and decay shape what it plays")
{
    const auto kit = devices::getFactoryDrum (0);
    const auto& kick = kit->audio;
    const auto loudest = kick.getMagnitude (0, kick.getNumSamples());

    auto values = getDefaults();
    set (values, 36, DrumSampler::level, -6.0f);
    set (values, 36, DrumSampler::pan, -1.0f); // all the way left
    DrumSampler sampler;
    sampler.prepare (testRate, testBlockSize);
    auto played = play (sampler, values, 48000, { noteOn (0, 36, 0.5f) });
    CHECK (peakOf (played.left, 0, 48000) == doctest::Approx (loudest * 0.5f * 0.5f).epsilon (0.01));
    CHECK (peakOf (played.right, 0, 48000) < 1.0e-6f);

    // Without velocity, a soft hit is as loud as a hard one; with half of it, it is turned down half as much.
    const auto& softer = kit->getHit (0.25f);
    const auto softest = softer.getMagnitude (0, softer.getNumSamples());

    for (const auto& [amount, expected] : { std::pair (0.0f, 1.0f), std::pair (0.5f, 0.625f) })
    {
        CAPTURE (amount);
        values = getDefaults();
        set (values, 36, DrumSampler::velocity, amount);
        DrumSampler soft;
        soft.prepare (testRate, testBlockSize);
        played = play (soft, values, 48000, { noteOn (0, 36, 0.25f) });
        CHECK (std::max (peakOf (played.left, 0, 48000), peakOf (played.right, 0, 48000))
               == doctest::Approx (softest * expected).epsilon (0.01));
    }

    // An octave up plays twice as fast, so it ends in half the time.
    values = getDefaults();
    set (values, 36, DrumSampler::tune, 12.0f);
    DrumSampler tuned;
    tuned.prepare (testRate, testBlockSize);
    played = play (tuned, values, 48000, { noteOn (0, 36) });
    CHECK (std::abs ((double) soundingUntil (played.left) - kick.getNumSamples() / 2.0) < 4800.0);

    // 50 cents up: a 1 kHz sine at 1029 Hz.
    values = getDefaults();
    set (values, 60, DrumSampler::fine, 50.0f);
    DrumSampler fine;
    fine.prepare (testRate, testBlockSize);
    fine.setSound (60, makeSine (1000.0, 0.5, testRate));
    played = play (fine, values, 24000, { noteOn (0, 60) });
    CHECK (std::abs (countCrossings (played.left, 0, 19200) - 412) <= 1);

    // A 50 ms hold, then a 10 ms decay to silence, cuts it short.
    values = getDefaults();
    set (values, 36, DrumSampler::hold, 50.0f);
    set (values, 36, DrumSampler::decay, 10.0f);
    DrumSampler cut;
    cut.prepare (testRate, testBlockSize);
    played = play (cut, values, 48000, { noteOn (0, 36) });
    CHECK (soundingUntil (played.left) <= (size_t) (0.06 * testRate) + 1);
    CHECK (peakOf (played.left, 0, 2400) > 0.1f);
    CHECK (peakOf (played.left, 2400 + 240, 2400 + 480) < peakOf (played.left, 2400 - 240, 2400) * 0.25f); // decaying
}

TEST_CASE ("A gated drum pad decays from its note's end; a one-shot plays on")
{
    // The crash, which rings for seconds: gated with a 20 ms decay, a note of 0.1 s.
    const auto tailOf = [] (DrumSampler::Mode mode)
    {
        auto values = getDefaults();
        set (values, 49, DrumSampler::mode, (float) mode);
        set (values, 49, DrumSampler::decay, 20.0f);
        DrumSampler sampler;
        sampler.prepare (testRate, testBlockSize);
        const auto played = play (sampler, values, 24000, { noteOn (0, 49), { NoteEvent::Type::noteOff, 4800, 49, 0.0f } });
        return soundingUntil (played.left);
    };

    CHECK (tailOf (DrumSampler::Mode::gate) <= (size_t) (4800 + 0.02 * testRate) + testBlockSize);
    CHECK (tailOf (DrumSampler::Mode::trigger) == 24000);

    // Every note let go at once, as Stop and a jump let them go, without a note-off of its own: the gated pad decays there
    // too (it rang on to its sound's end); a one-shot plays on.
    const auto afterAllOff = [] (DrumSampler::Mode mode)
    {
        auto values = getDefaults();
        set (values, 49, DrumSampler::mode, (float) mode);
        set (values, 49, DrumSampler::decay, 20.0f);
        DrumSampler sampler;
        sampler.prepare (testRate, testBlockSize);
        const auto played =
            play (sampler, values, 24000, { noteOn (0, 49), { NoteEvent::Type::allNotesOff, 4800, 0, 0.0f } }, [] (int) {}, 24000);
        return soundingUntil (played.left);
    };

    CHECK (afterAllOff (DrumSampler::Mode::gate) <= (size_t) (4800 + 0.02 * testRate) + testBlockSize);
    CHECK (afterAllOff (DrumSampler::Mode::trigger) == 24000);
}

TEST_CASE ("A drum pad plays from its start, reversed from its end, through its attack, swept to its pitch and filtered")
{
    constexpr int pad = 60, frames = 9600;
    const auto playRamp = [] (const std::vector<float>& values, float velocity = 1.0f)
    {
        DrumSampler sampler;
        sampler.prepare (testRate, testBlockSize);
        sampler.setSound (pad, makeRamp (frames));
        return play (sampler, values, frames + testBlockSize, { noteOn (0, pad, velocity) }).left;
    };

    // As it is: the ramp, sample for sample.
    auto played = playRamp (getDefaults());
    CHECK (played[0] == doctest::Approx (0.0f));
    CHECK (played[4800] == doctest::Approx (0.5f));

    // From halfway.
    auto values = getDefaults();
    set (values, pad, DrumSampler::start, 0.5f);
    played = playRamp (values);
    CHECK (played[0] == doctest::Approx (0.5f));
    CHECK (soundingUntil (played) <= (size_t) frames / 2 + 1);

    // Reversed: from its end down to nothing; and from halfway, from its middle.
    values = getDefaults();
    set (values, pad, DrumSampler::reverse, 1.0f);
    played = playRamp (values);
    CHECK (played[0] == doctest::Approx ((float) (frames - 1) / frames));
    CHECK (played[4800] == doctest::Approx (0.5f).epsilon (0.001));
    set (values, pad, DrumSampler::start, 0.5f);
    played = playRamp (values);
    CHECK (played[0] == doctest::Approx (0.5f).epsilon (0.001));

    // A 10 ms attack: in from nothing.
    values = getDefaults();
    set (values, pad, DrumSampler::attack, 10.0f);
    set (values, pad, DrumSampler::start, 0.5f);
    played = playRamp (values);
    CHECK (std::abs (played[0]) < 1.0e-6f);
    CHECK (played[240] == doctest::Approx (0.5f * (0.5f + 240.0f / frames)).epsilon (0.01));
    CHECK (played[960] == doctest::Approx (0.5f + 960.0f / frames).epsilon (0.01));

    // Swept down an octave to its pitch: a 1 kHz sine starts near 2 kHz.
    const auto sineCrossings = [] (float sweep)
    {
        auto swept = getDefaults();
        set (swept, pad, DrumSampler::sweep, sweep);
        DrumSampler sampler;
        sampler.prepare (testRate, testBlockSize);
        sampler.setSound (pad, makeSine (1000.0, 0.5, testRate));
        return countCrossings (play (sampler, swept, 4800, { noteOn (0, pad) }).left, 0, 480);
    };

    CHECK (std::abs (sineCrossings (0.0f) - 10) <= 1);
    CHECK (sineCrossings (12.0f) > 16);
    CHECK (sineCrossings (-12.0f) < 7);

    // Filtered: a low-pass at 200 Hz takes most of a 5 kHz sine away, a high-pass at 10 kHz most of a 200 Hz one, and a
    // band-pass keeps its middle as it is; with its switch off, none of them.
    const auto filtered = [] (std::optional<DrumSampler::FilterType> type, float cutoff, double frequency, float velocity, float toCutoff,
                              float resonance = 0.0f)
    {
        auto through = getDefaults();
        set (through, pad, DrumSampler::filterOn, type.has_value() ? 1.0f : 0.0f);
        set (through, pad, DrumSampler::filter, (float) type.value_or (DrumSampler::FilterType::lowPass));
        set (through, pad, DrumSampler::cutoff, cutoff);
        set (through, pad, DrumSampler::resonance, resonance);
        set (through, pad, DrumSampler::velocity, 0.0f);
        set (through, pad, DrumSampler::velocityToCutoff, toCutoff);
        DrumSampler sampler;
        sampler.prepare (testRate, testBlockSize);
        sampler.setSound (pad, makeSine (frequency, 0.5, testRate));
        return peakOf (play (sampler, through, 24000, { noteOn (0, pad, velocity) }).left, 4800, 24000);
    };

    using Type = DrumSampler::FilterType;
    CHECK (filtered (std::nullopt, 200.0f, 5000.0, 1.0f, 0.0f) == doctest::Approx (0.5f).epsilon (0.01));
    CHECK (filtered (Type::lowPass, 200.0f, 5000.0, 1.0f, 0.0f) < 0.01f);
    CHECK (filtered (Type::highPass, 10000.0f, 200.0, 1.0f, 0.0f) < 0.01f);
    CHECK (filtered (Type::bandPass, 1000.0f, 1000.0, 1.0f, 0.0f, 0.5f) == doctest::Approx (0.5f).epsilon (0.02));
    CHECK (filtered (Type::bandPass, 1000.0f, 10000.0, 1.0f, 0.0f, 0.5f) < 0.07f);

    // Velocity closes it: a hard hit through a low-pass at 5 kHz keeps most of a 2 kHz sine; a soft one, its cutoff more than
    // three octaves down, little of it.
    CHECK (filtered (Type::lowPass, 5000.0f, 2000.0, 1.0f, 48.0f) > 0.35f);
    CHECK (filtered (Type::lowPass, 5000.0f, 2000.0, 0.1f, 48.0f) < 0.05f);
}

TEST_CASE ("A drum pad's filter switched off plays its sound exactly as it comes, whatever its type and cutoff are set to")
{
    // The switch off is the filter out of the sound: the samples the same, to the last bit, as a pad whose filter was never
    // set, at any type and cutoff; on, a low-pass at 200 Hz changes them.
    constexpr int pad = 36;
    const auto played = [] (std::optional<float> on, DrumSampler::FilterType type, float cutoff)
    {
        auto values = getDefaults();

        if (on.has_value())
        {
            set (values, pad, DrumSampler::filterOn, *on);
            set (values, pad, DrumSampler::filter, (float) type);
            set (values, pad, DrumSampler::cutoff, cutoff);
            set (values, pad, DrumSampler::resonance, 0.7f);
        }

        DrumSampler sampler;
        sampler.prepare (testRate, testBlockSize);
        sampler.setSound (pad, makeSine (3000.0, 0.5, testRate));
        return play (sampler, values, 12000, { noteOn (0, pad) }).left;
    };

    const auto untouched = played (std::nullopt, DrumSampler::FilterType::lowPass, 0.0f);
    CHECK (DrumSampler::info.parameters[(size_t) DrumSampler::getParameterIndex (pad, DrumSampler::filterOn)].defaultValue == 0.0f);

    for (const auto type : { DrumSampler::FilterType::lowPass, DrumSampler::FilterType::highPass, DrumSampler::FilterType::bandPass })
        for (const auto cutoff : { 100.0f, 2000.0f, 15000.0f })
            CHECK (played (0.0f, type, cutoff) == untouched);

    CHECK (played (1.0f, DrumSampler::FilterType::lowPass, 200.0f) != untouched);
}

TEST_CASE ("A drum pad muted plays nothing, a soloed one leaves only the soloed playing, and a pad's level follows its value as it "
           "rings")
{
    const auto peakOfPad = [] (const std::vector<float>& values, int note)
    {
        DrumSampler sampler;
        sampler.prepare (testRate, testBlockSize);
        return peakOf (play (sampler, values, 9600, { noteOn (0, note) }).left, 0, 9600);
    };

    auto values = getDefaults();
    CHECK (peakOfPad (values, 36) > 0.1f);
    set (values, 36, DrumSampler::mute, 1.0f);
    CHECK (peakOfPad (values, 36) < 1.0e-6f);
    CHECK (peakOfPad (values, 38) > 0.1f);

    values = getDefaults();
    set (values, 38, DrumSampler::solo, 1.0f);
    CHECK (peakOfPad (values, 36) < 1.0e-6f);
    CHECK (peakOfPad (values, 38) > 0.1f);

    // Muted as it rings: it fades out within the fade's 10 ms.
    {
        auto changing = getDefaults();
        DrumSampler sampler;
        sampler.prepare (testRate, testBlockSize);
        const auto played = play (sampler, changing, 24000, { noteOn (0, 49) },
                                  [&changing] (int done)
                                  {
                                      if (done == 4864)
                                          set (changing, 49, DrumSampler::mute, 1.0f);
                                  });
        CHECK (peakOf (played.left, 4864 + 480 + testBlockSize, 24000) < 1.0e-6f);
    }

    // Turned down 12 dB as the crash rings: what follows is a quarter as loud.
    {
        auto changing = getDefaults();
        DrumSampler sampler, steady;
        sampler.prepare (testRate, testBlockSize);
        steady.prepare (testRate, testBlockSize);
        const auto played = play (sampler, changing, 24000, { noteOn (0, 49) },
                                  [&changing] (int done)
                                  {
                                      if (done == 9728)
                                          set (changing, 49, DrumSampler::level, -12.0f);
                                  });
        const auto unchanged = play (steady, getDefaults(), 24000, { noteOn (0, 49) });
        CHECK (peakOf (played.left, 12000, 24000)
               == doctest::Approx (peakOf (unchanged.left, 12000, 24000) * juce::Decibels::decibelsToGain (-12.0f)).epsilon (0.01));
    }
}

TEST_CASE ("A drum pad's layers share its hits: stacked, by velocity, in turn, or at random never twice in a row, each at its "
           "level")
{
    // Four short sines an octave apart, 200 Hz to 1.6 kHz, on pad 60's four layers: which one played shows in how often it
    // crosses 0 in its 50 ms (10 times for the first, 80 for the last).
    constexpr int pad = 60;
    DrumSampler sampler;
    sampler.prepare (testRate, testBlockSize);

    for (int layer = 0; layer < DrumSampler::numLayers; ++layer)
        sampler.setSound (pad, layer, makeSine (200.0 * (1 << layer), 0.05, testRate));

    CHECK (sampler.hasOwnSound (pad, 3));
    const auto hitLayer = [&sampler] (const std::vector<float>& values, float velocity)
    {
        const auto played = play (sampler, values, 4800, { noteOn (0, pad, velocity) }).left;
        const auto crossings = countCrossings (played, 0, 2400);

        for (int layer = 0; layer < DrumSampler::numLayers; ++layer)
            if (std::abs (crossings - (10 << layer)) <= 1)
                return layer;

        return -1; // more than one, or none
    };

    // Stacked, at first: all of them at once.
    auto values = getDefaults();
    CHECK (hitLayer (values, 1.0f) == -1);
    CHECK (peakOf (play (sampler, values, 4800, { noteOn (0, pad) }).left, 0, 2400) > 0.9f);

    // By velocity: the range split evenly, the softest hits the first's.
    set (values, pad, DrumSampler::layerMode, (float) DrumSampler::LayerMode::velocity);
    CHECK (hitLayer (values, 0.1f) == 0);
    CHECK (hitLayer (values, 0.3f) == 1);
    CHECK (hitLayer (values, 0.6f) == 2);
    CHECK (hitLayer (values, 0.9f) == 3);
    CHECK (hitLayer (values, 1.0f) == 3);

    // Each at its own level: the second 12 dB down.
    set (values, pad, DrumSampler::velocity, 0.0f);
    set (values, pad, DrumSampler::layer2Level, -12.0f);
    CHECK (peakOf (play (sampler, values, 4800, { noteOn (0, pad, 0.3f) }).left, 0, 2400)
           == doctest::Approx (0.5f * juce::Decibels::decibelsToGain (-12.0f)).epsilon (0.02));
    set (values, pad, DrumSampler::layer2Level, 0.0f);

    // In turn, round and round.
    set (values, pad, DrumSampler::layerMode, (float) DrumSampler::LayerMode::roundRobin);

    for (const auto expected : { 0, 1, 2, 3, 0, 1 })
        CHECK (hitLayer (values, 0.8f) == expected);

    // At random, never the same twice in a row, every one of them in a while.
    set (values, pad, DrumSampler::layerMode, (float) DrumSampler::LayerMode::random);
    std::array<int, DrumSampler::numLayers> times {};
    auto last = -1;

    for (int hit = 0; hit < 40; ++hit)
    {
        const auto layer = hitLayer (values, 0.8f);
        REQUIRE (layer >= 0);
        CHECK (layer != last);
        ++times[(size_t) layer];
        last = layer;
    }

    for (const auto count : times)
        CHECK (count > 0);

    // A layer without a sound is left out: in turn, the other three.
    sampler.setSound (pad, 1, nullptr);
    CHECK_FALSE (sampler.hasOwnSound (pad, 1));
    CHECK (sampler.getPadSound (pad, 1) == nullptr);
    set (values, pad, DrumSampler::layerMode, (float) DrumSampler::LayerMode::roundRobin);
    std::vector<int> turns;

    for (int hit = 0; hit < 6; ++hit)
        turns.push_back (hitLayer (values, 0.8f));

    CHECK (std::count (turns.begin(), turns.end(), 1) == 0);
    CHECK (std::count (turns.begin(), turns.end(), 0) == 2);
    CHECK (std::count (turns.begin(), turns.end(), 3) == 2);
}

TEST_CASE ("A drum pad off the default kit plays nothing until it is given a sound; any choke group chokes its pads")
{
    DrumSampler sampler;
    sampler.prepare (testRate, testBlockSize);
    CHECK (peakOf (play (sampler, getDefaults(), 9600, { noteOn (0, 60) }).left, 0, 9600) < 1.0e-6f);
    CHECK (sampler.getPadSound (60) == nullptr);
    sampler.setSound (60, makeSine (440.0, 0.5, testRate));
    CHECK (peakOf (play (sampler, getDefaults(), 9600, { noteOn (0, 60) }).left, 0, 9600) > 0.4f);

    // A click in group 8 with the long sine: the click stops it.
    auto click = std::make_unique<DrumSampler::Sound>();
    click->sampleRate = testRate;
    click->audio.setSize (1, 1);
    click->audio.setSample (0, 0, 0.5f);
    sampler.setSound (61, std::move (click));
    auto values = getDefaults();
    set (values, 60, DrumSampler::choke, 8.0f);
    set (values, 61, DrumSampler::choke, 8.0f);
    auto played = play (sampler, values, 24000, { noteOn (0, 60), noteOn (4800, 61) });
    CHECK (peakOf (played.left, 4800 + 600, 24000) < 1.0e-6f);

    // In no group, or another, it rings on.
    set (values, 61, DrumSampler::choke, 7.0f);
    played = play (sampler, values, 24000, { noteOn (0, 60), noteOn (4800, 61) });
    CHECK (peakOf (played.left, 4800 + 600, 24000) > 0.4f);
}

TEST_CASE ("A closed hat chokes the open one, as the two are in one choke group")
{
    const auto playHats = [] (const std::vector<NoteEvent>& events)
    {
        DrumSampler sampler;
        sampler.prepare (testRate, testBlockSize);
        return play (sampler, getDefaults(), 24000, events).left;
    };

    // The closed hat 100 ms after the open one: from 20 ms on it plays alone, though the open one would ring on.
    const auto open = playHats ({ noteOn (0, 46) }), closed = playHats ({ noteOn (4800, 42) }),
               both = playHats ({ noteOn (0, 46), noteOn (4800, 42) });
    auto differs = 0.0f;

    for (size_t i = 4800 + 960; i < both.size(); ++i)
        differs = std::max (differs, std::abs (both[i] - closed[i]));

    CHECK (differs < 1.0e-6f);
    CHECK (peakOf (open, 4800 + 960, 24000) > 0.01f);
}

TEST_CASE ("A drum pad plays a sound of its own at its pitch, swapped in as the sampler plays, and the editor can play pads")
{
    DrumSampler sampler;
    sampler.prepare (testRate, testBlockSize);
    CHECK_FALSE (sampler.hasOwnSound (36));

    // A 1 kHz sine at 44.1 kHz still sounds at 1 kHz.
    sampler.setSound (36, makeSine (1000.0, 0.5, 44100.0));
    CHECK (sampler.hasOwnSound (36));
    auto played = play (sampler, getDefaults(), 24000, { noteOn (0, 36) });
    auto crossings = 0;

    for (size_t i = 1; i < 19200; ++i)
        if (played.left[i - 1] < 0.0f && played.left[i] >= 0.0f)
            ++crossings;

    CHECK (std::abs (crossings - 400) <= 1); // 0.4 s of 1 kHz

    // A new sound while the old one plays: the old one fades out from the next block over 5 ms, and the new one plays from
    // the next hit.
    played = play (sampler, getDefaults(), 9600, { noteOn (0, 36), noteOn (4800, 36) },
                   [&sampler] (int done)
                   {
                       if (done == 2560)
                           sampler.setSound (36, nullptr); // back to the kick
                   });
    CHECK (peakOf (played.left, 2560, 2600) > 0.01f); // not cut dead
    CHECK (peakOf (played.left, 2560 + 241, 4800) < 1.0e-6f);
    CHECK (peakOf (played.left, 4800, 9600) > 0.1f);
    CHECK_FALSE (sampler.hasOwnSound (36));

    // The editor plays a pad at the next block, which it waits for (the engine wakes for it), by a clock that moves only as
    // the test says.
    phazite::test::HeldClock clock;
    sampler.getPadMeter (38).take();
    CHECK_FALSE (sampler.isWaitingToPlay());
    sampler.audition (38, 0.8f);
    CHECK (sampler.isWaitingToPlay());
    played = play (sampler, getDefaults(), 4800, {});
    CHECK_FALSE (sampler.isWaitingToPlay());
    CHECK (peakOf (played.left, 0, 4800) > 0.1f);
    CHECK (sampler.getPadMeter (38).take() == doctest::Approx (0.8f));

    // One that waited just under a quarter of a second plays; one that waited longer, as while the sampler was off, plays
    // never rather than late.
    sampler.audition (38, 0.8f);
    clock.advance (249.0);
    play (sampler, getDefaults(), 4800, {});
    CHECK (sampler.getPadMeter (38).take() == doctest::Approx (0.8f));
    sampler.audition (38, 0.8f);
    clock.advance (252.0);
    play (sampler, getDefaults(), 4800, {});
    CHECK (sampler.getPadMeter (38).take() == doctest::Approx (0.0f));
}

TEST_CASE ("Automation's menus list a drum sampler's parameters under their pads, those that play a sound or have automation")
{
    phazite::test::TestSong song;
    const auto drums = song.setInstrument (song.firstTrack, DrumSampler::typeID);
    const auto targets = [&song, drums] { return phazite::getAutomationTargets (song.context, drums); };
    const auto groupOf = [] (const std::vector<phazite::AutomationTarget>& all, const juce::String& id)
    {
        for (const auto& target : all)
            if (target.parameter.parameter == id)
                return std::optional<phazite::AutomationTarget> (target);

        return std::optional<phazite::AutomationTarget>();
    };

    // The default kit's sixteen pads, each its parameters (DrumSampler::fieldsPerPad), named without their pads, under
    // them; and the output.
    auto all = targets();
    CHECK (all.size() == 16 * DrumSampler::fieldsPerPad + 1);
    const auto kickLevel = groupOf (all, "pad36Level");
    REQUIRE (kickLevel.has_value());
    CHECK (kickLevel->group == juce::String ("Pad 36: Kick"));
    CHECK (kickLevel->name == juce::String ("Level"));
    CHECK (groupOf (all, "pad38Layer2Level")->name == juce::String ("Layer 2 Level"));
    CHECK (groupOf (all, "output")->group.isEmpty());
    CHECK_FALSE (groupOf (all, "pad60Level").has_value());

    // None named with nothing: a pad's parameter keeps its whole name where it doesn't start with its pad's.
    for (const auto& target : all)
        CHECK_FALSE (target.name.isEmpty());

    // An empty pad's parameter with automation is listed too.
    song.addAutomation ({ drums, "pad60Cutoff" }, { { phazite::BeatPosition(), 1000.0f } });
    all = targets();
    REQUIRE (groupOf (all, "pad60Cutoff").has_value());
    CHECK (groupOf (all, "pad60Cutoff")->group == juce::String ("Pad 60"));
    CHECK_FALSE (groupOf (all, "pad60Level").has_value());
}

TEST_CASE ("A sound file put on a drum pad is one undo step, kept in the project's Audio folder, and plays when the project opens")
{
    phazite::test::TestSong song;
    phazite::test::TemporaryFolder elsewhere;
    const auto sample = elsewhere.folder.getChildFile ("My Kick.wav");
    writeWav (sample, 0.2);

    // The sampler as Phazite's engine plays the open song's.
    const auto playedSampler = [&song] (phazite::DeviceID id)
    {
        phazite::getSession (song.context)->update();
        return phazite::findProcessor<DrumSampler> (phazite::makeDeviceHandle (*phazite::findSong (song.context), id));
    };

    const auto trackID = song.firstTrack;
    const auto id = song.setInstrument (trackID, DrumSampler::typeID);
    auto& s = *phazite::findSong (song.context);
    REQUIRE (phazite::isDrumSampler (s, id));
    CHECK (phazite::getPadName (s, id, 36) == juce::String ("Kick"));
    CHECK (phazite::getPadName (s, id, 60).isEmpty());
    CHECK (phazite::isPadEmpty (s, id, 60));
    CHECK_FALSE (phazite::isPadEmpty (s, id, 36));

    // The track's drum rows are the pads that play, named after what they play.
    CHECK (phazite::isDrumTrack (s, trackID));
    auto rows = phazite::getSamplerSounds (s, trackID);
    REQUIRE (rows.has_value());
    REQUIRE (rows->size() == 16);
    CHECK ((*rows)[0].note == 36);
    CHECK ((*rows)[2].name == juce::String ("Snare"));

    // A file that isn't a sound changes nothing.
    const auto text = elsewhere.folder.getChildFile ("Notes.txt");
    REQUIRE (text.replaceWithText ("not a sound"));
    CHECK_FALSE (phazite::setPadSound (s, id, 36, text));

    REQUIRE (phazite::setPadSound (s, id, 36, sample));
    CHECK (phazite::describeUndo (&s) == juce::String ("Undo Put My Kick on Pad 36"));
    const auto sounds = phazite::test::copyDevice (s, id).getChildWithName (phazite::schema::SOUNDS);
    CHECK (sounds[phazite::schema::getPadSoundFile (36)].toString() == juce::String ("Audio/My Kick.wav"));
    CHECK (phazite::schema::getPadSoundFile (36).toString() == juce::String ("pad36SoundFile"));
    CHECK (song.getProject().getFolder().getChildFile ("Audio/My Kick.wav").existsAsFile());
    CHECK (phazite::hasPadSound (s, id, 36));
    CHECK (phazite::getPadName (s, id, 36) == juce::String ("My Kick"));
    CHECK (phazite::getSamplerSounds (s, trackID)->front().name == juce::String ("My Kick"));
    REQUIRE (playedSampler (id) != nullptr);
    CHECK (playedSampler (id)->hasOwnSound (36));

    phazite::undo (s);
    CHECK (phazite::getPadName (s, id, 36) == juce::String ("Kick"));
    CHECK_FALSE (playedSampler (id)->hasOwnSound (36));
    phazite::redo (s);
    CHECK (playedSampler (id)->hasOwnSound (36));

    // On an empty pad, it plays there too, and its row joins the others, in its note's place.
    REQUIRE (phazite::setPadSound (s, id, 60, sample));
    CHECK (phazite::describeUndo (&s) == juce::String ("Undo Put My Kick on Pad 60"));
    rows = phazite::getSamplerSounds (s, trackID);
    REQUIRE (rows->size() == 17);
    CHECK (rows->back().note == 60);
    CHECK (rows->back().name == juce::String ("My Kick"));
    CHECK (playedSampler (id)->getPadSound (60) != nullptr);
    phazite::undo (s);
    CHECK (playedSampler (id)->getPadSound (60) == nullptr);

    // On the snare's second layer, beside its own: saved by its layer's name, played, and taken off again.
    REQUIRE (phazite::setPadSound (s, id, 38, sample, 1));
    CHECK (phazite::describeUndo (&s) == juce::String ("Undo Put My Kick on Pad 38's Layer 2"));
    CHECK (phazite::test::copyDevice (s, id).getChildWithName (phazite::schema::SOUNDS)[phazite::schema::getPadSoundFile (38, 1)]
           == juce::var ("Audio/My Kick.wav"));
    CHECK (phazite::schema::getPadSoundFile (38, 1).toString() == juce::String ("pad38SoundFile2"));
    CHECK (phazite::getPadName (s, id, 38) == juce::String ("Snare"));
    CHECK (phazite::getPadName (s, id, 38, 1) == juce::String ("My Kick"));
    CHECK (playedSampler (id)->getPadSound (38, 1) != nullptr);
    phazite::clearPadSound (s, id, 38, 1);
    CHECK (phazite::describeUndo (&s) == juce::String ("Undo Clear Pad 38's Layer 2"));
    CHECK (phazite::getPadName (s, id, 38, 1).isEmpty());
    CHECK (playedSampler (id)->getPadSound (38, 1) == nullptr);

    // A pad with a sound on another layer than its first isn't empty.
    REQUIRE (phazite::setPadSound (s, id, 70, sample, 2));
    CHECK_FALSE (phazite::isPadEmpty (s, id, 70));
    CHECK (phazite::getSamplerSounds (s, trackID)->back().note == 70);
    phazite::undo (s);
    CHECK (phazite::isPadEmpty (s, id, 70));

    // Opened again from its file, the pad plays its file.
    song.reopen();
    auto& reopened = *phazite::findSong (song.context);
    const auto drums = phazite::getInstrument (reopened, trackID);
    REQUIRE (phazite::isDrumSampler (reopened, drums));
    REQUIRE (playedSampler (drums) != nullptr);
    CHECK (playedSampler (drums)->hasOwnSound (36));
    CHECK (phazite::getPadName (reopened, drums, 36) == juce::String ("My Kick"));

    // Back to the kit's sound, as an undo step.
    phazite::clearPadSound (reopened, drums, 36);
    CHECK (phazite::describeUndo (&reopened) == juce::String ("Undo Reset Pad 36"));
    CHECK_FALSE (playedSampler (drums)->hasOwnSound (36));
}

TEST_CASE ("A pad's sound changed by hand while the song plays isn't read again by the next plan: the other pads ring on")
{
    // The audit of 2026-11-20: a pad's sound set by hand is loaded at once (SongPlayer::takeValue()), but the change also
    // marked the sampler's sounds as changed, and the next plan, after any later edit on the track, loaded every pad again:
    // each file read anew, each a new sound, and every hit of a file pad still ringing faded out over 5 ms. Pad 36's long
    // sound rings while the song plays; pad 38's sound is changed by hand; then a note is added, which makes a plan: pad 36
    // rings on as it does where pad 38 wasn't changed, sample for sample. Its file is written over meanwhile, so that it
    // would be another sound if it were read again (a file read again unchanged gives the same sound back: the test after).
    phazite::test::TemporaryFolder elsewhere;
    const auto longSound = elsewhere.folder.getChildFile ("Long.wav"), shortSound = elsewhere.folder.getChildFile ("Short.wav"),
               otherSound = elsewhere.folder.getChildFile ("Other.wav");
    writeWav (longSound, 3.0);
    writeWav (shortSound, 0.2);
    writeWav (otherSound, 0.3);

    const auto playedAfterEdit = [&] (bool changePad38)
    {
        phazite::test::TestSong song;
        song.setTempo (120.0);
        const auto drums = song.setInstrument (song.firstTrack, DrumSampler::typeID);
        auto& s = *phazite::findSong (song.context);
        REQUIRE (phazite::setPadSound (s, drums, 36, longSound));
        REQUIRE (phazite::setPadSound (s, drums, 38, shortSound));
        song.setParameter (drums, "pad36Hold", DrumSampler::wholeSound);
        const auto clip = song.addMidiClip (song.firstTrack, 0.0, 16.0);
        song.addNote (clip, 36, 0.0, 0.25);
        phazite::test::EnginePlayback playback (phazite::test::EnginePlayback::Input::silence,
                                                phazite::test::EnginePlayback::Timing::asRender);
        song.run ("transport.playStop");
        playback.play (0.5);
        const auto copy = song.getProject().getFolder().getChildFile ("Audio/Long.wav");
        REQUIRE (copy.deleteFile());
        writeWav (copy, 2.0);

        if (changePad38)
        {
            REQUIRE (phazite::setPadSound (s, drums, 38, otherSound));
            playback.play (0.1);
        }
        else
        {
            playback.play (0.1);
        }

        song.addNote (clip, 40, 12.0, 0.25); // far ahead: a plan, and nothing more to hear
        return playback.play (1.0);
    };

    const auto plain = playedAfterEdit (false), changed = playedAfterEdit (true);
    REQUIRE (plain.getMagnitude (0, 0, plain.getNumSamples()) > 0.1f); // pad 36 rings throughout
    auto largest = 0.0f;

    for (int i = 0; i < plain.getNumSamples(); ++i)
        largest = std::max (largest, std::abs (changed.getSample (0, i) - plain.getSample (0, i)));

    CHECK (largest < 1.0e-6f);
}

TEST_CASE ("A pad's file and a wavetable's are read once while anything holds what was read: read again, the same sound comes back")
{
    // So that a pad loaded again (an undo that puts a sampler's sounds back, a song applied) plays on, its sound the same: a
    // new one, though alike, fades out every hit of the old one still ringing. As the sampler's are (readSampleSound()).
    phazite::test::TestSong song;
    phazite::test::TemporaryFolder elsewhere;
    const auto sample = elsewhere.folder.getChildFile ("Hit.wav");
    writeWav (sample, 0.2);
    const auto drums = song.setInstrument (song.firstTrack, DrumSampler::typeID);
    auto& s = *phazite::findSong (song.context);
    REQUIRE (phazite::setPadSound (s, drums, 36, sample));
    REQUIRE (phazite::findDevice (s, drums) != nullptr);
    const auto sounds = *phazite::findDevice (s, drums); // the device's value, whose sounds the loader reads

    DrumSampler first, second;
    phazite::loadPadSounds (first, s, sounds, std::array { 36 });
    phazite::loadPadSounds (second, s, sounds, std::array { 36 });
    REQUIRE (first.hasOwnSound (36));
    REQUIRE (first.getPadSound (36) != nullptr);
    CHECK (first.getPadSound (36) == second.getPadSound (36));

    // Written over, it is another sound.
    const auto copy = song.getProject().getFolder().getChildFile ("Audio/Hit.wav");
    REQUIRE (copy.deleteFile());
    writeWav (copy, 0.3);
    DrumSampler third;
    phazite::loadPadSounds (third, s, sounds, std::array { 36 });
    REQUIRE (third.getPadSound (36) != nullptr);
    CHECK (third.getPadSound (36) != first.getPadSound (36));
    CHECK (third.getPadSound (36)->audio.getNumSamples() > first.getPadSound (36)->audio.getNumSamples());

    // A wavetable's file the same.
    const auto table = phazite::readWavetable (sample);
    REQUIRE (table != nullptr);
    CHECK (phazite::readWavetable (sample) == table);
}

TEST_CASE ("A drum pad on a track of its own plays there, leaving its sampler's track, following that track's mute and effects, "
           "heard by sidechains, and comes back as an undo step")
{
    // Drums with a kick at the start and a snare a second in (120 bpm); and a bass track.
    const auto song = phazite::createSong();
    auto& model = *song;
    const auto tracks = phazite::ensureTracks (model, 2);
    const auto drums = tracks[0], bass = tracks[1];
    phazite::setTrackName (model, drums, "Drums");
    const auto sampler = phazite::test::setOwnInstrument (model, drums, DrumSampler::typeID);
    REQUIRE (sampler.isValid());
    using phazite::test::at, phazite::test::lasting;
    const auto clip = phazite::test::addMidiClip (model, drums, { at (0.0), at (4.0) }, "Beat");
    phazite::test::addMidiNote (model, clip, 36, at (0.0), lasting (0.25), 127);
    phazite::test::addMidiNote (model, clip, 38, at (2.0), lasting (0.25), 127);

    // The kick's peak in the first half second, and the snare's in the half second from one second.
    const auto peaks = [&model]
    {
        const auto audio = phazite::renderWithOwnEngine (model, 2 * 44100, 44100.0, 512);
        return std::pair (audio.getMagnitude (0, 0, 22050), audio.getMagnitude (0, 44100, 22050));
    };

    const auto [kick, snare] = peaks();
    REQUIRE (kick > 0.1f);
    REQUIRE (snare > 0.1f);
    const auto ringing = 0.01f * kick; // what is left of the kick at most, a second on

    // On a track of its own, right after the drums', named after it: heard as before.
    const auto padTrack = phazite::givePadItsOwnTrack (model, sampler, 36);
    REQUIRE (padTrack.isValid());
    CHECK (phazite::describeUndo (&model) == juce::String ("Undo Give Pad 36 Its Own Track"));
    CHECK (phazite::findPadTrack (model, sampler, 36) == padTrack);
    CHECK (phazite::givePadItsOwnTrack (model, sampler, 36) == padTrack); // it has one already
    CHECK_FALSE (phazite::findPadTrack (model, sampler, 38).isValid());
    REQUIRE (phazite::getPlayedPad (model, padTrack).has_value());
    CHECK (phazite::getPlayedPad (model, padTrack)->first == sampler);
    CHECK (phazite::getPlayedPad (model, padTrack)->second == 36);
    CHECK (phazite::getTrackIDs (model)[1] == padTrack);
    CHECK (phazite::test::getTrackProperty (model, padTrack, phazite::schema::trackName).toString() == juce::String ("Kick"));

    auto [onItsOwn, snareStill] = peaks();
    CHECK (onItsOwn == doctest::Approx (kick).epsilon (0.01));
    CHECK (snareStill == doctest::Approx (snare).epsilon (0.01));

    // The drums muted: the kick with them, its track theirs as a folder's tracks are; its own track muted: the kick alone.
    phazite::setTrackMuted (model, drums, true);
    auto [kickWithDrumsMuted, snareWithDrumsMuted] = peaks();
    CHECK (kickWithDrumsMuted < 1.0e-4f);
    CHECK (snareWithDrumsMuted < 1.0e-4f);
    CHECK (phazite::isTrackMuted (model, padTrack, true));
    CHECK_FALSE (phazite::isTrackMuted (model, padTrack, false));
    phazite::setTrackMuted (model, drums, false);
    phazite::setTrackMuted (model, padTrack, true);
    auto [kickMuted, snareAlone] = peaks();
    CHECK (kickMuted < 1.0e-4f);
    CHECK (snareAlone == doctest::Approx (snare).epsilon (0.01));
    CHECK_FALSE (phazite::isTrackMuted (model, drums, true));
    phazite::setTrackMuted (model, padTrack, false);

    // The drums soloed: the kick plays with them; the kick's track soloed: the kick alone, the sampler playing it still.
    phazite::setTrackSoloed (model, drums, true);
    auto [kickWithDrumsSoloed, snareSoloed] = peaks();
    CHECK (kickWithDrumsSoloed == doctest::Approx (kick).epsilon (0.01));
    CHECK (snareSoloed == doctest::Approx (snare).epsilon (0.01));
    CHECK_FALSE (phazite::isSilencedBySolo (model, padTrack));
    CHECK (phazite::isSilencedBySolo (model, bass));
    phazite::setTrackSoloed (model, drums, false);
    phazite::setTrackSoloed (model, padTrack, true);
    auto [kickSoloed, snareSoloedOut] = peaks();
    CHECK (kickSoloed == doctest::Approx (kick).epsilon (0.01));
    CHECK (snareSoloedOut < ringing);
    CHECK (phazite::isSilencedBySolo (model, drums));
    phazite::setTrackSoloed (model, padTrack, false);

    // Neither frozen nor bounced while it has pads on tracks of their own, which its render would leave out.
    CHECK (phazite::hasPadsOnOwnTracks (model, drums));
    CHECK_FALSE (phazite::hasPadsOnOwnTracks (model, bass));

    // Its own effects: a gain 12 dB down on its track turns the kick alone down.
    const auto gain = phazite::test::addTestDevice (model, padTrack, phazite::test::TestGain::typeID);
    phazite::test::setValueAsControl (model, phazite::ParameterRef { gain, "gain" }, -12.0f);
    auto [kickDown, snareAsIs] = peaks();
    CHECK (kickDown == doctest::Approx (kick * juce::Decibels::decibelsToGain (-12.0f)).epsilon (0.02));
    CHECK (snareAsIs == doctest::Approx (snare).epsilon (0.01));

    // A sidechain on the bass listening to it hears the kick, and the kick alone, its track muted or not.
    const auto listener = phazite::test::addTestDevice (model, bass, phazite::test::TestSidechain::typeID);
    phazite::setSidechainSource (model, listener, padTrack);
    phazite::setTrackMuted (model, drums, true);
    phazite::setTrackMuted (model, padTrack, true);
    auto [heardKick, heardSnare] = peaks();
    CHECK (heardKick > 0.5f * kickDown);
    CHECK (heardSnare < ringing);
    phazite::setTrackMuted (model, drums, false);
    phazite::setTrackMuted (model, padTrack, false);
    phazite::setSidechainSource (model, listener, {});

    // Back on the drums' track, its track gone, as one undo step; and undone, on its own again.
    phazite::bringPadBack (model, sampler, 36);
    CHECK (phazite::describeUndo (&model) == juce::String ("Undo Bring Pad 36 Back"));
    CHECK_FALSE (phazite::findPadTrack (model, sampler, 36).isValid());
    auto [kickBack, snareBack] = peaks();
    CHECK (kickBack == doctest::Approx (kick).epsilon (0.01));
    CHECK (snareBack == doctest::Approx (snare).epsilon (0.01));
    phazite::undo (model);
    CHECK (phazite::findPadTrack (model, sampler, 36) == padTrack);
    phazite::setTrackMuted (model, padTrack, true);
    CHECK (peaks().first < 1.0e-4f);
}

TEST_CASE ("A drum pad given a track of its own plays where its sampler's track plays, into the track that one plays into too")
{
    // Drums into Fed (a saved output), whose fader is all the way down: the kick, played on the drums' track, is silent at
    // the master; on a track of its own, it goes where the drums go, into Fed, and stays silent there (it played to the
    // master before, the bounce's M1 the same way).
    const auto song = phazite::createSong();
    auto& model = *song;
    const auto tracks = phazite::ensureTracks (model, 2);
    const auto drums = tracks[0], fed = tracks[1];
    const auto sampler = phazite::test::setOwnInstrument (model, drums, DrumSampler::typeID);
    REQUIRE (sampler.isValid());
    using phazite::test::at, phazite::test::lasting;
    const auto clip = phazite::test::addMidiClip (model, drums, { at (0.0), at (4.0) }, "Beat");
    phazite::test::addMidiNote (model, clip, 36, at (0.0), lasting (0.25), 127);
    REQUIRE (phazite::setSavedOutput (model, drums, fed));
    phazite::setChannelVolume (model, fed, -100.0f);
    const auto peak = [&model] { return phazite::renderWithOwnEngine (model, 44100, 44100.0, 512).getMagnitude (0, 0, 22050); };
    CHECK (peak() < 1.0e-4f);

    const auto padTrack = phazite::givePadItsOwnTrack (model, sampler, 36);
    REQUIRE (padTrack.isValid());
    CHECK (phazite::getOutput (model, padTrack) == fed);
    CHECK (peak() < 1.0e-4f);
    phazite::undo (model);
    CHECK_FALSE (phazite::findPadTrack (model, sampler, 36).isValid());
}

TEST_CASE ("A pad on a track of its own rings on after its sampler's own sound has ended: the sampler doesn't sleep under it")
{
    // Played as an audio device plays it (a render never sleeps): the crash's part on an output of its own, hit once. The
    // sampler's own channels are silent from the start, and a runner silent for a quarter of a second went to sleep, so
    // the crash on its own track stopped dead there.
    phazite::engine::DeviceRunner runner (DrumSampler::info, std::make_unique<DrumSampler>());
    runner.prepare (testRate, testBlockSize);
    juce::AudioBuffer<float> buffer (2, testBlockSize), part (2, testBlockSize);
    const devices::PartOutput crash { 49, { part.getWritePointer (0), part.getWritePointer (1) } };
    const auto values = getDefaults();
    phazite::engine::DeviceRunner::Block block;
    block.values = values;
    block.partOutputs = std::span (&crash, 1);
    block.isPlaying = true;
    std::array<NoteEvent, 1> hit { noteOn (0, 49) };
    auto loudestEarly = 0.0f, loudestLate = 0.0f;

    for (int done = 0; done < (int) testRate; done += testBlockSize)
    {
        // Cleared by its pointers, which the sampler writes through (AudioBuffer::clear() marks it clear, and its level reads
        // nothing then).
        buffer.clear();

        for (int channel = 0; channel < 2; ++channel)
            juce::FloatVectorOperations::clear (part.getWritePointer (channel), testBlockSize);

        block.events = done == 0 ? std::span<NoteEvent> (hit) : std::span<NoteEvent>();
        runner.process (buffer, 0, testBlockSize, block);
        CHECK (buffer.getMagnitude (0, testBlockSize) == 0.0f); // all of it on its own track
        auto& loudest = done >= (int) (testRate / 2) ? loudestLate : loudestEarly;
        loudest = std::max (loudest, part.getMagnitude (0, 0, testBlockSize));
    }

    REQUIRE (loudestEarly > 0.05f);
    CHECK (loudestLate > 0.01f);
}

TEST_CASE ("A pad tuned down plays the silence inside its sound through, as a render does: the sampler never sleeps under a hit")
{
    // The audit of 2026-11-20: the runner lets a device sleep once it has been silent for as long as the tail it reports, and
    // the drum sampler's was its longest sound's length at its own rate, though Tune plays a sound up to four times as long
    // (and a Sweep from below longer still). A sound with a stretch of silence inside it, tuned two octaves down, slept in the
    // middle of its hit and lost what came after, which a render (that never sleeps) played. A sound of a tenth of a second
    // of a sine, a silence longer than the default kit's longest sound (the tail the sampler reports, its pads' longest), and
    // a tenth again; two octaves down, four times as long.
    const auto gap = DrumSampler().getTailSeconds() + 0.25;
    const auto length = gap + 0.2;
    auto gapped = std::make_shared<DrumSampler::Sound>();
    gapped->sampleRate = testRate;
    gapped->audio.setSize (1, (int) (length * testRate));

    for (int i = 0; i < gapped->audio.getNumSamples(); ++i)
    {
        const auto inGap = i >= (int) (0.1 * testRate) && i < (int) ((0.1 + gap) * testRate);
        gapped->audio.setSample (0, i, inGap ? 0.0f : (float) (0.5 * std::sin (juce::MathConstants<double>::twoPi * 440.0 * i / testRate)));
    }

    auto values = getDefaults();
    set (values, 60, DrumSampler::mode, 0.0f); // Trigger
    set (values, 60, DrumSampler::hold, DrumSampler::wholeSound);
    set (values, 60, DrumSampler::tune, -24.0f);

    const auto played = [&] (bool rendering)
    {
        phazite::engine::DeviceRunner runner (DrumSampler::info, std::make_unique<DrumSampler>());
        runner.prepare (testRate, testBlockSize);
        static_cast<DrumSampler&> (runner.getProcessor()).setSound (60, gapped);
        phazite::engine::DeviceRunner::Block block;
        block.values = values;
        block.isPlaying = true;
        block.isRendering = rendering;
        juce::AudioBuffer<float> buffer (2, testBlockSize);
        std::array<NoteEvent, 2> hit { noteOn (0, 60), NoteEvent { NoteEvent::Type::noteOff, 100, 60, 0.0f } };
        std::vector<float> left;

        for (int done = 0; done < (int) ((4.0 * length + 0.5) * testRate); done += testBlockSize)
        {
            buffer.clear();
            block.events = done == 0 ? std::span<NoteEvent> (hit) : std::span<NoteEvent>();
            runner.process (buffer, 0, testBlockSize, block);

            for (int i = 0; i < testBlockSize; ++i)
                left.push_back (buffer.getSample (0, i));
        }

        return left;
    };

    const auto live = played (false), rendered = played (true);
    const auto secondTenth = [&] (const std::vector<float>& sound)
    { return peakOf (sound, (size_t) ((4.0 * (0.1 + gap) + 0.1) * testRate), (size_t) ((4.0 * length - 0.1) * testRate)); };
    REQUIRE (secondTenth (rendered) > 0.1f);
    CHECK (secondTenth (live) > 0.1f);
    auto largest = 0.0f;

    for (size_t i = 0; i < live.size(); ++i)
        largest = std::max (largest, std::abs (live[i] - rendered[i]));

    CHECK (largest == 0.0f);
}

TEST_CASE ("Stopping playback cuts the hits that had only just begun, and lets the others ring")
{
    // A hit, then all notes off at 0.5 s: from 20 ms after it, what is left of the hit.
    const auto leftAfter = [] (int note, int hitAt, bool stopped)
    {
        constexpr int offAt = 24064; // a block's start
        DrumSampler sampler;
        sampler.prepare (testRate, testBlockSize);
        const auto played = play (
            sampler, getDefaults(), 48000, { noteOn (hitAt, note), { NoteEvent::Type::allNotesOff, offAt, 0, 0.0f } }, [] (int) {},
            stopped ? offAt : 48000);
        return peakOf (played.left, offAt + 960, offAt + 9600);
    };

    // The open hat begun 5 ms before Stop, as the loop's first hit is when Stop comes as it goes round: gone.
    CHECK (leftAfter (46, 24064 - 240, true) < 1.0e-6f);

    // A jump while playing lets it ring, and so does Stop a hit begun long before (the crash, 0.5 s before).
    CHECK (leftAfter (46, 24064 - 240, false) > 0.01f);
    CHECK (leftAfter (49, 0, true) > 0.01f);
}

TEST_CASE ("A hit that needs a voice while every voice sounds fades out the quietest dying away, or else the oldest, over 5 ms")
{
    // Thirty-two long hits, a sine a second long on each of two pads, then a 33rd: what it took away of the 32 is what they
    // and the 33rd play apart, less what they play together. A cut dead takes it all at once; a fade, from nothing over 5 ms.
    const auto playHits = [] (const std::vector<NoteEvent>& events, const std::vector<float>& values)
    {
        DrumSampler sampler;
        sampler.prepare (testRate, testBlockSize);
        sampler.setSound (60, makeSine (220.0, 1.0, testRate));
        sampler.setSound (61, makeSine (330.0, 1.0, testRate));
        return play (sampler, values, 9600, events);
    };

    constexpr int stealAt = 4800, fadeSamples = 240; // 5 ms at 48 kHz
    std::vector<NoteEvent> first;

    for (int i = 0; i < DrumSampler::maxVoices; ++i)
        first.push_back (noteOn (i, 60 + i % 2, 0.5f));

    auto all = first;
    all.push_back (noteOn (stealAt, 61, 0.5f));

    const auto takenAway = [&] (const std::vector<float>& values)
    {
        const auto together = playHits (all, values), apart = playHits (first, values),
                   last = playHits ({ noteOn (stealAt, 61, 0.5f) }, values);
        std::vector<float> taken;

        for (size_t i = 0; i < together.left.size(); ++i)
            taken.push_back (apart.left[i] + last.left[i] - together.left[i]);

        return taken;
    };

    // None dying away: the oldest, the first hit, fades out from where it is.
    auto taken = takenAway (getDefaults());
    CHECK (peakOf (taken, 0, stealAt) < 1.0e-6f);
    const auto early = peakOf (taken, stealAt, stealAt + fadeSamples / 16);
    const auto whole = peakOf (taken, stealAt, stealAt + 2 * fadeSamples);
    CAPTURE (early);
    CAPTURE (whole);
    REQUIRE (whole > 0.1f);
    CHECK (early < 0.15f * whole);
    CHECK (peakOf (taken, stealAt + fadeSamples + 1, 9600) == doctest::Approx (0.25f).epsilon (0.02)); // the first hit, gone

    // With pad 61's hits held only 10 ms and decaying over a second, the quietest of them dying away is taken: the first of
    // pad 61's, the second hit, less loud by now than a held one.
    auto values = getDefaults();
    set (values, 61, DrumSampler::hold, 10.0f);
    set (values, 61, DrumSampler::decay, 1000.0f);
    taken = takenAway (values);
    CHECK (peakOf (taken, stealAt + fadeSamples + 1, 9600) < 0.25f); // what is left of a decaying hit, less than a held one
    CHECK (peakOf (taken, stealAt + fadeSamples + 1, 9600) > 0.01f);
}

TEST_CASE ("A drum pad that cuts itself stops its earlier hits as it is hit again; one that doesn't lets them ring on under it")
{
    // An 808's long boom, hit twice 100 ms apart: cut, only the second sounds 10 ms after it, as it would alone.
    const auto playTwice = [] (bool cuts)
    {
        DrumSampler sampler;
        sampler.prepare (testRate, testBlockSize);
        sampler.setSound (60, makeSine (55.0, 1.0, testRate));
        auto values = getDefaults();
        set (values, 60, DrumSampler::cutItself, cuts ? 1.0f : 0.0f);
        return play (sampler, values, 24000, { noteOn (0, 60), noteOn (4800, 60) }).left;
    };

    DrumSampler alone;
    alone.prepare (testRate, testBlockSize);
    alone.setSound (60, makeSine (55.0, 1.0, testRate));
    const auto second = play (alone, getDefaults(), 24000, { noteOn (4800, 60) }).left;
    const auto differs = [&second] (const std::vector<float>& played)
    {
        auto most = 0.0f;

        for (size_t i = 4800 + 480; i < played.size(); ++i)
            most = std::max (most, std::abs (played[i] - second[i]));

        return most;
    };

    CHECK (differs (playTwice (true)) < 1.0e-6f);
    CHECK (differs (playTwice (false)) > 0.1f);
    CHECK (DrumSampler::info.parameters[(size_t) DrumSampler::getParameterIndex (36, DrumSampler::cutItself)].id == "pad36CutItself");
    CHECK (getDefaults()[(size_t) DrumSampler::getParameterIndex (36, DrumSampler::cutItself)] == doctest::Approx (0.0f));
}

TEST_CASE ("A drum pad's sound file with samples that aren't numbers plays them as silence")
{
    // A float file, as one can hold infinities and what isn't a number, or values beyond any level, among its samples.
    phazite::test::TestSong song;
    phazite::test::TemporaryFolder elsewhere;
    const auto file = elsewhere.folder.getChildFile ("Broken.wav");
    juce::AudioBuffer<float> audio (1, 4800);

    for (int i = 0; i < audio.getNumSamples(); ++i)
        audio.setSample (0, i, 0.5f * (float) std::sin (0.05 * i));

    audio.setSample (0, 100, std::numeric_limits<float>::quiet_NaN());
    audio.setSample (0, 200, std::numeric_limits<float>::infinity());
    audio.setSample (0, 300, 1.0e30f);

    {
        std::unique_ptr<juce::OutputStream> stream = std::make_unique<juce::FileOutputStream> (file);
        auto writer = juce::WavAudioFormat().createWriterFor (
            stream, juce::AudioFormatWriterOptions {}.withSampleRate (48000.0).withNumChannels (1).withBitsPerSample (32));
        REQUIRE (writer != nullptr);
        REQUIRE (writer->writeFromAudioSampleBuffer (audio, 0, audio.getNumSamples()));
    }

    const auto id = song.setInstrument (song.firstTrack, DrumSampler::typeID);
    auto& s = *phazite::findSong (song.context);
    REQUIRE (phazite::setPadSound (s, id, 36, file));
    phazite::getSession (song.context)->update();
    auto* sampler = phazite::findProcessor<DrumSampler> (phazite::makeDeviceHandle (s, id));
    REQUIRE (sampler != nullptr);
    const auto* sound = sampler->getPadSound (36);
    REQUIRE (sound != nullptr);
    REQUIRE (sound->audio.getNumSamples() == 4800);

    for (const auto at : { 100, 200, 300 })
        CHECK (juce::exactlyEqual (sound->audio.getSample (0, at), 0.0f));

    CHECK (sound->audio.getSample (0, 101) == doctest::Approx (audio.getSample (0, 101)));
}

TEST_CASE ("A drum pad that cuts itself stops its earlier hits on every layer, and on a track of its own too")
{
    // The reviewer's finding 8 (2026-11-15).
    // Two sines a second long stacked on one pad, hit twice 100 ms apart: cut, only the second hit's layers sound 10 ms
    // after it; and the same where the pad plays into an output of its own (a pad on its own track).
    const auto playHits = [] (bool cuts, bool ownOutput, std::vector<int> hits)
    {
        DrumSampler sampler;
        sampler.prepare (testRate, testBlockSize);
        sampler.setSound (60, 0, makeSine (55.0, 1.0, testRate));
        sampler.setSound (60, 1, makeSine (82.5, 1.0, testRate));
        auto values = getDefaults();
        set (values, 60, DrumSampler::cutItself, cuts ? 1.0f : 0.0f);
        std::vector<float> left;
        juce::AudioBuffer<float> buffer (2, testBlockSize), own (2, testBlockSize);
        std::vector<NoteEvent> inBlock;

        for (int done = 0; done < 24000; done += testBlockSize)
        {
            buffer.clear();
            own.clear();
            inBlock.clear();

            for (const auto at : hits)
                if (at >= done && at < done + testBlockSize)
                    inBlock.push_back (noteOn (at - done, 60));

            float* channels[] = { buffer.getWritePointer (0), buffer.getWritePointer (1) };
            const devices::PartOutput output { 60, { own.getWritePointer (0), own.getWritePointer (1) } };
            devices::ProcessContext block;
            block.channels = channels;
            block.numChannels = 2;
            block.numSamples = testBlockSize;
            block.parameters = values;
            block.events = inBlock;
            block.isPlaying = true;

            if (ownOutput)
                block.partOutputs = std::span<const devices::PartOutput> (&output, 1);

            sampler.process (block);

            for (int i = 0; i < testBlockSize; ++i)
                left.push_back ((ownOutput ? own : buffer).getSample (0, i));
        }

        return left;
    };

    for (const auto ownOutput : { false, true })
    {
        CAPTURE (ownOutput);
        const auto cut = playHits (true, ownOutput, { 0, 4800 }), rung = playHits (false, ownOutput, { 0, 4800 });
        const auto second = playHits (true, ownOutput, { 4800 });
        auto cutApart = 0.0f, rungApart = 0.0f;

        // Cut, the first hit's layers have gone 10 ms after the second, which plays as it would alone; rung on, they are
        // still there under it.
        for (size_t i = 4800 + 480; i < cut.size(); ++i)
        {
            cutApart = std::max (cutApart, std::abs (cut[i] - second[i]));
            rungApart = std::max (rungApart, std::abs (rung[i] - second[i]));
        }

        CHECK (cutApart < 1.0e-6f);
        CHECK (rungApart > 0.1f);
        CHECK (peakOf (second, 4800, 24000) > 0.1f);
    }
}

TEST_CASE ("Several drum hits that each take a voice on one sample fade out each voice they take")
{
    // The reviewer's finding 8 (2026-11-15).
    // Thirty-two long hits, then four more on one sample, which take the four oldest: each fades out over 5 ms, rather than
    // all but one cut dead. What was taken away (the 32 and the four apart, less together) against the four oldest alone,
    // faded by the ramp a voice taken fades by: alike.
    const auto playHits = [] (const std::vector<NoteEvent>& events)
    {
        DrumSampler sampler;
        sampler.prepare (testRate, testBlockSize);

        for (int pad = 60; pad < 64; ++pad)
            sampler.setSound (pad, makeSine (110.0 * (pad - 58), 1.0, testRate));

        return play (sampler, getDefaults(), 9600, events);
    };

    constexpr int stealAt = 4800;
    const auto fadeStep = 1.0 / (0.005 * testRate);
    std::vector<NoteEvent> first, oldest, four;

    for (int i = 0; i < DrumSampler::maxVoices; ++i)
        first.push_back (noteOn (i, 60 + i % 4, 0.5f));

    oldest.assign (first.begin(), first.begin() + 4);

    for (int pad = 60; pad < 64; ++pad)
        four.push_back (noteOn (stealAt, pad, 0.5f));

    auto all = first;
    all.insert (all.end(), four.begin(), four.end());
    const auto together = playHits (all), apart = playHits (first), fourAlone = playHits (four), taken = playHits (oldest);
    auto away = 0.0, notes = 0.0;

    for (size_t i = stealAt; i < together.left.size(); ++i)
    {
        const auto gone = (double) apart.left[i] + fourAlone.left[i] - together.left[i];
        const auto faded = (double) taken.left[i] * std::min (1.0, (double) (i - stealAt) * fadeStep);
        away += (gone - faded) * (gone - faded);
        notes += (double) taken.left[i] * taken.left[i];
    }

    CAPTURE (away / notes);
    CHECK (away / notes < 0.001);
}

TEST_CASE ("A drum sampler that plays nothing holds at most two of the sounds given a pad, and lets go of one it played by itself")
{
    // The reviewer's finding 3 (2026-11-15).
    DrumSampler sampler;
    sampler.prepare (testRate, testBlockSize);
    std::vector<std::weak_ptr<const DrumSampler::Sound>> given;

    for (int n = 0; n < 100; ++n)
    {
        std::shared_ptr<const DrumSampler::Sound> sound = makeSine (220.0 + n, 0.1, testRate);
        given.push_back (sound);
        sampler.setSound (60, std::move (sound));
    }

    const auto alive = std::count_if (given.begin(), given.end(), [] (const auto& each) { return ! each.expired(); });
    CHECK (alive <= 2);
    CHECK (alive >= 1);

    // One it played, swapped for another: gone once its hit has faded and a clear block has passed, when its owner next asks.
    play (sampler, getDefaults(), 512, { noteOn (0, 60) });
    const std::weak_ptr<const DrumSampler::Sound> played = given.back();
    sampler.setSound (60, makeSine (330.0, 1.0, testRate));
    CHECK (! played.expired());
    play (sampler, getDefaults(), 2048, {});
    sampler.releaseUnused();
    CHECK (played.expired());
}
