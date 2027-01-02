// SPDX-License-Identifier: AGPL-3.0-or-later
// The presets that come with Phazite (resources/presets; docs/design.md, section 9): each one a device's, in Phazite's own
// format (song/base/internal/Schema.h: schema::preset), in its device's folder, naming every parameter the device has
// and no other, within their ranges, and tables it has, written as Save Preset writes them; and each one playing: an
// instrument a chord and a bass note, an effect a beat and a tone, coming out with sound, without anything that isn't a
// number, and without going far over full scale; and the instruments leveled alike, none of their notes or chords
// peaking above -1 dBFS.
#include "ApplyFromTree.h"
#include "EnginePlayback.h"
#include "GoldenFiles.h"
#include "TestDeviceValues.h"
#include "TestHelpers.h"
#include "TestInstruments.h"
#include "TestPacks.h"
#include "TestSong.h"
#include "UndoCheck.h"
#include "devices/age/Age.h"
#include "devices/amp/Amp.h"
#include "devices/delay/Delay.h"
#include "devices/drums/DrumSampler.h"
#include "devices/drums/FactoryDrums.h"
#include "devices/dsp/DelayLine.h"
#include "devices/dsp/Random.h"
#include "devices/dynamics/Compressor.h"
#include "devices/dynamics/Limiter.h"
#include "devices/dynamics/Multiband.h"
#include "devices/eq/Equalizer.h"
#include "devices/filter/FilterEffect.h"
#include "devices/fm/FmSynth.h"
#include "devices/motion/Motion.h"
#include "devices/reverb/Reverb.h"
#include "devices/sampler/FactorySamples.h"
#include "devices/sampler/Sampler.h"
#include "devices/saturation/Saturator.h"
#include "devices/stereo/Stereo.h"
#include "devices/synth/Synth.h"
#include "devices/time/Time.h"
#include "devices/tuner/Tuner.h"
#include "devices/vocoder/Vocoder.h"
#include "devices/wavetable/FactoryWavetables.h"
#include "engine/nodes/LoudnessMeter.h"
#include "player/devices/PlayedDevice.h"
#include "player/playback/internal/PlaybackSession.h"
#include "song/arrangement/internal/Tracks.h"
#include "song/base/Utf8.h"
#include "song/base/internal/Devices.h"
#include "song/base/internal/Schema.h"
#include "song/devices/DeviceHandle.h"
#include "song/devices/SamplerInstrumentModel.h"
#include "song/devices/internal/Parameters.h"
#include "song/mixer/MixerModel.h"
#include "song/mixer/internal/Mixer.h"
#include "song/mixer/internal/Sidechain.h"
#include "song/presets/PresetModel.h"
#include "song/presets/internal/Presets.h"
#include "song/project/internal/Project.h"
#include "song/project/internal/ProjectContext.h"
#include "song/versions/internal/ApplySong.h"

#include <array>
#include <cmath>
#include <string>

namespace
{
namespace devices = phazite::devices;
namespace keys = phazite::schema::preset;
constexpr double testRate = 48000.0;
constexpr int testBlockSize = 256;

juce::String toString (std::string_view text)
{
    return phazite::toString (text);
}

juce::File getFactoryPresets()
{
    return phazite::test::getFactoryPresetsFolder();
}

juce::Array<juce::File> getPresetFiles()
{
    auto files = getFactoryPresets().findChildFiles (juce::File::findFiles, true, juce::String ("*") + phazite::presetExtension);
    files.sort();
    return files;
}

// The presets whose sound is in a pack Phazite downloads only when a user asks (services/SoundPack.h), so not on the machine
// that runs these tests: the Grand Piano, whose instrument is Phazite Grand Piano's. The tests that play presets leave it
// out by its name; tests/PianoPackTests.cpp plays it with its pack, as its own suite (docs/presets.md, "Grand Piano").
bool needsPack (const juce::File& file)
{
    return file.getRelativePathFrom (getFactoryPresets()).replaceCharacter ('\\', '/') == "Sampler/Keys/Grand Piano.phazitepreset";
}

const devices::DeviceInfo* findDevice (const juce::String& type)
{
    for (const auto* info : phazite::getOwnDevices())
        if (toString (info->typeID) == type)
            return info;

    return nullptr;
}

std::unique_ptr<devices::Processor> makeProcessor (const devices::DeviceInfo& info)
{
    const auto type = toString (info.typeID);

    if (type == devices::Synth::typeID)
        return std::make_unique<devices::Synth>();
    if (type == devices::FmSynth::typeID)
        return std::make_unique<devices::FmSynth>();
    if (type == devices::Sampler::typeID)
        return std::make_unique<devices::Sampler>();
    if (type == devices::DrumSampler::typeID)
        return std::make_unique<devices::DrumSampler>();
    if (type == devices::Equalizer::typeID)
        return std::make_unique<devices::Equalizer>();
    if (type == devices::Compressor::typeID)
        return std::make_unique<devices::Compressor>();
    if (type == devices::Limiter::typeID)
        return std::make_unique<devices::Limiter>();
    if (type == devices::Multiband::typeID)
        return std::make_unique<devices::Multiband>();
    if (type == devices::Reverb::typeID)
        return std::make_unique<devices::Reverb>();
    if (type == devices::Delay::typeID)
        return std::make_unique<devices::Delay>();
    if (type == devices::Saturator::typeID)
        return std::make_unique<devices::Saturator>();
    if (type == devices::Age::typeID)
        return std::make_unique<devices::Age>();
    if (type == devices::FilterEffect::typeID)
        return std::make_unique<devices::FilterEffect>();
    if (type == devices::Motion::typeID)
        return std::make_unique<devices::Motion>();
    if (type == devices::Stereo::typeID)
        return std::make_unique<devices::Stereo>();
    if (type == devices::Time::typeID)
        return std::make_unique<devices::Time>();
    if (type == devices::Vocoder::typeID)
        return std::make_unique<devices::Vocoder>();

    return {};
}

struct Played
{
    float peak = 0.0f;
    double rms = 0.0; // over the first second
    bool finite = true;
};

// A device for a preset, prepared for its values (a look-ahead among them), playing the preset's tables and sounds.
std::unique_ptr<devices::Processor> makeLoaded (const devices::DeviceInfo& info, const std::vector<float>& values, const juce::var& sounds)
{
    auto processor = makeProcessor (info);
    REQUIRE (processor != nullptr);
    processor->takeValuesBeforePrepare (values);
    processor->prepare (testRate, testBlockSize);

    if (auto* wavetable = dynamic_cast<devices::Synth*> (processor.get()))
        for (int osc = 0; osc < devices::Synth::numOscillators; ++osc)
            if (const auto name = sounds[phazite::schema::getOscillatorWavetable (osc)].toString(); name.isNotEmpty())
                wavetable->setTable (osc, devices::getFactoryWavetable (devices::findFactoryWavetable (name.toStdString())));

    if (auto* drums = dynamic_cast<devices::DrumSampler*> (processor.get()))
        for (int pad = 0; pad < devices::DrumSampler::numPads; ++pad)
            if (const auto name = sounds[phazite::schema::getPadSound (pad)].toString(); name.isNotEmpty())
                drums->setSound (pad, devices::getFactoryDrum (devices::findFactoryDrum (name.toStdString())));

    if (auto* sampler = dynamic_cast<devices::Sampler*> (processor.get()))
    {
        if (const auto name = sounds[phazite::schema::samplerSample].toString(); name.isNotEmpty())
            sampler->setSound (devices::getFactorySample (devices::findFactorySample (name.toStdString())));

        sampler->setInstrument (phazite::test::getOwnInstrument (sounds[phazite::schema::samplerInstrument].toString()));
    }

    return processor;
}

// Plays a device with a preset's values for a second and a half: an instrument a chord and a bass note for half a second
// (a drum sampler each of its kit's pads in turn, a 32nd note at 120 bpm apart, as a busy beat plays them), an effect a beat of
// noise bursts over a low tone (one for a voice its consonants, 12 dB under a beat's hits), with what went in mixed back as its
// mix says, as late as the effect is, as Phazite's engine plays it (engine/nodes/DeviceRunner.h).
Played play (const devices::DeviceInfo& info, const std::vector<float>& values, const juce::var& sounds)
{
    auto processor = makeLoaded (info, values, sounds);
    const auto isInstrument = info.kind == devices::DeviceKind::instrument;
    const auto isDrums = toString (info.typeID) == devices::DrumSampler::typeID;
    const auto numSamples = (int) (1.5 * testRate), release = (int) (0.5 * testRate);
    const auto padSpacing = (int) (testRate / 16.0);
    const auto mixIndex = devices::findParameter (info, devices::mixParameterID);
    const auto mix = mixIndex >= 0 ? values[(size_t) mixIndex] : 1.0f;
    const auto hits = info.family == devices::DeviceFamily::voice ? 0.125f : 0.5f;
    const auto dryLate = info.traits.delaysDry ? 0 : processor->getLatencySamples();
    juce::AudioBuffer<float> buffer (2, testBlockSize), dry (2, testBlockSize);
    std::array<devices::dsp::DelayLine, 2> dryDelays;
    devices::dsp::Random random (7);
    Played played;
    double energy = 0.0;

    for (auto& delay : dryDelays)
        delay.prepare (std::max (1, dryLate));

    for (int done = 0; done < numSamples; done += testBlockSize)
    {
        std::vector<devices::NoteEvent> events;

        if (isDrums)
        {
            for (int index = 0; index < devices::DrumSampler::kitPads; ++index)
                if (const auto at = index * padSpacing; at >= done && at < done + testBlockSize)
                    events.push_back ({ devices::NoteEvent::Type::noteOn, at - done, devices::DrumSampler::kitFirstNote + index, 0.8f });
        }
        else if (isInstrument && done == 0)
        {
            for (const auto note : { 36, 48, 52, 55 })
                events.push_back ({ devices::NoteEvent::Type::noteOn, 0, note, 0.8f });
        }

        if (isInstrument && done <= release && done + testBlockSize > release)
            for (const auto note : { 36, 48, 52, 55 })
                events.push_back ({ devices::NoteEvent::Type::noteOff, release - done, note, 0.0f });

        for (int i = 0; i < testBlockSize; ++i)
        {
            const auto t = done + i;
            const auto burst = (t % 6000) < 600 ? hits * random.nextBipolar() : 0.0f;
            const auto tone = 0.25f * (float) std::sin (juce::MathConstants<double>::twoPi * 110.0 * t / testRate);

            for (int channel = 0; channel < 2; ++channel)
                buffer.setSample (channel, i, isInstrument ? 0.0f : burst + tone);
        }

        dry.makeCopyOf (buffer, true);
        float* channels[] = { buffer.getWritePointer (0), buffer.getWritePointer (1) };
        float* dryChannels[] = { dry.getWritePointer (0), dry.getWritePointer (1) };
        devices::ProcessContext block;
        block.channels = channels;
        block.numChannels = 2;
        block.numSamples = testBlockSize;
        block.dry = mixIndex >= 0 ? dryChannels : nullptr;
        block.parameters = values;
        block.events = events;
        processor->process (block);

        for (int channel = 0; channel < 2; ++channel)
        {
            for (int i = 0; i < testBlockSize; ++i)
            {
                dryDelays[(size_t) channel].push (dry.getSample (channel, i));
                const auto sample = mix * buffer.getSample (channel, i) + (1.0f - mix) * dryDelays[(size_t) channel].read (dryLate);
                played.finite = played.finite && std::isfinite (sample);
                played.peak = std::max (played.peak, std::abs (sample));

                if (done + i < (int) testRate)
                    energy += (double) sample * sample;
            }
        }
    }

    played.rms = std::sqrt (energy / (2.0 * testRate));
    return played;
}

// A preset's values: each parameter it names, the others at their defaults.
std::vector<float> readValues (const devices::DeviceInfo& info, const juce::var& device)
{
    std::vector<float> values;

    for (const auto& parameter : info.parameters)
        values.push_back (parameter.defaultValue);

    // A choice by its name, any other value by its number, as Phazite reads a preset.
    if (const auto* set = device[keys::parameters].getDynamicObject())
        for (const auto& [id, value] : set->getProperties())
            if (const auto index = devices::findParameter (info, id.toString().toStdString()); index >= 0)
                values[(size_t) index] =
                    devices::constrain (info.parameters[(size_t) index], phazite::readSavedValue (info.parameters[(size_t) index], value));

    return values;
}

// An instrument playing notes at velocity 100 for a while, then three seconds more: how high it peaks, and its loudest
// momentary loudness (EBU R128, 400 ms), as the engine's meter finds it.
struct Heard
{
    float peak = 0.0f, loudness = -99.0f;
};

Heard playNotes (const devices::DeviceInfo& info, const std::vector<float>& values, const juce::var& sounds,
                 std::initializer_list<int> notes, double seconds)
{
    auto processor = makeLoaded (info, values, sounds);
    phazite::engine::LoudnessMeter meter;
    meter.prepare (testRate, testBlockSize);
    const auto release = (int) (seconds * testRate), numSamples = release + (int) (3.0 * testRate);
    juce::AudioBuffer<float> buffer (2, testBlockSize);
    Heard heard;

    for (int done = 0; done < numSamples; done += testBlockSize)
    {
        std::vector<devices::NoteEvent> events;

        for (const auto note : notes)
        {
            if (done == 0)
                events.push_back ({ devices::NoteEvent::Type::noteOn, 0, note, 0.8f });

            if (done <= release && done + testBlockSize > release)
                events.push_back ({ devices::NoteEvent::Type::noteOff, release - done, note, 0.0f });
        }

        buffer.clear();
        float* channels[] = { buffer.getWritePointer (0), buffer.getWritePointer (1) };
        devices::ProcessContext block;
        block.channels = channels;
        block.numChannels = 2;
        block.numSamples = testBlockSize;
        block.parameters = values;
        block.events = events;
        processor->process (block);
        heard.peak = std::max (heard.peak, buffer.getMagnitude (0, testBlockSize));
        const float* read[] = { buffer.getReadPointer (0), buffer.getReadPointer (1) };
        meter.process (read, 2, testBlockSize);

        if (const auto momentary = meter.getReadings().momentary)
            heard.loudness = std::max (heard.loudness, *momentary);
    }

    return heard;
}
} // namespace

TEST_CASE ("Phazite's presets: each a device's, in its folder, with parameters and tables the device has, in their ranges")
{
    const auto files = getPresetFiles();
    REQUIRE (files.size() > 50);
    std::map<juce::String, int> perDevice;

    for (const auto& file : files)
    {
        CAPTURE (file.getRelativePathFrom (getFactoryPresets()).toStdString());
        const auto preset = phazite::readPreset (file);
        REQUIRE (preset.isObject());
        CHECK (preset[keys::kind].toString() == juce::String (keys::deviceKind));

        const auto device = preset[keys::device];
        const auto* info = findDevice (device[keys::type].toString());
        REQUIRE (info != nullptr);
        CHECK (device[keys::name].toString() == toString (info->name));
        CHECK ((bool) device[keys::instrument] == (info->kind == devices::DeviceKind::instrument));
        ++perDevice[toString (info->name)];

        // In its device's folder, in one of a kind of sound: presets/<device>/<kind>/<name>.
        CHECK (file.getParentDirectory().getParentDirectory().getFileName() == toString (info->name));
        CHECK (file.getParentDirectory().getParentDirectory().getParentDirectory() == getFactoryPresets());

        // Only what the preset format has, and only parameters the device has, in their ranges.
        for (const auto& [key, value] : device.getDynamicObject()->getProperties())
            CHECK ((key == keys::type || key == keys::name || key == keys::instrument || key == keys::parameters || key == keys::sounds));

        const auto* values = device[keys::parameters].getDynamicObject();
        REQUIRE (values != nullptr);

        for (const auto& [id, value] : values->getProperties())
        {
            CAPTURE (id.toString().toStdString());
            const auto index = devices::findParameter (*info, id.toString().toStdString());
            REQUIRE (index >= 0);
            const auto& parameter = info->parameters[(size_t) index];

            // A choice by its name, one of the device's choices; any other value a number.
            if (parameter.unit == devices::Unit::choice)
            {
                CHECK (value.isString());
                CHECK (devices::findChoice (parameter, value.toString().toStdString()).has_value());
                continue;
            }

            CHECK ((value.isDouble() || value.isInt() || value.isInt64()));
            CHECK ((float) value >= parameter.minimum);
            CHECK ((float) value <= parameter.maximum);
            CHECK (devices::constrain (parameter, (float) value) == doctest::Approx ((float) value));
        }

        // And every parameter the device has, so that loading the preset sets the whole device, as a preset the user
        // saves does.
        CHECK (values->getProperties().size() == (int) info->parameters.size());

        // A synth's tables, a drum sampler's pads' sounds and a sampler's sound by their names; no sound files,
        // which aren't in Phazite's repository.
        if (const auto* sounds = device[keys::sounds].getDynamicObject())
        {
            const auto isDrums = toString (info->typeID) == devices::DrumSampler::typeID;
            const auto isSampler = toString (info->typeID) == devices::Sampler::typeID;
            CHECK ((isDrums || isSampler || toString (info->typeID) == devices::Synth::typeID));

            for (const auto& [property, name] : sounds->getProperties())
            {
                if (isDrums)
                {
                    CHECK (property.toString().startsWith ("pad"));
                    CHECK (property.toString().endsWith ("Sound"));
                    CHECK (devices::findFactoryDrum (name.toString().toStdString()) >= 0);
                }
                else if (isSampler)
                {
                    // Its sound by its name, or an instrument by its pack's form: one of Phazite's own, which comes with it, or
                    // one in a pack, which every computer reads from its own packs.
                    if (property == phazite::schema::samplerInstrument)
                    {
                        CHECK (phazite::isPackInstrumentPath (name.toString()));
                        CHECK (needsPack (file) != phazite::isOwnInstrumentPath (name.toString()));
                        CHECK ((needsPack (file) || phazite::readInstrumentPath (name.toString(), {}).existsAsFile()));
                        continue;
                    }

                    CHECK (property == phazite::schema::samplerSample);
                    CHECK (devices::findFactorySample (name.toString().toStdString()) >= 0);
                }
                else
                {
                    CHECK ((property == phazite::schema::getOscillatorWavetable (0)
                            || property == phazite::schema::getOscillatorWavetable (1)));
                    CHECK (devices::findFactoryWavetable (name.toString().toStdString()) >= 0);
                }
            }
        }
    }

    // A good few for each instrument, and some for each effect and for each sampler, whose presets set up the ways to play
    // the sounds that come with Phazite (the user's own sounds aren't in its repository); none for the Tuner, which changes
    // no sound and whose one setting, its Reference, is a number typed in, nor for the Amp, whose sound is the capture and the
    // cabinet its user loads, neither of which comes with Phazite.
    for (const auto* info : phazite::getOwnDevices())
    {
        CAPTURE (std::string (info->name));

        if (toString (info->typeID) == devices::Tuner::typeID || toString (info->typeID) == devices::Amp::typeID)
        {
            CHECK (perDevice[toString (info->name)] == 0);
            continue;
        }

        const auto isSampler =
            toString (info->typeID) == devices::DrumSampler::typeID || toString (info->typeID) == devices::Sampler::typeID;
        CHECK (perDevice[toString (info->name)] >= (info->kind == devices::DeviceKind::instrument && ! isSampler ? 12 : 3));
    }
}

TEST_CASE ("Phazite's presets play: sound comes out, only numbers, and never far over full scale")
{
    for (const auto& file : getPresetFiles())
    {
        if (needsPack (file))
            continue;

        CAPTURE (file.getRelativePathFrom (getFactoryPresets()).toStdString());
        const auto device = phazite::readPreset (file)[keys::device];
        const auto* info = findDevice (device[keys::type].toString());
        REQUIRE (info != nullptr);

        const auto values = readValues (*info, device);
        const auto played = play (*info, values, device[keys::sounds]);
        CHECK (played.finite);
        CHECK (played.peak < 2.0f); // 6 dB over full scale at most, for a chord at velocity 100 or a loud beat

        // Sound, unless it is a vocoder waiting for a track to carry it (its sidechain, which this doesn't play).
        const auto waitsForTrack = toString (info->typeID) == devices::Vocoder::typeID
                                   && juce::roundToInt (values[(size_t) devices::findParameter (*info, "carrier")]) == 3;

        if (! waitsForTrack)
            CHECK (played.rms > std::pow (10.0, -60.0 / 20.0));
    }
}

TEST_CASE ("Phazite's instrument presets are leveled alike, and none clips a note or a chord")
{
    // Each one's note at velocity 100, at its kind's pitch (a bass and a drum low, a pad in the middle, a sampler's sound at its
    // root or on its first slice, one of Phazite's own instruments where it was measured), and, for one that plays chords
    // (polyphonic, and not a bass, a drum or an effect), the chord the test above plays: none of them peaks above -1 dBFS, as
    // factory libraries keep their presets (docs/presets.md); and each note's loudness is within 12 LU of its device's presets'
    // median, so that switching presets doesn't jump far in level.
    std::map<juce::String, std::vector<std::pair<juce::String, float>>> loudness; // each device's presets, by their names

    for (const auto& file : getPresetFiles())
    {
        if (needsPack (file))
            continue;

        const auto device = phazite::readPreset (file)[keys::device];
        const auto* info = findDevice (device[keys::type].toString());
        REQUIRE (info != nullptr);

        if (info->kind != devices::DeviceKind::instrument || toString (info->typeID) == devices::DrumSampler::typeID)
            continue;

        const auto name = file.getRelativePathFrom (getFactoryPresets());
        CAPTURE (name.toStdString());
        const auto values = readValues (*info, device);
        const auto value = [&] (std::string_view id) { return values[(size_t) devices::findParameter (*info, id)]; };
        const auto kind = file.getParentDirectory().getFileName();
        const auto isSampler = toString (info->typeID) == devices::Sampler::typeID;

        auto note = kind == "Bass" || kind == "Percussion" ? 36 : (kind == "Pad" || kind == "Strings" ? 48 : 60);

        if (const auto mode = isSampler ? juce::roundToInt (value ("mode")) : -1;
            isSampler && mode != (int) devices::Sampler::Mode::instrument)
            note = mode == (int) devices::Sampler::Mode::slice ? devices::Sampler::firstSliceNote : juce::roundToInt (value ("root"));

        // Phazite's own instruments in the range they were measured in, as they are played.
        const auto instrument = device[keys::sounds][phazite::schema::samplerInstrument].toString();
        note += phazite::test::getOctavesToRange (instrument, note);
        const auto heard = playNotes (*info, values, device[keys::sounds], { note }, 2.0);
        CHECK (heard.peak <= juce::Decibels::decibelsToGain (-1.0f));
        loudness[toString (info->name)].push_back ({ name, heard.loudness });

        const auto playsChords = juce::roundToInt (value ("voiceMode")) != 1 && kind != "Bass" && kind != "Percussion" && kind != "FX";

        if (const auto up = phazite::test::getOctavesToRange (instrument, 36); playsChords)
            CHECK (playNotes (*info, values, device[keys::sounds], { 36 + up, 48 + up, 52 + up, 55 + up }, 0.5).peak
                   <= juce::Decibels::decibelsToGain (-1.0f));
    }

    for (auto& [device, presets] : loudness)
    {
        auto sorted = presets;
        std::sort (sorted.begin(), sorted.end(), [] (const auto& a, const auto& b) { return a.second < b.second; });
        const auto median = sorted[sorted.size() / 2].second;

        for (const auto& [name, each] : presets)
        {
            // Chord Stab, whose render tests/SynthTests.cpp holds bit for bit, sits 4.4 LU under the plucks' quietest aim
            // (docs/presets.md, "What is left"): each new bass or lead, which moves the median up, leaves it a little further behind.
            const auto furthest = name.endsWith ("Chord Stab.phazitepreset") ? 13.0f : 12.0f;
            CAPTURE (name.toStdString());
            CAPTURE (median);
            CHECK (std::abs (each - median) <= furthest);
        }
    }
}

TEST_CASE ("Phazite's drum kits each play sounds of their own on every pad, named after the kit, none of them another kit's")
{
    const auto names = devices::getFactoryDrumIDs(); // the names presets keep them by
    std::map<juce::String, juce::String> kitOf;      // each sound, and the kit that plays it
    auto kits = 0;

    for (const auto& file : getPresetFiles())
    {
        const auto device = phazite::readPreset (file)[keys::device];

        if (device[keys::type].toString() != devices::DrumSampler::typeID)
            continue;

        const auto kit = file.getFileNameWithoutExtension();
        CAPTURE (kit.toStdString());
        ++kits;

        for (int pad = devices::DrumSampler::kitFirstNote; pad < devices::DrumSampler::kitFirstNote + devices::DrumSampler::kitPads; ++pad)
        {
            const auto name = device[keys::sounds][phazite::schema::getPadSound (pad)].toString();
            CAPTURE (name.toStdString());
            CHECK (devices::findFactoryDrum (name.toStdString()) >= devices::DrumSampler::kitPads); // a kit's, not the default's
            CHECK (kit.contains (name.upToFirstOccurrenceOf (" ", false, false)));                  // "808 Kick" in "808 Kit"
            CHECK (kitOf.count (name) == 0);
            kitOf[name] = kit;
        }
    }

    // A kit for every sound past the default kit's.
    CHECK (kits == (int) names.size() / devices::DrumSampler::kitPads - 1);

    for (size_t i = devices::DrumSampler::kitPads; i < names.size(); ++i)
        CHECK (kitOf.count (toString (names[i])) == 1);
}

TEST_CASE ("The Dark Synthwave Kit is balanced as a kit: its kick the loudest at about -16 LUFS, and no pad peaking above -1 dBFS")
{
    // Each pad hit alone at velocity 100, as the preset report measures them (docs/presets.md, "Leveling"): the snares and the
    // clap 3 to 5 LU under the kick, the toms and the perc 5 to 8, the hats and the cymbals 8 to 11.
    const auto file = getFactoryPresets().getChildFile ("Drum Sampler/Kits/Dark Synthwave Kit" + juce::String (phazite::presetExtension));
    REQUIRE (file.existsAsFile());
    const auto device = phazite::readPreset (file)[keys::device];
    const auto* info = findDevice (device[keys::type].toString());
    REQUIRE (info != nullptr);
    const auto values = readValues (*info, device);
    const auto kick = playNotes (*info, values, device[keys::sounds], { 36 }, 0.1);
    CHECK (kick.loudness == doctest::Approx (-16.0f).epsilon (0.05));
    CHECK (kick.peak <= juce::Decibels::decibelsToGain (-1.0f));

    struct Group
    {
        std::vector<int> pads;
        float nearest, furthest; // under the kick, in LU
    };

    for (const auto& group : { Group { { 38, 39, 40 }, 3.0f, 5.0f }, Group { { 37, 41, 43, 45, 47, 48, 50 }, 5.0f, 8.0f },
                               Group { { 42, 44, 46, 49, 51 }, 8.0f, 11.0f } })
    {
        for (const auto pad : group.pads)
        {
            CAPTURE (pad);
            const auto heard = playNotes (*info, values, device[keys::sounds], { pad }, 0.1);
            CHECK (heard.peak <= juce::Decibels::decibelsToGain (-1.0f));
            CHECK (kick.loudness - heard.loudness >= group.nearest - 0.5f);
            CHECK (kick.loudness - heard.loudness <= group.furthest + 0.5f);
        }
    }

    // The closed and the pedal hat choke the open one.
    for (const auto pad : { 42, 44, 46 })
        CHECK (values[(size_t) devices::DrumSampler::getParameterIndex (pad, devices::DrumSampler::choke)] == doctest::Approx (1.0f));
}

TEST_CASE ("A drum kit's sounds that come whole with a song made like another play at once, as the song holds them")
{
    // Known bug 145's review: a node kept from plan to plan loaded its sounds only as it was made; a session loads a sound
    // set by hand at once, but sounds that come whole (a version's song applied, as a branch switch or a merge makes it, an
    // undo that brings their element back) changed no property, and played the kit before until the device was made anew.
    phazite::test::TestSong song;
    const auto drums = song.setInstrument (song.firstTrack, devices::DrumSampler::typeID);
    const auto device = phazite::getDeviceHandle (song.context, drums);
    auto& s = *phazite::findSong (song.context);
    const auto kitsFolder = getFactoryPresets().getChildFile ("Drum Sampler").getChildFile ("Kits");
    const auto playedKick = [&song, &device]
    {
        phazite::getSession (song.context)->update();
        auto* sampler = phazite::findProcessor<devices::DrumSampler> (device);
        REQUIRE (sampler != nullptr);
        return sampler->getPadSound (36);
    };

    const auto plain = phazite::test::copyWholeSong (s);
    REQUIRE (phazite::loadPresetInto (song.context, drums, kitsFolder.getChildFile ("808 Kit.phazitepreset")));
    const auto with808 = phazite::test::copyWholeSong (s);
    const auto kick808 = devices::getFactoryDrum (devices::findFactoryDrum ("808 Kick")); // held: the factory keeps none
    const auto kick = devices::getFactoryDrum (devices::findFactoryDrum ("Kick"));
    CHECK (playedKick() == kick808.get());

    phazite::makeSongLike (s, plain);
    CHECK (playedKick() == kick.get());
    phazite::makeSongLike (s, with808);
    CHECK (playedKick() == kick808.get());
}

TEST_CASE ("A kit's preset puts its sounds on a drum sampler's pads, which the song keeps, under any file put on a pad")
{
    phazite::test::TestSong song;
    const auto drums = song.setInstrument (song.firstTrack, devices::DrumSampler::typeID);
    const auto device = phazite::getDeviceHandle (song.context, drums);
    const auto kitsFolder = getFactoryPresets().getChildFile ("Drum Sampler").getChildFile ("Kits");
    CHECK (device.getPadName (36) == juce::String ("Kick"));

    // Which factory sound each pad plays, and the kit most of them come from, which its editor names over its pads: the
    // default kit's, the first.
    CHECK (device.getPadFactorySound (36) == devices::findFactoryDrum ("Kick"));
    CHECK (device.getPadFactorySound (60) == -1);
    CHECK (device.getPadKit() == 0);

    // The 808's on every pad, and in the sampler the engine plays once it has the song again.
    REQUIRE (phazite::loadPresetInto (song.context, drums, kitsFolder.getChildFile ("808 Kit.phazitepreset")));
    CHECK (device.getPadName (36) == juce::String ("808 Kick"));
    CHECK (device.getPadName (51) == juce::String ("808 Cowbell"));
    CHECK (device.getPadFactorySound (36) == devices::findFactoryDrum ("808 Kick"));
    CHECK (phazite::toString (devices::getFactoryKitNames()[(size_t) device.getPadKit()]) == juce::String ("808 Kit"));
    phazite::getSession (song.context)->update();
    auto* sampler = phazite::findProcessor<devices::DrumSampler> (device);
    REQUIRE (sampler != nullptr);
    CHECK (sampler->getPadSound (36) == devices::getFactoryDrum (devices::findFactoryDrum ("808 Kick")).get());

    // The song keeps them by their names, and a project's file is the song.
    const auto sounds = phazite::test::copyDevice (*phazite::findSong (song.context), drums).getChildWithName (phazite::schema::SOUNDS);
    CHECK (sounds[phazite::schema::getPadSound (36)].toString() == juce::String ("808 Kick"));

    // A file put on a pad plays instead, until Reset brings the kit's sound back.
    REQUIRE (device.setPadSound (36, phazite::test::writeSound (song.getSoundsFolder().getChildFile ("Boom.wav"), 0.2)));
    phazite::test::waitForAudioWork(); // its sound copied into the project in the background (known bug 123)
    CHECK (device.getPadName (36) == juce::String ("Boom"));
    CHECK (device.getPadFactorySound (36) == -1); // a file, no factory sound
    CHECK (phazite::toString (devices::getFactoryKitNames()[(size_t) device.getPadKit()]) == juce::String ("808 Kit"));
    device.clearPadSound (36);
    CHECK (device.getPadName (36) == juce::String ("808 Kick"));

    // Another kit in its place (its Undo and Redo checked, and the plans compiled from what it changed: UndoCheck.h), and
    // Undo step by step back to the default kit, which the sampler the engine plays plays again.
    phazite::test::UndoCheck undo (song.context);
    undo.check ("the 909 kit loaded",
                [&] { REQUIRE (phazite::loadPresetInto (song.context, drums, kitsFolder.getChildFile ("909 Kit.phazitepreset"))); });
    CHECK (device.getPadName (42) == juce::String ("909 Closed Hat"));

    for (const auto* expected : { "808 Kick", "Boom", "808 Kick", "Kick" })
    {
        song.run ("edit.undo");
        CHECK (device.getPadName (36) == juce::String (expected));
    }

    phazite::getSession (song.context)->update();
    sampler = phazite::findProcessor<devices::DrumSampler> (device);
    REQUIRE (sampler != nullptr);
    CHECK (sampler->getPadSound (36) == devices::getFactoryDrum (devices::findFactoryDrum ("Kick")).get());
}

#if JUCE_WINDOWS
TEST_CASE ("A preset's instrument in a pack keeps its pack's form where the packs' folder is on a network path")
{
    // Known bug 277: read as a full path in the packs' folder, on a share it named one no song takes, and the preset loaded
    // without its instrument. "\\?\" and a local folder is a network path by its spelling that needs no share.
    const auto song = phazite::createSong();
    const auto track = phazite::getTrackIDs (*song)[0];
    const phazite::test::TemporaryFolder packs;
    const phazite::test::PacksFolderForTests packsFolder (juce::File ("\\\\?\\" + packs.folder.getFullPathName()));

    const auto file = getFactoryPresets().getChildFile ("Sampler").getChildFile ("Keys").getChildFile ("Grand Piano.phazitepreset");
    REQUIRE (file.existsAsFile());
    const auto device = phazite::addDeviceFromPreset (*song, {}, track, phazite::readPreset (file), nullptr);
    REQUIRE (device.isValid());
    CHECK (phazite::makeDevicePreset (*song, device)[keys::device][keys::sounds][phazite::schema::samplerInstrument].toString()
           == juce::String ("pack:Phazite Grand Piano/Grand Piano.sfz"));
}
#endif

TEST_SUITE ("golden")
{
    // Each preset file as Save Preset writes it for a device loaded from it: every parameter, in the device's order, with
    // its tables. A preset written by hand, or by an earlier Phazite, shows each line that differs. Rewritten with
    // PHAZITE_UPDATE_GOLDEN=1, as the golden files are (GoldenFiles.h); then read git diff resources/presets in full.
    TEST_CASE ("Golden presets: Phazite's presets are written as Save Preset writes them")
    {
        const auto song = phazite::createSong();
        const auto track = phazite::getTrackIDs (*song)[0];
        const auto update = phazite::test::isUpdatingGoldenFiles();

        // A packs' folder of the test's own, without the pack: a preset naming an instrument in a pack (the Grand Piano) loads
        // naming it by the pack's form, which it saves again as it is.
        const phazite::test::TemporaryFolder packs;
        const phazite::test::PacksFolderForTests packsFolder (packs.folder);

        for (const auto& file : getPresetFiles())
        {
            CAPTURE (file.getRelativePathFrom (getFactoryPresets()).toStdString());
            const auto device = phazite::addDeviceFromPreset (*song, {}, track, phazite::readPreset (file), nullptr);
            REQUIRE (device.isValid());

            const auto saved = phazite::makeDevicePreset (*song, device);
            const auto expected = file.loadFileAsString().replace ("\r\n", "\n");
            const auto actual = juce::JSON::toString (saved, false) + "\n";
            const auto differences = phazite::test::compareLines (expected, actual, 10);

            if (update && ! differences.isEmpty())
                REQUIRE (phazite::writePreset (saved, file));
            else
                CHECK_MESSAGE (differences.isEmpty(), differences.joinIntoString ("\n").toStdString());

            phazite::removeDevice (*song, device);
        }
    }
}
