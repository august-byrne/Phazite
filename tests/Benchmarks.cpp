// SPDX-License-Identifier: AGPL-3.0-or-later
// Benchmarks (docs/performance.md): what each device costs and how soon it sounds, where the instruments' time goes by
// step (sampled, SamplingProfile.h), how soon a live note sounds through Phazite's engine, what a project costs stopped
// and playing (and a song of 100 tracks at 128 and 512 samples), how long saving, opening and the UI's work take, what
// scrolling and zooming a big song cost, and the mixer's and the playlist's work on a song of 200 tracks.
// ctest and CI skip them; run them from an optimised build (windows-profile or windows-release) with
//   phazite_tests.exe --test-suite=benchmark --no-skip
// and record the numbers in docs/performance.md. Times depend on the machine: compare runs on the same one. What can be
// compared across machines is gated elsewhere: counts in PerformanceGateTests.cpp (ctest), ratios in BenchmarkGates.cpp.
#include "AppScreen.h"
#include "BenchmarkSong.h"
#include "EditorScreens.h"
#include "EnginePlayback.h"
#include "GoldenFiles.h"
#include "HostedDevice.h"
#include "LookFrames.h"
#include "MergeAlike.h"
#include "PerformanceCounts.h"
#include "ProcessMemory.h"
#include "ReferenceDiff.h"
#include "ReferenceMerge.h"
#include "SamplingProfile.h"
#include "SandboxedPlugins.h"
#include "TestCaptures.h"
#include "TestClips.h"
#include "TestDeviceValues.h"
#include "TestDevices.h"
#include "TestEngine.h"
#include "TestHelpers.h"
#include "TestInstruments.h"
#include "TestSong.h"
#include "TestSongTrees.h"
#include "TreeForm.h"
#include "devices/age/Age.h"
#include "devices/amp/Amp.h"
#include "devices/amp/Capture.h"
#include "devices/core/Spectrum.h"
#include "devices/delay/Delay.h"
#include "devices/drums/DrumSampler.h"
#include "devices/dsp/StagedConvolution.h"
#include "devices/dynamics/Compressor.h"
#include "devices/dynamics/Limiter.h"
#include "devices/dynamics/Multiband.h"
#include "devices/eq/Equalizer.h"
#include "devices/filter/FilterEffect.h"
#include "devices/fm/FmSynth.h"
#include "devices/motion/Motion.h"
#include "devices/reverb/ImpulseResponse.h"
#include "devices/reverb/Reverb.h"
#include "devices/sampler/Sampler.h"
#include "devices/saturation/Saturator.h"
#include "devices/stereo/Stereo.h"
#include "devices/stretch/Stretch.h"
#include "devices/synth/Synth.h"
#include "devices/time/Time.h"
#include "devices/tuner/PitchDetector.h"
#include "devices/tuner/Tuner.h"
#include "devices/vocoder/Vocoder.h"
#include "engine/audio/AudioRegion.h"
#include "engine/audio/FileReader.h"
#include "engine/audio/RecordingFile.h"
#include "engine/audio/Resampler.h"
#include "engine/nodes/DeviceRunner.h"
#include "engine/nodes/Strip.h"
#include "host/ThreadCpu.h"
#include "model/arrangement/PlaylistModel.h"
#include "model/arrangement/internal/Clips.h"
#include "model/arrangement/internal/Tracks.h"
#include "model/automation/AutomationModel.h"
#include "model/base/internal/Devices.h"
#include "model/base/internal/ElementView.h"
#include "model/base/internal/Schema.h"
#include "model/base/internal/SongState.h"
#include "model/base/internal/SongText.h"
#include "model/base/internal/SongValues.h"
#include "model/base/internal/XmlReader.h"
#include "model/commands/internal/Undo.h"
#include "model/devices/ParameterHandle.h"
#include "model/devices/internal/AmpSound.h"
#include "model/devices/internal/ParameterHandle.h"
#include "model/devices/internal/ReverbSound.h"
#include "model/devices/internal/SamplerSound.h"
#include "model/mixer/MixerModel.h"
#include "model/mixer/internal/Mixer.h"
#include "model/notes/NotesModel.h"
#include "model/notes/internal/Notes.h"
#include "model/project/ProjectContext.h"
#include "model/project/internal/Project.h"
#include "model/project/internal/ProjectContext.h"
#include "model/project/internal/SongLoader.h"
#include "model/transport/internal/LiveTrack.h"
#include "model/transport/internal/Loop.h"
#include "model/transport/internal/Playhead.h"
#include "model/versions/VersionsModel.h"
#include "model/versions/internal/SongDiff.h"
#include "model/versions/internal/SongMerge.h"
#include "model/versions/internal/SongPieces.h"
#include "model/versions/internal/VersionHistory.h"
#include "model/versions/internal/VersionStore.h"
#include "player/engine/internal/AudioIO.h"
#include "player/engine/internal/EngineContext.h"
#include "player/engine/internal/LiveInput.h"
#include "player/engine/internal/PreviewLoop.h"
#include "player/playback/internal/PlaybackHost.h"
#include "player/playback/internal/PlaybackSession.h"
#include "player/playback/internal/SongPlayer.h"
#include "player/project/Export.h"
#include "player/project/internal/Export.h"
#include "player/transport/internal/Playback.h"
#include "services/Library.h"
#include "ui/components/Controls.h"
#include "ui/components/DisplayTicker.h"
#include "ui/devices/EqEditor.h"
#include "ui/devices/ReverbEditor.h"
#include "ui/devices/SamplerEditor.h"
#include "ui/mixer/ChannelStrip.h"
#include "ui/mixer/MixerView.h"
#include "ui/pianoroll/PianoRoll.h"
#include "ui/playlist/ClipComponent.h"
#include "ui/playlist/ClipWaveform.h"
#include "ui/playlist/Playlist.h"
#include "ui/playlist/TrackHeader.h"
#include "ui/theme/LookAndFeel.h"
#include "ui/theme/Materials.h"
#include "ui/theme/Popups.h"

#include <juce_audio_formats/juce_audio_formats.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <functional>
#include <limits>
#include <map>
#include <memory>
#include <numeric>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

namespace
{
namespace dev = phazite::devices;
using phazite::test::HostedDevice;

constexpr double benchRate = HostedDevice::sampleRate;
constexpr int benchBlock = HostedDevice::blockSize;

double millisecondsOf (const std::function<void()>& f)
{
    const auto start = std::chrono::steady_clock::now();
    f();
    return std::chrono::duration<double, std::milli> (std::chrono::steady_clock::now() - start).count();
}

// One of Phazite's devices at the end of a channel's devices (an instrument in place of a track's instrument); its ID.
phazite::DeviceID addDevice (phazite::Song& song, phazite::TrackID channel, const char* typeID)
{
    const auto id = phazite::test::addOwnDevice (song, channel, typeID);
    REQUIRE (id.isValid());
    return id;
}

//==============================================================================
// One device, as a benchmark plays it.
struct DeviceCase
{
    // Every member has a default, so that the cases can leave any of them out (GCC's -Wmissing-field-initializers).
    juce::String name {};
    std::function<std::unique_ptr<dev::Processor>()> make {};
    const dev::DeviceInfo* info = nullptr;
    int notes = 0;                                    // for an instrument: held from the start; drums hit again every 12 blocks
    std::function<void (std::vector<float>&)> set {}; // changes to the defaults
    bool silentInput = false;                         // for an effect: silence instead of noise
    bool playing = false;                             // whether the song plays (Age's noise only plays then)
};

template <typename Device>
std::function<std::unique_ptr<dev::Processor>()> maker()
{
    return [] { return std::make_unique<Device>(); };
}

std::vector<float> defaultsOf (const dev::DeviceInfo& info)
{
    std::vector<float> values;

    for (const auto& parameter : info.parameters)
        values.push_back (parameter.defaultValue);

    return values;
}

bool isInstrument (const DeviceCase& c)
{
    return c.info->kind == dev::DeviceKind::instrument;
}

bool isDrums (const DeviceCase& c)
{
    return c.info == &dev::DrumSampler::info;
}

// process()'s time over 20 s of stereo audio, as a percentage of the audio's length (100 % = one core can't keep up).
double percentOfCore (const DeviceCase& c)
{
    auto processor = c.make();
    auto values = defaultsOf (*c.info);

    if (c.set)
        c.set (values);

    // Its values first, as the model gives them to a device it makes: the EQ's Phase decides its latency and kernels.
    processor->takeValuesBeforePrepare (values);
    processor->prepare (benchRate, benchBlock);
    juce::AudioBuffer<float> buffer (2, benchBlock), noise (2, benchBlock);
    juce::Random random (7);

    for (int channel = 0; channel < 2; ++channel)
        for (int i = 0; i < benchBlock; ++i)
            noise.setSample (channel, i, (random.nextFloat() * 2.0f - 1.0f) * 0.25f);

    std::vector<dev::NoteEvent> notes;

    for (int n = 0; n < c.notes; ++n)
        notes.push_back ({ dev::NoteEvent::Type::noteOn, 0, isDrums (c) ? 36 + n : 48 + n * 3, 0.8f });

    const int numBlocks = juce::roundToInt (20.0 * benchRate / benchBlock);
    const int warmUp = 20;
    std::chrono::steady_clock::time_point start;

    for (int b = 0; b < warmUp + numBlocks; ++b)
    {
        if (b == warmUp)
            start = std::chrono::steady_clock::now();

        if (isInstrument (c) || c.silentInput)
            buffer.clear();
        else
            for (int channel = 0; channel < 2; ++channel)
                buffer.copyFrom (channel, 0, noise, channel, 0, benchBlock);

        const bool hit = isInstrument (c) && (b == 0 || (isDrums (c) && b % 12 == 0));
        const dev::ProcessContext context { .channels = buffer.getArrayOfWritePointers(),
                                            .numChannels = 2,
                                            .numSamples = benchBlock,
                                            .events = hit ? std::span<const dev::NoteEvent> (notes) : std::span<const dev::NoteEvent>(),
                                            .parameters = values,
                                            .beat = b * benchBlock * 2.0 / benchRate,
                                            .bars = b * benchBlock * 2.0 / benchRate / 4.0, // in 4/4
                                            .songSample = (std::int64_t) b * benchBlock,
                                            .isPlaying = c.playing };
        processor->process (context);
    }

    const auto seconds = std::chrono::duration<double> (std::chrono::steady_clock::now() - start).count();
    return 100.0 * seconds / (numBlocks * benchBlock / benchRate);
}

// How long an instrument's note takes to be heard: the first sample above -60 dBFS, and above -30 dBFS, in ms.
std::pair<double, double> timeToSound (const DeviceCase& c)
{
    auto processor = c.make();
    processor->prepare (benchRate, benchBlock);
    const auto values = defaultsOf (*c.info);
    juce::AudioBuffer<float> buffer (2, benchBlock);
    const dev::NoteEvent note { dev::NoteEvent::Type::noteOn, 0, isDrums (c) ? 36 : 60, 0.8f };
    double quiet = -1.0, loud = -1.0;

    for (int b = 0; b < 20 && loud < 0.0; ++b)
    {
        buffer.clear();
        const dev::ProcessContext context { .channels = buffer.getArrayOfWritePointers(),
                                            .numChannels = 2,
                                            .numSamples = benchBlock,
                                            .events =
                                                b == 0 ? std::span<const dev::NoteEvent> (&note, 1) : std::span<const dev::NoteEvent>(),
                                            .parameters = values };
        processor->process (context);

        for (int i = 0; i < benchBlock && loud < 0.0; ++i)
        {
            const auto level = std::max (std::abs (buffer.getSample (0, i)), std::abs (buffer.getSample (1, i)));
            const auto ms = (b * benchBlock + i) * 1000.0 / benchRate;

            if (quiet < 0.0 && level > 0.001f)
                quiet = ms;

            if (level > 0.0316f)
                loud = ms;
        }
    }

    return { quiet, loud };
}

//==============================================================================

juce::String milliseconds (double ms, int decimals = 2)
{
    return juce::String (ms, decimals) + " ms";
}

// Paints part of a component into a software image, as the screen would: the app draws with Direct2D, which fills pixels
// differently but walks the same notes and clips. (createComponentSnapshot() makes a Direct2D image on Windows, which costs
// ~170 ms by itself.) Returns the time it took.
double paintTime (juce::Component& c, juce::Rectangle<int> area)
{
    juce::Image image (juce::Image::ARGB, juce::jmax (1, area.getWidth()), juce::jmax (1, area.getHeight()), true,
                       juce::SoftwareImageType());
    juce::Graphics g (image);
    g.setOrigin (-area.getPosition());
    g.reduceClipRegion (area);
    return millisecondsOf ([&] { c.paintEntireComponent (g, false); });
}
} // namespace

//==============================================================================
TEST_CASE ("Benchmark: each device's CPU, latency and time to sound" * doctest::test_suite ("benchmark") * doctest::skip())
{
    const auto maxOf = [] (const dev::DeviceInfo& info, int index) { return info.parameters[(size_t) index].maximum; };

    const std::vector<DeviceCase> cases {
        { "Synth, 1 note", maker<dev::Synth>(), &dev::Synth::info, 1 },
        { "Synth, 8 notes", maker<dev::Synth>(), &dev::Synth::info, 8 },
        { "Synth, 8 notes, full unison", maker<dev::Synth>(), &dev::Synth::info, 8,
          [&] (std::vector<float>& v) { v[dev::Synth::unisonVoices] = maxOf (dev::Synth::info, dev::Synth::unisonVoices); } },
        { "Synth, 8 notes, full unison, stacked and drifting", maker<dev::Synth>(), &dev::Synth::info, 8,
          [&] (std::vector<float>& v)
          {
              v[dev::Synth::unisonVoices] = maxOf (dev::Synth::info, dev::Synth::unisonVoices);
              v[dev::Synth::unisonStack] = (float) dev::Synth::Stack::twoOctaves;
              v[dev::Synth::unisonDrift] = 25.0f;
          } },
        { "Synth, idle", maker<dev::Synth>(), &dev::Synth::info, 0 },
        { "Synth, 1 note, 2x", maker<dev::Synth>(), &dev::Synth::info, 1, [] (std::vector<float>& v) { v[dev::Synth::quality] = 1.0f; } },
        { "Synth, 1 note, 4x", maker<dev::Synth>(), &dev::Synth::info, 1, [] (std::vector<float>& v) { v[dev::Synth::quality] = 2.0f; } },
        { "Synth, 1 note, Driven", maker<dev::Synth>(), &dev::Synth::info, 1,
          [] (std::vector<float>& v) { v[dev::Synth::filterCharacter] = 1.0f; } },
        { "Synth, 1 note, Driven, 2x", maker<dev::Synth>(), &dev::Synth::info, 1,
          [] (std::vector<float>& v)
          {
              v[dev::Synth::filterCharacter] = 1.0f;
              v[dev::Synth::quality] = 1.0f;
          } },
        { "Synth, 1 note, Driven, 4x", maker<dev::Synth>(), &dev::Synth::info, 1,
          [] (std::vector<float>& v)
          {
              v[dev::Synth::filterCharacter] = 1.0f;
              v[dev::Synth::quality] = 2.0f;
          } },
        { "Synth, 16 notes", maker<dev::Synth>(), &dev::Synth::info, 16 },
        { "Synth, 16 notes, Driven", maker<dev::Synth>(), &dev::Synth::info, 16,
          [] (std::vector<float>& v) { v[dev::Synth::filterCharacter] = 1.0f; } },
        { "Synth, 16 notes, 2x", maker<dev::Synth>(), &dev::Synth::info, 16,
          [] (std::vector<float>& v) { v[dev::Synth::quality] = 1.0f; } },
        { "Synth, 16 notes, 4x", maker<dev::Synth>(), &dev::Synth::info, 16,
          [] (std::vector<float>& v) { v[dev::Synth::quality] = 2.0f; } },
        { "Drum Sampler, 4 pads every 16th", maker<dev::DrumSampler>(), &dev::DrumSampler::info, 4 },
        { "Drum Sampler, idle", maker<dev::DrumSampler>(), &dev::DrumSampler::info, 0 },
        { "Sampler, 1 note, looping", maker<dev::Sampler>(), &dev::Sampler::info, 1,
          [] (std::vector<float>& v) { v[dev::Sampler::loopOn] = 1.0f; } },
        { "Sampler, 8 notes, looping", maker<dev::Sampler>(), &dev::Sampler::info, 8,
          [] (std::vector<float>& v) { v[dev::Sampler::loopOn] = 1.0f; } },
        { "Sampler, 16 notes, looping, filtered", maker<dev::Sampler>(), &dev::Sampler::info, 16,
          [] (std::vector<float>& v)
          {
              v[dev::Sampler::loopOn] = 1.0f;
              v[dev::Sampler::filterOn] = 1.0f;
          } },
        { "Sampler, idle", maker<dev::Sampler>(), &dev::Sampler::info, 0 },
        { "FM, 1 note, held", maker<dev::FmSynth>(), &dev::FmSynth::info, 1,
          [] (std::vector<float>& v)
          {
              for (int op = 0; op < dev::FmSynth::numOperators; ++op)
                  v[(size_t) dev::FmSynth::getParameterIndex (op, dev::FmSynth::sustain)] = 1.0f;
          } },
        { "FM, 8 notes, held", maker<dev::FmSynth>(), &dev::FmSynth::info, 8,
          [] (std::vector<float>& v)
          {
              for (int op = 0; op < dev::FmSynth::numOperators; ++op)
                  v[(size_t) dev::FmSynth::getParameterIndex (op, dev::FmSynth::sustain)] = 1.0f;
          } },
        { "FM, 8 notes, held, spread", maker<dev::FmSynth>(), &dev::FmSynth::info, 8,
          [] (std::vector<float>& v)
          {
              for (int op = 0; op < dev::FmSynth::numOperators; ++op)
                  v[(size_t) dev::FmSynth::getParameterIndex (op, dev::FmSynth::sustain)] = 1.0f;

              v[dev::FmSynth::spread] = 12.0f;
          } },
        { "FM, 16 notes, held, filtered", maker<dev::FmSynth>(), &dev::FmSynth::info, 16,
          [] (std::vector<float>& v)
          {
              for (int op = 0; op < dev::FmSynth::numOperators; ++op)
                  v[(size_t) dev::FmSynth::getParameterIndex (op, dev::FmSynth::sustain)] = 1.0f;

              v[dev::FmSynth::filterOn] = 1.0f;
          } },
        { "FM, idle", maker<dev::FmSynth>(), &dev::FmSynth::info, 0 },
        { "EQ", maker<dev::Equalizer>(), &dev::Equalizer::info },
        { "EQ, linear phase, eight bands on", maker<dev::Equalizer>(), &dev::Equalizer::info, 0,
          [] (std::vector<float>& v)
          {
              v[dev::Equalizer::phaseParameter] = (float) dev::Equalizer::Phase::linear;

              for (int band = 0; band < dev::Equalizer::numBands; ++band)
              {
                  v[(size_t) dev::Equalizer::getParameterIndex (band, dev::Equalizer::on)] = 1.0f;
                  v[(size_t) dev::Equalizer::getParameterIndex (band, dev::Equalizer::gain)] = band % 2 == 0 ? 2.0f : -2.0f;
              }
          } },
        { "Filter", maker<dev::FilterEffect>(), &dev::FilterEffect::info },
        { "Compressor", maker<dev::Compressor>(), &dev::Compressor::info },
        { "Multiband", maker<dev::Multiband>(), &dev::Multiband::info },
        { "Multiband, every band saturating", maker<dev::Multiband>(), &dev::Multiband::info, 0,
          [] (std::vector<float>& v)
          {
              for (int band = 0; band < dev::Multiband::numBands; ++band)
                  v[(size_t) dev::Multiband::getBandParameter (band, dev::Multiband::saturation)] = band % 2 == 0 ? 0.5f : -0.5f;
          } },
        { "Limiter", maker<dev::Limiter>(), &dev::Limiter::info },
        { "Saturator", maker<dev::Saturator>(), &dev::Saturator::info },
        { "Saturator, its Band from 1 to 8 kHz, Tube with Colour", maker<dev::Saturator>(), &dev::Saturator::info, 0,
          [] (std::vector<float>& v)
          {
              v[dev::Saturator::band] = 1.0f;
              v[dev::Saturator::bandLow] = 1000.0f;
              v[dev::Saturator::bandHigh] = 8000.0f;
              v[dev::Saturator::shape] = (float) dev::Saturator::Shape::tube;
              v[dev::Saturator::colour] = 0.5f;
          } },
        { "Amp, nothing loaded", maker<dev::Amp>(), &dev::Amp::info },
        { "Amp, nothing loaded, its gate and its tone on", maker<dev::Amp>(), &dev::Amp::info, 0,
          [] (std::vector<float>& v)
          {
              v[dev::Amp::gate] = 1.0f;
              v[dev::Amp::bass] = 3.0f;
              v[dev::Amp::middle] = -3.0f;
              v[dev::Amp::treble] = 3.0f;
          } },
        { "Age", maker<dev::Age>(), &dev::Age::info },
        { "Age, playing, everything on", maker<dev::Age>(), &dev::Age::info, 0,
          [] (std::vector<float>& v)
          {
              v[dev::Age::wow] = 20.0f;
              v[dev::Age::flutter] = 8.0f;
              v[dev::Age::distortion] = 0.8f;
              v[dev::Age::crackle] = -18.0f;
              v[dev::Age::density] = 300.0f;
          },
          false, true },
        { "Age, a tape, playing, everything on", maker<dev::Age>(), &dev::Age::info, 0,
          [] (std::vector<float>& v)
          {
              v[dev::Age::medium] = 1.0f;
              v[dev::Age::wow] = 20.0f;
              v[dev::Age::flutter] = 8.0f;
              v[dev::Age::distortion] = 0.8f;
              v[dev::Age::headBump] = 4.0f;
              v[dev::Age::hiss] = -50.0f;
              v[dev::Age::dropouts] = 1.0f;
          },
          false, true },
        { "Age, silence in, stopped", maker<dev::Age>(), &dev::Age::info, 0, {}, true },
        { "Delay", maker<dev::Delay>(), &dev::Delay::info },
        { "Reverb", maker<dev::Reverb>(), &dev::Reverb::info },
        { "Reverb, plate", maker<dev::Reverb>(), &dev::Reverb::info, 0,
          [] (std::vector<float>& v) { v[dev::Reverb::mode] = (float) dev::Reverb::plate; } },
        { "Reverb, hall", maker<dev::Reverb>(), &dev::Reverb::info, 0,
          [] (std::vector<float>& v) { v[dev::Reverb::mode] = (float) dev::Reverb::hall; } },
        { "Stereo, spreading", maker<dev::Stereo>(), &dev::Stereo::info, 0, [] (std::vector<float>& v) { v[dev::Stereo::spread] = 1.0f; } },
        { "Motion, phaser, six notches", maker<dev::Motion>(), &dev::Motion::info, 0,
          [] (std::vector<float>& v)
          {
              v[dev::Motion::mode] = (float) dev::Motion::Mode::phaser;
              v[dev::Motion::notches] = 5.0f;
          } },
        { "Motion, flanger", maker<dev::Motion>(), &dev::Motion::info, 0,
          [] (std::vector<float>& v) { v[dev::Motion::mode] = (float) dev::Motion::Mode::flanger; } },
        { "Motion, chorus, three voices with shimmer", maker<dev::Motion>(), &dev::Motion::info, 0,
          [] (std::vector<float>& v)
          {
              v[dev::Motion::voices] = 2.0f;
              v[dev::Motion::shimmer] = 1.0f;
          } },
        { "Motion, chorus, eight voices spread", maker<dev::Motion>(), &dev::Motion::info, 0,
          [] (std::vector<float>& v)
          {
              v[dev::Motion::voices] = 7.0f;
              v[dev::Motion::spread] = 0.6f;
          } },
        { "Time, half speed", maker<dev::Time>(), &dev::Time::info },
        { "Time, stutter, a new slice each beat, pitched", maker<dev::Time>(), &dev::Time::info, 0,
          [] (std::vector<float>& v)
          {
              v[dev::Time::mode] = (float) dev::Time::Mode::stutter;
              v[dev::Time::every] = (float) dev::Time::Every::quarter;
              v[dev::Time::pitch] = 7.0f;
          } },
        { "Time, tape stop", maker<dev::Time>(), &dev::Time::info, 0,
          [] (std::vector<float>& v) { v[dev::Time::mode] = (float) dev::Time::Mode::tapeStop; } },
        { "Tuner", maker<dev::Tuner>(), &dev::Tuner::info },
        { "Vocoder, 40 bands", maker<dev::Vocoder>(), &dev::Vocoder::info, 0,
          [] (std::vector<float>& v) { v[dev::Vocoder::bands] = 5.0f; } },
        { "Reverb, silence in", maker<dev::Reverb>(), &dev::Reverb::info, 0, {}, true },
        { "Multiband, silence in", maker<dev::Multiband>(), &dev::Multiband::info, 0, {}, true },
    };

    // Every one of Phazite's devices is here.
    for (const auto* info : phazite::getOwnDevices())
    {
        INFO (std::string (info->name));
        CHECK (std::any_of (cases.begin(), cases.end(), [info] (const DeviceCase& c) { return c.info == info; }));
    }

    // PHAZITE_BENCHMARK_DEVICES, when it is set, plays only the cases whose names start with one of its words, separated by
    // | ("Age|Multiband"): to measure a device or two, an old build and a new one in turns.
    const auto only = juce::StringArray::fromTokens (juce::SystemStats::getEnvironmentVariable ("PHAZITE_BENCHMARK_DEVICES", {}), "|", {});
    juce::String report ("\n| Device | CPU (% of a core) | Latency | Heard after (-60 / -30 dB) |\n|---|---|---|---|\n");

    for (const auto& c : cases)
    {
        if (! only.isEmpty()
            && std::none_of (only.begin(), only.end(), [&c] (const juce::String& word) { return c.name.startsWith (word); }))
            continue;

        auto processor = c.make();
        auto values = defaultsOf (*c.info);

        if (c.set)
            c.set (values);

        processor->takeValuesBeforePrepare (values);
        processor->prepare (benchRate, benchBlock);
        const auto latency = processor->getLatencySamples();
        report << "| " << c.name << " | " << juce::String (percentOfCore (c), 3) << " | "
               << (latency == 0 ? juce::String ("0")
                                : juce::String (latency) + " samples (" + milliseconds (latency * 1000.0 / benchRate) + ")")
               << " | ";

        if (isInstrument (c) && c.notes == 1)
        {
            const auto [quiet, loud] = timeToSound (c);
            report << milliseconds (quiet) << " / " << milliseconds (loud);
        }

        report << " |\n";
    }

    MESSAGE (report);
}

//==============================================================================
namespace
{
// A sound for the sampler's heavy patch: 20 seconds of stereo at 48 kHz, a few partials each side and some noise, with
// its octaves made as a sound's are as it loads.
std::shared_ptr<const dev::Sampler::Sound> makeLongStereoSound()
{
    auto sound = std::make_shared<dev::Sampler::Sound>();
    constexpr int length = 20 * 48000;
    sound->sampleRate = 48000.0;
    sound->audio.setSize (2, length);
    juce::Random random (11);

    for (int channel = 0; channel < 2; ++channel)
    {
        auto* samples = sound->audio.getWritePointer (channel);
        const auto spread = 1.0 + 0.003 * channel;

        for (int i = 0; i < length; ++i)
        {
            const auto t = (double) i / sound->sampleRate;
            samples[i] = (float) (0.3 * std::sin (juce::MathConstants<double>::twoPi * 110.0 * spread * t)
                                  + 0.15 * std::sin (juce::MathConstants<double>::twoPi * 331.0 * spread * t)
                                  + 0.08 * std::sin (juce::MathConstants<double>::twoPi * 1210.0 * spread * t))
                         + 0.05f * (random.nextFloat() * 2.0f - 1.0f);
        }
    }

    dev::Sampler::makeOctaves (*sound);
    return sound;
}

// Where an instrument's time goes: played as the devices' benchmark plays it (its notes held from the first block, blocks
// of benchBlock at benchRate, one after another), on this thread, which a SamplingProfile samples every half millisecond
// until 20,500 of its samples fell in process(), after 20 blocks to warm up. A profile that takes no sample within a
// second of its start (the thread could not be held), or not enough within the tests' hang limit, fails and says which.
phazite::test::SamplingProfile::Result profileOf (const DeviceCase& c, std::string_view within)
{
    constexpr int wanted = 20500, room = 60000;
    phazite::test::SamplingProfile profile (room, 500.0);
    auto processor = c.make();
    auto values = defaultsOf (*c.info);

    if (c.set)
        c.set (values);

    processor->takeValuesBeforePrepare (values);
    processor->prepare (benchRate, benchBlock);
    juce::AudioBuffer<float> buffer (2, benchBlock);
    std::vector<dev::NoteEvent> notes;

    for (int n = 0; n < c.notes; ++n)
        notes.push_back ({ dev::NoteEvent::Type::noteOn, 0, 48 + n * 3, 0.8f });

    constexpr int warmUp = 20;
    auto started = std::chrono::steady_clock::now();
    juce::String failure;

    for (int b = 0; profile.getSamplesMarked() < wanted && profile.getSamplesTaken() < room; ++b)
    {
        if (b == warmUp)
        {
            profile.start();
            started = std::chrono::steady_clock::now();
        }
        else if (b > warmUp)
        {
            const auto seconds = std::chrono::duration<double> (std::chrono::steady_clock::now() - started).count();

            if (seconds > 1.0 && profile.getSamplesTaken() == 0)
            {
                failure = "no sample was taken in a second: the playing thread could not be held (OpenThread, SuspendThread or "
                          "GetThreadContext failed)";
                break;
            }

            if (seconds * 1000.0 > phazite::test::hangTimeout)
            {
                failure = "only " + juce::String (profile.getSamplesMarked()) + " of " + juce::String (wanted)
                          + " samples fell inside process() within the hang limit";
                break;
            }
        }

        buffer.clear();
        const dev::ProcessContext context { .channels = buffer.getArrayOfWritePointers(),
                                            .numChannels = 2,
                                            .numSamples = benchBlock,
                                            .events = b == 0 ? std::span<const dev::NoteEvent> (notes) : std::span<const dev::NoteEvent>(),
                                            .parameters = values,
                                            .beat = b * benchBlock * 2.0 / benchRate,
                                            .bars = b * benchBlock * 2.0 / benchRate / 4.0 };
        profile.markInside (true);
        processor->process (context);
        profile.markInside (false);
    }

    profile.stop();

    if (failure.isNotEmpty())
        FAIL_CHECK (failure);

    return profile.resolve (within);
}

// A function's name as the table shows it: without Phazite's devices' namespace, nor an unnamed namespace's (which
// dbghelp names "?A0x" and a number).
juce::String stepName (const std::string& name)
{
    auto shown = juce::String (name).replace ("phazite::devices::", "").replace ("`anonymous namespace'::", "");

    for (auto at = shown.indexOf ("?A0x"); at >= 0; at = shown.indexOf ("?A0x"))
    {
        const auto end = shown.indexOf (at, "::");

        if (end < 0)
            break;

        shown = shown.replaceSection (at, end + 2 - at, {});
    }

    return shown;
}

double shareOf (int count, int of)
{
    return of > 0 ? 100.0 * count / of : 0.0;
}
} // namespace

TEST_CASE ("Benchmark: where the instruments' time goes, by step" * doctest::test_suite ("benchmark") * doctest::skip())
{
    if (! phazite::test::SamplingProfile::canSample())
    {
        MESSAGE ("No samples are taken in this build (only on Windows on x64, without AddressSanitizer): nothing measured.");
        return;
    }

    using Synth = dev::Synth;
    using Fm = dev::FmSynth;
    using Sampler = dev::Sampler;
    const auto sound = makeLongStereoSound();

    const auto heldFm = [] (std::vector<float>& v)
    {
        for (int op = 0; op < Fm::numOperators; ++op)
            v[(size_t) Fm::getParameterIndex (op, Fm::sustain)] = 1.0f;
    };

    const auto mod = [] (std::vector<float>& v, int slot, Synth::ModSource source, Synth::ModTarget target, float amount)
    {
        v[(size_t) Synth::getModParameter (slot, Synth::modSource)] = (float) source;
        v[(size_t) Synth::getModParameter (slot, Synth::modTarget)] = (float) target;
        v[(size_t) Synth::getModParameter (slot, Synth::modAmount)] = amount;
    };

    struct Profiled
    {
        DeviceCase device {};
        const char* within = nullptr; // its process(), as dbghelp names it
        const char* patch = nullptr;  // in words
    };

    const std::vector<Profiled> profiled {
        { { "Synth, 16 notes", maker<Synth>(), &Synth::info, 16 },
          "phazite::devices::Synth::process",
          "the devices' benchmark's: its defaults (Osc 1 alone, a saw, no unison, the filter Clean at 24 dB, Envelope 2 to the cutoff), 1x" },
        { { "Synth, 16 notes, heavy", maker<Synth>(), &Synth::info, 16,
            [mod] (std::vector<float>& v)
            {
                v[Synth::osc1On] = 1.0f;
                v[Synth::osc1Warp] = (float) Synth::Warp::fm;
                v[Synth::osc1WarpAmount] = 0.5f;
                v[Synth::osc1Position] = 0.5f;
                v[Synth::osc2On] = 1.0f;
                v[Synth::osc2Warp] = (float) Synth::Warp::mirror;
                v[Synth::osc2WarpAmount] = 0.5f;
                v[Synth::osc2Pitch] = 7.0f;
                v[Synth::osc2Position] = 0.3f;
                v[Synth::subLevel] = 0.5f;
                v[Synth::noiseLevel] = 0.2f;
                v[Synth::unisonVoices] = (float) (Synth::maxUnison - 1);
                v[Synth::unisonDetune] = 30.0f;
                v[Synth::unisonPosition] = 0.5f;
                v[Synth::unisonDrift] = 25.0f;
                v[Synth::filterOn] = 1.0f;
                v[Synth::filterSlope] = 1.0f;
                v[Synth::resonance] = 0.5f;
                v[Synth::drive] = 12.0f;
                v[Synth::filterCharacter] = (float) Synth::FilterCharacter::driven;
                v[Synth::quality] = (float) Synth::Quality::fourTimes;
                v[Synth::lfo1Rate] = 5.0f;
                mod (v, 1, Synth::ModSource::lfo1, Synth::ModTarget::cutoff, 0.2f);
                mod (v, 2, Synth::ModSource::lfo2, Synth::ModTarget::osc1Position, 0.3f);
                mod (v, 3, Synth::ModSource::lfo2, Synth::ModTarget::osc2Position, 0.3f);
                mod (v, 4, Synth::ModSource::lfo1, Synth::ModTarget::osc1Warp, 0.2f);
                mod (v, 5, Synth::ModSource::lfo2, Synth::ModTarget::osc2Warp, 0.3f);
                mod (v, 6, Synth::ModSource::lfo1, Synth::ModTarget::unisonDetune, 0.2f);
                mod (v, 7, Synth::ModSource::drift, Synth::ModTarget::pitch, 0.02f);
            } },
          "phazite::devices::Synth::process",
          "both oscillators on, Osc 1 FM from Osc 2 (50 %), Osc 2 Mirror (50 %) a fifth up, eight unison copies of each "
          "(detune 30 cents, position spread 50 %, drift 25 cents), the sub (50 %) and the noise (20 %), the filter Driven, "
          "low-pass 24 dB, resonance 50 %, drive 12 dB, at 4x; Envelope 2 to the cutoff (as by default), LFO 1 (5 Hz) to the "
          "cutoff, Osc 1's warp and the unison detune, LFO 2 to both positions and Osc 2's warp, Drift to the pitch" },
        { { "FM, 16 notes, held, filtered", maker<Fm>(), &Fm::info, 16,
            [heldFm] (std::vector<float>& v)
            {
                heldFm (v);
                v[Fm::filterOn] = 1.0f;
            } },
          "phazite::devices::FmSynth::process",
          "the devices' benchmark's: its defaults (the electric piano: Two Pairs, sines) with every operator's sustain at full, "
          "the filter on (low-pass 24 dB)" },
        { { "FM, 16 notes, heavy", maker<Fm>(), &Fm::info, 16,
            [heldFm] (std::vector<float>& v)
            {
                heldFm (v);
                v[Fm::algorithm] = 0.0f; // Stack: 4 > 3 > 2 > 1

                for (int op = 0; op < Fm::numOperators; ++op)
                {
                    v[(size_t) Fm::getParameterIndex (op, Fm::wave)] = (float) Fm::Wave::square;
                    v[(size_t) Fm::getParameterIndex (op, Fm::feedback)] = 0.4f;
                    v[(size_t) Fm::getParameterIndex (op, Fm::level)] = op == 0 ? 1.0f : 0.6f;
                    v[(size_t) Fm::getParameterIndex (op, Fm::ratio)] = op == 0 ? 1.0f : (float) op;
                }

                v[Fm::spread] = 12.0f;
                v[Fm::filterOn] = 1.0f;
                v[Fm::filterSlope] = 1.0f;
                v[Fm::resonance] = 0.4f;
                v[Fm::filterEnvelope] = 24.0f;
                v[Fm::lfoOn] = 1.0f;
                v[Fm::lfoTarget] = (float) Fm::LfoTarget::cutoff;
                v[Fm::lfoDepth] = 0.5f;
            } },
          "phazite::devices::FmSynth::process",
          "the Stack algorithm (4 > 3 > 2 > 1), every operator a square (two reads of its band-limited saw a sample) with "
          "feedback 40 %, ratios 1, 1, 2, 3, the modulators at 60 %, every sustain at full; Spread 12 cents (each note two "
          "lanes); the filter low-pass 24 dB, resonance 40 %, its envelope 24 semitones, the LFO (5 Hz, 50 %) to the cutoff" },
        { { "Sampler, 16 notes, looping, filtered", maker<Sampler>(), &Sampler::info, 16,
            [] (std::vector<float>& v)
            {
                v[Sampler::loopOn] = 1.0f;
                v[Sampler::filterOn] = 1.0f;
            } },
          "phazite::devices::Sampler::process",
          "the devices' benchmark's: its default sound (the first factory sound), its loop on, the filter on (low-pass 12 dB)" },
        { { "Sampler, 16 notes, heavy",
            [sound]
            {
                auto sampler = std::make_unique<Sampler>();
                sampler->setSound (sound);
                return std::unique_ptr<dev::Processor> (std::move (sampler));
            },
            &Sampler::info, 16,
            [] (std::vector<float>& v)
            {
                v[Sampler::root] = 36.0f;
                v[Sampler::fine] = -10.0f;
                v[Sampler::startRandom] = 0.5f;
                v[Sampler::loopOn] = 1.0f;
                v[Sampler::loopStart] = 0.25f;
                v[Sampler::loopEnd] = 0.75f;
                v[Sampler::loopCrossfade] = 0.5f;
                v[Sampler::filterOn] = 1.0f;
                v[Sampler::filterSlope] = 1.0f;
                v[Sampler::resonance] = 0.4f;
                v[Sampler::filterVelocity] = 0.5f;
                v[Sampler::filterEnvelopeOn] = 1.0f;
                v[Sampler::lfoOn] = 1.0f;
                v[Sampler::lfoTarget] = (float) Sampler::LfoTarget::cutoff;
                v[Sampler::lfoDepth] = 0.5f;
            } },
          "phazite::devices::Sampler::process",
          "a stereo sound of 20 s at 48 kHz, its root at 36 and Fine at -10 cents, so that the notes (48 to 93, every third "
          "key) play 11.9 to 56.9 semitones above it: each reads its sound, or the octave made "
          "under its pitch, by the windowed sinc, its taps growing with how fast it reads: 64 a channel for the four notes "
          "just under an octave, 38 to 54 for the others up to four octaves, and 76, 90 and 108 for the three past the fourth "
          "octave, where no octave is made (59 on average); the loop the middle half, crossfaded over half of it (the most), "
          "Start Random 50 %; the filter low-pass 24 dB, resonance 40 %, its envelope (24 semitones) and Filter Velocity on, "
          "the LFO (5 Hz, 50 %) to the cutoff" },
    };

    juce::String report;

    for (const auto& p : profiled)
    {
        report << "\n### " << p.device.name << "\n\nThe patch: " << p.patch
               << ".\n\n% of a core (20 s of audio, not sampled): " << juce::String (percentOfCore (p.device), 2) << "\n";

        std::array<phazite::test::SamplingProfile::Result, 2> runs;

        for (size_t run = 0; run < runs.size(); ++run)
        {
            runs[run] = profileOf (p.device, p.within);
            const auto& result = runs[run];
            CHECK (result.inside >= 20000);
            report << "\nRun " << (int) run + 1 << ": " << result.samples << " samples, " << result.inside << " inside process(), "
                   << result.outside << " outside it (the harness: " << juce::String (shareOf (result.outside, result.samples), 1)
                   << " %).\n\n| Step | Self | Inside |\n|---|---|---|\n";

            for (const auto& step : result.steps)
            {
                const auto self = shareOf (step.self, result.inside), inside = shareOf (step.inside, result.inside);

                if (self >= 1.0 || inside >= 1.0)
                    report << "| " << stepName (step.name) << " | " << juce::String (self, 1) << " % | " << juce::String (inside, 1)
                           << " % |\n";
            }
        }

        // How far each step's shares moved between the two runs, the most.
        auto most = 0.0;
        juce::String movedMost;

        for (const auto& step : runs[0].steps)
        {
            const auto other = std::find_if (runs[1].steps.begin(), runs[1].steps.end(),
                                             [&step] (const phazite::test::SamplingProfile::Step& s) { return s.name == step.name; });
            const auto otherSelf = other != runs[1].steps.end() ? other->self : 0;
            const auto otherInside = other != runs[1].steps.end() ? other->inside : 0;
            const auto moved = std::max (std::abs (shareOf (step.self, runs[0].inside) - shareOf (otherSelf, runs[1].inside)),
                                         std::abs (shareOf (step.inside, runs[0].inside) - shareOf (otherInside, runs[1].inside)));

            if (moved > most)
            {
                most = moved;
                movedMost = stepName (step.name);
            }
        }

        report << "\nThe most a share moved between the runs: " << juce::String (most, 2) << " points (" << movedMost << ").\n";

        if (&p == &profiled[1])
        {
            // What its Quality makes of it: the same patch at each.
            report << "\nThe same patch at 1x / 2x / 4x, % of a core:";

            for (int q = 0; q < Synth::numQualities; ++q)
            {
                auto atQuality = p.device;
                atQuality.set = [set = p.device.set, q] (std::vector<float>& v)
                {
                    set (v);
                    v[Synth::quality] = (float) q;
                };

                report << (q == 0 ? " " : " / ") << juce::String (percentOfCore (atQuality), 2);
            }

            report << "\n\nA sample's frames, its innermost inlined (inline frames named, each with its place):\n";

            for (const auto& frame : runs[0].example)
                report << "    " << frame << "\n";
        }
    }

    MESSAGE (report);
}

namespace
{
// A few seconds of a mix to compress: the Synth's chords (its defaults: a saw through its filter) and the Drum Sampler's
// default kit (a kick on each beat, a snare on two and four, a hat each eighth), at 120 bpm, made in blocks of 128 samples.
juce::AudioBuffer<float> makeChordsAndDrums (double rate, int seconds)
{
    constexpr int block = 128;
    const auto length = (int) (seconds * rate);
    const auto eighth = (int) std::lround (rate * 0.25); // 120 bpm
    juce::AudioBuffer<float> mix (2, length), part (2, block);
    mix.clear();
    dev::Synth synth;
    dev::DrumSampler drums;
    const auto synthValues = defaultsOf (dev::Synth::info);
    const auto drumValues = defaultsOf (dev::DrumSampler::info);
    synth.prepare (rate, block);
    drums.prepare (rate, block);
    constexpr int chords[4][3] = { { 48, 52, 55 }, { 45, 48, 52 }, { 41, 45, 48 }, { 43, 47, 50 } }; // C, Am, F, G

    for (int start = 0; start < length; start += block)
    {
        const auto numSamples = std::min (block, length - start);
        std::vector<dev::NoteEvent> chordNotes, drumHits;

        for (int i = 0; i < numSamples; ++i)
        {
            if ((start + i) % eighth != 0)
                continue;

            const auto step = (start + i) / eighth; // eighths from the start
            drumHits.push_back ({ dev::NoteEvent::Type::noteOn, i, 42, 0.6f });

            if (step % 2 == 0)
                drumHits.push_back ({ dev::NoteEvent::Type::noteOn, i, 36, 0.9f });

            if (step % 4 == 2)
                drumHits.push_back ({ dev::NoteEvent::Type::noteOn, i, 38, 0.8f });

            // A chord every two beats, the one before let go.
            if (step % 4 == 0)
            {
                const auto* chord = chords[(step / 4) % 4];
                const auto* before = chords[(step / 4 + 3) % 4];

                for (int k = 0; k < 3 && step > 0; ++k)
                    chordNotes.push_back ({ dev::NoteEvent::Type::noteOff, i, before[k], 0.0f });

                for (int k = 0; k < 3; ++k)
                    chordNotes.push_back ({ dev::NoteEvent::Type::noteOn, i, chord[k], 0.7f });
            }
        }

        const auto play =
            [&] (dev::Processor& device, const std::vector<float>& values, const std::vector<dev::NoteEvent>& events, float level)
        {
            part.clear();
            const dev::ProcessContext context { .channels = part.getArrayOfWritePointers(),
                                                .numChannels = 2,
                                                .numSamples = numSamples,
                                                .events = events,
                                                .parameters = values,
                                                .beat = start * 2.0 / rate,
                                                .bars = start * 2.0 / rate / 4.0,
                                                .songSample = start,
                                                .isPlaying = true };
            device.process (context);

            for (int channel = 0; channel < 2; ++channel)
                mix.addFrom (channel, start, part, channel, 0, numSamples, level);
        };

        play (synth, synthValues, chordNotes, 0.3f);
        play (drums, drumValues, drumHits, 0.7f);
    }

    return mix;
}

// A device's blocks played on this thread one after another (playBlock (b) plays the b-th), which a SamplingProfile samples
// every half millisecond until 20,500 of its samples fall inside them, after 200 blocks to warm up; and the table of its
// steps, those with 1 % or more of the time inside `within` as their own, and with alsoInside, 3 % or more with what they
// call.
juce::String profileBlocks (std::string_view within, const std::function<void (int)>& playBlock, bool alsoInside = true)
{
    constexpr int wanted = 20500, room = 60000, warmUp = 200;
    phazite::test::SamplingProfile profile (room, 500.0);
    auto started = std::chrono::steady_clock::now();
    juce::String failure;

    for (int b = 0; profile.getSamplesMarked() < wanted && profile.getSamplesTaken() < room; ++b)
    {
        if (b == warmUp)
        {
            profile.start();
            started = std::chrono::steady_clock::now();
        }
        else if (b > warmUp)
        {
            const auto seconds = std::chrono::duration<double> (std::chrono::steady_clock::now() - started).count();

            if (seconds > 1.0 && profile.getSamplesTaken() == 0)
            {
                failure = "no sample was taken in a second: the playing thread could not be held (OpenThread, SuspendThread or "
                          "GetThreadContext failed)";
                break;
            }

            if (seconds * 1000.0 > phazite::test::hangTimeout)
            {
                failure = "only " + juce::String (profile.getSamplesMarked()) + " of " + juce::String (wanted)
                          + " samples fell inside process() within the hang limit";
                break;
            }
        }

        profile.markInside (true);
        playBlock (b);
        profile.markInside (false);
    }

    profile.stop();

    if (failure.isNotEmpty())
        FAIL_CHECK (failure);

    const auto result = profile.resolve (within);
    CHECK (result.inside >= 20000);
    juce::String report;
    report << "\n"
           << result.samples << " samples, " << result.inside << " inside process(), " << result.outside
           << " outside it (the harness).\n\n| Step (1 % or more of its own" << (alsoInside ? ", or 3 % inside" : "")
           << ") | Self | Inside |\n|---|---|---|\n";

    for (const auto& step : result.steps)
        if (shareOf (step.self, result.inside) >= 1.0 || (alsoInside && shareOf (step.inside, result.inside) >= 3.0))
            report << "| " << stepName (step.name) << " | " << juce::String (shareOf (step.self, result.inside), 1) << " % | "
                   << juce::String (shareOf (step.inside, result.inside), 1) << " % |\n";

    return report;
}
} // namespace

TEST_CASE ("Benchmark: where a compressor's time goes, by step" * doctest::test_suite ("benchmark") * doctest::skip())
{
    // One Compressor at its defaults, as the song of 100 tracks puts one on each track and each bus (Compress, Clean, the
    // 4:1 curve over -18 dB, no Look-Ahead, Hold or Drive), playing four seconds of chords and drums in a loop, in blocks of
    // 128 samples at 48 kHz, with the copy of what came in for its mix as its runner gives it; a SamplingProfile samples
    // this thread every half millisecond until 20,500 of its samples fall inside process(), after 200 blocks to warm up.
    if (! phazite::test::SamplingProfile::canSample())
    {
        MESSAGE ("No samples are taken in this build (only on Windows on x64, without AddressSanitizer): nothing measured.");
        return;
    }

    constexpr int block = 128;
    const auto source = makeChordsAndDrums (benchRate, 4);
    const auto length = source.getNumSamples();
    const auto values = defaultsOf (dev::Compressor::info);
    dev::Compressor compressor;
    compressor.takeValuesBeforePrepare (values);
    compressor.prepare (benchRate, block);
    juce::AudioBuffer<float> buffer (2, block), dry (2, block);
    auto at = 0;

    const auto report = profileBlocks (
        "phazite::devices::Compressor::process",
        [&] (int)
        {
            const auto numSamples = std::min (block, length - at);

            for (int channel = 0; channel < 2; ++channel)
            {
                buffer.copyFrom (channel, 0, source, channel, at, numSamples);
                dry.copyFrom (channel, 0, source, channel, at, numSamples);
            }

            const dev::ProcessContext context { .channels = buffer.getArrayOfWritePointers(),
                                                .numChannels = 2,
                                                .numSamples = numSamples,
                                                .dry = dry.getArrayOfWritePointers(),
                                                .parameters = values };
            compressor.process (context);
            at = (at + numSamples) % length;
        },
        false);

    MESSAGE (report);
}

TEST_CASE ("Benchmark: where a saturator's time goes, by step" * doctest::test_suite ("benchmark") * doctest::skip())
{
    // One Saturator as the song of 100 tracks puts one on every third track: at its defaults (Soft, a drive of 6 dB, Colour 0,
    // Tone 0, Auto Gain on, no Band, 2x, the mix all its own), playing four seconds of chords and drums in a loop, in blocks
    // of 128 samples at 48 kHz, with the copy of what came in for its mix as its runner gives it.
    if (! phazite::test::SamplingProfile::canSample())
    {
        MESSAGE ("No samples are taken in this build (only on Windows on x64, without AddressSanitizer): nothing measured.");
        return;
    }

    constexpr int block = 128;
    const auto source = makeChordsAndDrums (benchRate, 4);
    const auto length = source.getNumSamples();
    const auto values = defaultsOf (dev::Saturator::info);
    dev::Saturator saturator;
    saturator.takeValuesBeforePrepare (values);
    saturator.prepare (benchRate, block);
    juce::AudioBuffer<float> buffer (2, block), dry (2, block);
    auto at = 0;

    const auto report = profileBlocks ("phazite::devices::Saturator::process",
                                       [&] (int)
                                       {
                                           const auto numSamples = std::min (block, length - at);

                                           for (int channel = 0; channel < 2; ++channel)
                                           {
                                               buffer.copyFrom (channel, 0, source, channel, at, numSamples);
                                               dry.copyFrom (channel, 0, source, channel, at, numSamples);
                                           }

                                           const dev::ProcessContext context { .channels = buffer.getArrayOfWritePointers(),
                                                                               .numChannels = 2,
                                                                               .numSamples = numSamples,
                                                                               .dry = dry.getArrayOfWritePointers(),
                                                                               .parameters = values };
                                           saturator.process (context);
                                           at = (at + numSamples) % length;
                                       });

    MESSAGE (report);
}

TEST_CASE ("Benchmark: where a Synth's time goes, by step" * doctest::test_suite ("benchmark") * doctest::skip())
{
    // One Synth at its defaults (Osc 1 alone, a saw, no unison, the filter Clean, low-pass 24 dB, Envelope 2 to the cutoff by
    // 25 %), as the devices' benchmark plays it (16 notes, every third key from 48, velocity 0.8, blocks of 128 samples at
    // 48 kHz), but let go of and played again every second: Envelope 2 moves the cutoff through its decay (400 ms) and as it
    // settles on its sustain, then holds it still until the next second.
    if (! phazite::test::SamplingProfile::canSample())
    {
        MESSAGE ("No samples are taken in this build (only on Windows on x64, without AddressSanitizer): nothing measured.");
        return;
    }

    constexpr int block = 128;
    const auto values = defaultsOf (dev::Synth::info);
    auto synth = std::make_unique<dev::Synth>(); // too big for the stack
    synth->takeValuesBeforePrepare (values);
    synth->prepare (benchRate, block);
    juce::AudioBuffer<float> buffer (2, block);
    std::vector<dev::NoteEvent> again, first;

    for (int n = 0; n < 16; ++n)
    {
        again.push_back ({ dev::NoteEvent::Type::noteOff, 0, 48 + n * 3, 0.0f });
        first.push_back ({ dev::NoteEvent::Type::noteOn, 0, 48 + n * 3, 0.8f });
    }

    for (const auto& on : first)
        again.push_back (on);

    const auto blocksASecond = (int) (benchRate / block);

    const auto report = profileBlocks ("phazite::devices::Synth::process",
                                       [&] (int b)
                                       {
                                           buffer.clear();
                                           const auto events = b == 0                   ? std::span<const dev::NoteEvent> (first)
                                                               : b % blocksASecond == 0 ? std::span<const dev::NoteEvent> (again)
                                                                                        : std::span<const dev::NoteEvent>();
                                           const dev::ProcessContext context { .channels = buffer.getArrayOfWritePointers(),
                                                                               .numChannels = 2,
                                                                               .numSamples = block,
                                                                               .events = events,
                                                                               .parameters = values };
                                           synth->process (context);
                                       });

    MESSAGE (report);
}

TEST_CASE ("Benchmark: each device's reset, as Play and a jump reset every device in the block that starts or lands"
           * doctest::test_suite ("benchmark") * doctest::skip())
{
    // Known bug 85's review: what a reset costs each of Phazite's devices, through its runner as the engine resets it
    // (engine::Engine::flushStrip()), at 48 kHz in blocks of 128, after it has played a while (notes held, noise in), as
    // a share of a block's 2.67 ms. The median of 50.
    const std::vector<std::pair<const dev::DeviceInfo*, std::function<std::unique_ptr<dev::Processor>()>>> makers {
        { &dev::Synth::info, maker<dev::Synth>() },
        { &dev::FmSynth::info, maker<dev::FmSynth>() },
        { &dev::DrumSampler::info, maker<dev::DrumSampler>() },
        { &dev::Sampler::info, maker<dev::Sampler>() },
        { &dev::Equalizer::info, maker<dev::Equalizer>() },
        { &dev::FilterEffect::info, maker<dev::FilterEffect>() },
        { &dev::Compressor::info, maker<dev::Compressor>() },
        { &dev::Multiband::info, maker<dev::Multiband>() },
        { &dev::Limiter::info, maker<dev::Limiter>() },
        { &dev::Saturator::info, maker<dev::Saturator>() },
        { &dev::Amp::info, maker<dev::Amp>() },
        { &dev::Age::info, maker<dev::Age>() },
        { &dev::Delay::info, maker<dev::Delay>() },
        { &dev::Reverb::info, maker<dev::Reverb>() },
        { &dev::Stereo::info, maker<dev::Stereo>() },
        { &dev::Motion::info, maker<dev::Motion>() },
        { &dev::Time::info, maker<dev::Time>() },
        { &dev::Tuner::info, maker<dev::Tuner>() },
        { &dev::Vocoder::info, maker<dev::Vocoder>() },
    };

    juce::String report ("\n| Device | Its reset (% of a block of 128 at 48 kHz) |\n|---|---|\n");
    juce::Random random (3);

    for (const auto& [infoOf, make] : makers)
    {
        const auto& info = *infoOf;
        phazite::engine::DeviceRunner runner (info, make());
        runner.prepare (benchRate, benchBlock);
        auto values = defaultsOf (info);
        juce::AudioBuffer<float> buffer (2, benchBlock);
        std::vector<dev::NoteEvent> notes;

        for (int n = 0; n < 8; ++n)
            notes.push_back ({ dev::NoteEvent::Type::noteOn, 0, 48 + n * 3, 0.8f });

        std::vector<double> times;

        for (int round = 0; round < 50; ++round)
        {
            for (int b = 0; b < 20; ++b)
            {
                for (int channel = 0; channel < 2; ++channel)
                    for (int i = 0; i < benchBlock; ++i)
                        buffer.setSample (channel, i, info.kind == dev::DeviceKind::instrument ? 0.0f : 0.3f * (random.nextFloat() - 0.5f));

                const dev::ProcessContext context { .channels = buffer.getArrayOfWritePointers(),
                                                    .numChannels = 2,
                                                    .numSamples = benchBlock,
                                                    .events = b == 0 ? std::span<const dev::NoteEvent> (notes)
                                                                     : std::span<const dev::NoteEvent>(),
                                                    .parameters = values,
                                                    .isPlaying = true };
                runner.getProcessor().process (context);
            }

            times.push_back (millisecondsOf ([&runner] { runner.reset(); }));
        }

        report << "| " << juce::String (std::string (info.name)) << " | "
               << juce::String (100.0 * phazite::test::percentileOf (times, 0.5) * benchRate / 1000.0 / benchBlock, 2) << " % |\n";
    }

    // And the paths' rings, of which a song of 200 tracks sending to 8 others has about 400, each a third of a second and
    // a block at 48 kHz: reset (writing nothing), against clearing them as a reset did before.
    std::vector<std::unique_ptr<phazite::engine::DelayLine>> rings;
    std::vector<juce::AudioBuffer<float>> cleared;

    for (int i = 0; i < 400; ++i)
    {
        rings.push_back (std::make_unique<phazite::engine::DelayLine> (16384 + 128));
        cleared.emplace_back (2, 16384 + 128);
    }

    std::vector<double> resets, clears;

    for (int round = 0; round < 20; ++round)
    {
        for (auto& buffer : cleared)
            buffer.setSample (0, 0, 1.0f); // not clear any more, as one that played isn't

        resets.push_back (millisecondsOf (
            [&rings]
            {
                for (auto& ring : rings)
                    ring->reset();
            }));
        clears.push_back (millisecondsOf (
            [&cleared]
            {
                for (auto& buffer : cleared)
                    buffer.clear();
            }));
    }

    const auto ofBlock = [] (double ms) { return juce::String (100.0 * ms * benchRate / 1000.0 / benchBlock, 1) + " %"; };
    report << "| 400 paths' rings, reset (each 16,512 samples) | " << ofBlock (phazite::test::percentileOf (resets, 0.5)) << " |\n"
           << "| The same, cleared as a reset did before | " << ofBlock (phazite::test::percentileOf (clears, 0.5)) << " |\n";

    MESSAGE (report);
}

TEST_CASE ("Benchmark: the Tuner's refresh on the message thread, at 48 and 192 kHz, on a low note and a high one"
           * doctest::test_suite ("benchmark") * doctest::skip())
{
    // As its editor does 30 times a second: a refresh's worth of what came in taken in, and the newest frame analyzed.
    juce::String report ("\n| Rate | Note | A refresh, mean | Its worst |\n|---|---|---|---|\n");

    for (const auto rate : { 48000.0, 192000.0 })
        for (const auto& [name, hertz] : { std::pair { "E1, 41.2 Hz", 41.2 }, std::pair { "C7, 2093 Hz", 2093.0 } })
        {
            dev::PitchDetector detector;
            detector.setSampleRate (rate);
            const auto refresh = (int) std::lround (rate / 30.0);
            std::vector<float> samples ((size_t) refresh);
            std::vector<double> times;
            auto phase = 0.0;

            for (int round = 0; round < 300; ++round)
            {
                for (auto& sample : samples)
                {
                    sample = (float) (phase - 0.5); // a sawtooth at half scale
                    phase += hertz / rate;
                    phase -= std::floor (phase);
                }

                times.push_back (millisecondsOf (
                    [&]
                    {
                        detector.add (samples.data(), samples.data(), refresh);
                        [[maybe_unused]] const auto reading = detector.analyze();
                    }));
            }

            const auto mean = std::accumulate (times.begin(), times.end(), 0.0) / (double) times.size();
            report << "| " << juce::String (rate / 1000.0, 0) << " kHz | " << name << " | " << juce::String (mean, 3) << " ms | "
                   << juce::String (*std::max_element (times.begin(), times.end()), 3) << " ms |\n";
        }

    MESSAGE (report);
}

TEST_CASE ("Benchmark: the sampler's Instrument mode, 64 voices of stereo recordings at 48 kHz in blocks of 128 samples"
           * doctest::test_suite ("benchmark") * doctest::skip())
{
    // 64 notes held, each on a key of its own playing a stereo recording of its own at 44.1 kHz, two seconds of noise, a few
    // semitones from its root (so that every voice reads between samples, and none from the same memory), round a loop of a
    // second; 20 s of them timed after a warm-up, without the filter and with it.
    constexpr double rate = 48000.0;
    constexpr int block = 128, numVoices = 64;
    std::vector<std::shared_ptr<dev::SampleSource>> sources;
    std::vector<phazite::test::InstrumentRegion> regions;
    juce::Random random (7);

    for (int i = 0; i < numVoices; ++i)
    {
        sources.push_back (
            phazite::test::makeRecording (2, 2 * 44100, 44100.0, [&] (int, int) { return (random.nextFloat() - 0.5f) * 0.1f; }));
        phazite::test::InstrumentRegion region;
        region.source = i;
        region.lowKey = region.highKey = 30 + i;
        region.rootKey = 30 + i + i % 7 - 3;
        region.tune = 7.0f;
        region.loop = dev::SamplerInstrument::Loop::continuous;
        region.loopStart = 22050;
        region.loopEnd = 22050 + 44100;
        regions.push_back (region);
    }

    const auto instrument = dev::SamplerInstrument::make (std::move (sources), std::move (regions));
    REQUIRE (instrument != nullptr);
    std::vector<dev::NoteEvent> notes;

    for (int i = 0; i < numVoices; ++i)
        notes.push_back ({ dev::NoteEvent::Type::noteOn, 0, 30 + i, 0.8f });

    juce::String report ("\n| 64 voices, 48 kHz, blocks of 128 | % of a core |\n|---|---|\n");

    for (const auto filtered : { false, true })
    {
        const auto made = std::make_unique<dev::Sampler>(); // on the heap: its 128 voices are large
        auto& sampler = *made;
        sampler.prepare (rate, block);
        sampler.setInstrument (instrument);
        auto values = defaultsOf (dev::Sampler::info);
        values[dev::Sampler::mode] = (float) dev::Sampler::Mode::instrument;
        values[dev::Sampler::filterOn] = filtered ? 1.0f : 0.0f;
        juce::AudioBuffer<float> buffer (2, block);
        const int numBlocks = juce::roundToInt (20.0 * rate / block), warmUp = 20;
        std::chrono::steady_clock::time_point start;

        for (int b = 0; b < warmUp + numBlocks; ++b)
        {
            if (b == warmUp)
                start = std::chrono::steady_clock::now();

            buffer.clear();
            const dev::ProcessContext context { .channels = buffer.getArrayOfWritePointers(),
                                                .numChannels = 2,
                                                .numSamples = block,
                                                .events =
                                                    b == 0 ? std::span<const dev::NoteEvent> (notes) : std::span<const dev::NoteEvent>(),
                                                .parameters = values,
                                                .songSample = (std::int64_t) b * block,
                                                .isPlaying = true };
            sampler.process (context);
        }

        const auto seconds = std::chrono::duration<double> (std::chrono::steady_clock::now() - start).count();
        const auto percent = 100.0 * seconds / (numBlocks * block / rate);
        CHECK (sampler.getActiveVoices() == numVoices);
        report << "| " << (filtered ? "With the filter" : "Without the filter") << " | " << juce::String (percent, 1) << " |\n";

        if (! filtered)
            CHECK (percent < 25.0); // in windows-profile
    }

    MESSAGE (report);
}

TEST_CASE ("Benchmark: the sampler's Instrument mode, 64 voices of stereo recordings read from disk as they play against the same in "
           "memory, at 48 kHz in blocks of 128 samples"
           * doctest::test_suite ("benchmark") * doctest::skip())
{
    // 64 notes held, each on a key of its own playing a stereo WAV file of its own of 20 s at 44.1 kHz, a few semitones from
    // its root, without a loop: read whole into memory, and read from disk as they play (engine/audio/RecordingFile.h),
    // the engine's reading thread ahead of them. The audio thread's time is timed alone, 15 s of blocks after a warm-up; the
    // reading thread catches up before each block, outside the time, as real time gives it time. And what each holds in
    // memory, and the reading thread's time.
    constexpr double rate = 48000.0, fileRate = 44100.0;
    constexpr int block = 128, numVoices = 64;
    const auto fileSamples = (int) (20.0 * fileRate);
    phazite::test::TemporaryFolder temp;
    std::vector<juce::File> files;
    juce::Random random (7);

    for (int i = 0; i < numVoices; ++i)
    {
        juce::AudioBuffer<float> noise (2, fileSamples);

        for (int channel = 0; channel < 2; ++channel)
            for (int s = 0; s < fileSamples; ++s)
                noise.setSample (channel, s, (random.nextFloat() - 0.5f) * 0.1f);

        files.push_back (temp.folder.getChildFile ("voice" + juce::String (i) + ".wav"));
        std::unique_ptr<juce::OutputStream> stream = std::make_unique<juce::FileOutputStream> (files.back());
        auto writer = juce::WavAudioFormat().createWriterFor (
            stream, juce::AudioFormatWriterOptions {}.withSampleRate (fileRate).withNumChannels (2).withBitsPerSample (24));
        REQUIRE (writer != nullptr);
        REQUIRE (writer->writeFromAudioSampleBuffer (noise, 0, fileSamples));
    }

    std::vector<phazite::test::InstrumentRegion> regions;

    for (int i = 0; i < numVoices; ++i)
    {
        phazite::test::InstrumentRegion region;
        region.source = i;
        region.lowKey = region.highKey = 30 + i;
        region.rootKey = 30 + i + i % 7 - 3;
        region.tune = 7.0f;
        regions.push_back (region);
    }

    juce::AudioFormatManager formats;
    formats.registerBasicFormats();
    phazite::engine::FileReader reader;
    std::atomic<std::uint64_t> blocksPlayed { 0 };
    const auto files64 = std::make_shared<phazite::engine::OpenFiles> (64);
    const auto counts = std::make_shared<phazite::engine::RecordingFile::Counts>();

    const auto makeInstrument = [&] (bool fromDisk)
    {
        std::vector<std::shared_ptr<dev::SampleSource>> sources;
        std::int64_t bytes = 0;

        for (int i = 0; i < numVoices; ++i)
        {
            const auto file = files[(size_t) i];
            auto formatReader = std::unique_ptr<juce::AudioFormatReader> (formats.createReaderFor (file));
            REQUIRE (formatReader != nullptr);

            if (! fromDisk)
            {
                juce::AudioBuffer<float> audio (2, fileSamples);
                formatReader->read (&audio, 0, fileSamples, 0, true, true);
                bytes += 2 * (std::int64_t) fileSamples * (std::int64_t) sizeof (float);
                sources.push_back (std::make_shared<dev::SamplesInMemory> (std::move (audio), fileRate));
                continue;
            }

            const auto open = [file, &formats]() -> std::unique_ptr<phazite::engine::SampleReader>
            {
                auto opened = std::unique_ptr<juce::AudioFormatReader> (formats.createReaderFor (file));
                return opened != nullptr ? phazite::makeSampleReader (std::move (opened)) : nullptr;
            };

            const auto speed = phazite::engine::RecordingFile::getSpeedOf (regions[(size_t) i].rootKey, 30 + i, 30 + i, 100.0, 7.0);
            auto recording =
                phazite::engine::RecordingFile::make (phazite::makeSampleReader (std::move (formatReader)), open, files64, counts,
                                                      { { 0, phazite::engine::RecordingFile::getHeadLength (fileRate, speed) } }, nullptr);
            REQUIRE (recording != nullptr);
            recording->playLive (reader, blocksPlayed);
            bytes += recording->getBytesKept();
            sources.push_back (std::move (recording));
        }

        auto made = dev::SamplerInstrument::make (std::move (sources), regions);
        REQUIRE (made != nullptr);
        return std::pair { made, bytes };
    };

    std::vector<dev::NoteEvent> notes;

    for (int i = 0; i < numVoices; ++i)
        notes.push_back ({ dev::NoteEvent::Type::noteOn, 0, 30 + i, 0.8f });

    juce::String report ("\n| 64 voices of 20 s, 48 kHz, blocks of 128 | % of a core (audio thread) | memory before the notes | "
                         "notes cut short |\n|---|---|---|---|\n");

    for (const auto fromDisk : { false, true })
    {
        const auto [instrument, bytes] = makeInstrument (fromDisk);
        const auto made = std::make_unique<dev::Sampler>(); // on the heap: its 128 voices are large
        auto& sampler = *made;
        sampler.prepare (rate, block);
        sampler.setInstrument (instrument);
        auto values = defaultsOf (dev::Sampler::info);
        values[dev::Sampler::mode] = (float) dev::Sampler::Mode::instrument;
        juce::AudioBuffer<float> buffer (2, block);
        const int numBlocks = juce::roundToInt (15.0 * rate / block), warmUp = 20;
        std::chrono::steady_clock::duration spent {};
        const auto lateBefore = counts->late.load();

        for (int b = 0; b < warmUp + numBlocks; ++b)
        {
            reader.waitUntilCaughtUp();
            buffer.clear();
            const dev::ProcessContext context { .channels = buffer.getArrayOfWritePointers(),
                                                .numChannels = 2,
                                                .numSamples = block,
                                                .events =
                                                    b == 0 ? std::span<const dev::NoteEvent> (notes) : std::span<const dev::NoteEvent>(),
                                                .parameters = values,
                                                .songSample = (std::int64_t) b * block,
                                                .isPlaying = true };
            const auto start = std::chrono::steady_clock::now();
            sampler.process (context);

            if (b >= warmUp)
                spent += std::chrono::steady_clock::now() - start;

            blocksPlayed.fetch_add (1);
        }

        const auto percent = 100.0 * std::chrono::duration<double> (spent).count() / (numBlocks * block / rate);
        CHECK (sampler.getActiveVoices() == numVoices);
        report << "| " << (fromDisk ? "Read from disk" : "In memory") << " | " << juce::String (percent, 1) << " | "
               << juce::String ((double) bytes / (1024.0 * 1024.0), 1) << " MB | "
               << juce::String ((juce::int64) (counts->late.load() - lateBefore)) << " |\n";
    }

    MESSAGE (report);
}

TEST_CASE ("Benchmark: the Reverb's Impulse space, a 4 s stereo response at 48 kHz in blocks of 128 samples, and a response made"
           * doctest::test_suite ("benchmark") * doctest::skip())
{
    // Its convolution at no latency (devices/dsp/StagedConvolution.h), in the layout of the longest response (10 s), playing a
    // stereo response of 4 s (Reverse, of 4 s): 20 s of noise timed after a warm-up of the response's length, each block on
    // its own, for the mean and the worst; and the response made, off the audio thread, as a Decay turned makes one.
    constexpr double rate = 48000.0;
    constexpr int block = 128;
    const auto layout = dev::dsp::StagedConvolution::makeLayout ((int) (dev::impulse::longestSeconds * rate) + 1);
    const auto shape = dev::impulse::makeShape (dev::impulse::Source::reverse, 4.0, rate);
    const std::array<const float*, 2> sides { shape.sides[0].data(), shape.sides[1].data() };
    std::unique_ptr<dev::dsp::StagedConvolution::Response> response;
    const auto made = millisecondsOf (
        [&] { response = dev::dsp::StagedConvolution::makeResponse (layout, std::span (sides.data(), 2), shape.getLength()); });
    const auto convolution = std::make_unique<dev::dsp::StagedConvolution>();
    convolution->prepare (layout);
    convolution->setPlayed (response.get());
    juce::AudioBuffer<float> buffer (2, block);
    juce::Random random (7);
    const int warmUp = juce::roundToInt (4.0 * rate / block), numBlocks = juce::roundToInt (20.0 * rate / block);
    auto total = 0.0, worst = 0.0;
    std::vector<double> times;
    times.reserve ((size_t) numBlocks);

    for (int b = 0; b < warmUp + numBlocks; ++b)
    {
        for (int channel = 0; channel < 2; ++channel)
            for (int i = 0; i < block; ++i)
                buffer.setSample (channel, i, (random.nextFloat() - 0.5f) * 0.5f);

        const auto start = std::chrono::steady_clock::now();
        convolution->process (buffer.getArrayOfReadPointers(), buffer.getArrayOfWritePointers(), 2, block);
        const auto seconds = std::chrono::duration<double> (std::chrono::steady_clock::now() - start).count();

        if (b >= warmUp)
        {
            total += seconds;
            worst = std::max (worst, seconds);
            times.push_back (seconds);
        }
    }

    // Beside the worst, the block that only one in a thousand is slower than: what the work's spread gives, where the worst
    // is also what the system took from the thread (on a quiet machine the worst of a run's 7,500 blocks took 2.6 to 3.6
    // times the mean, 0.4 ms at most), so the check is of that block.
    std::sort (times.begin(), times.end());
    const auto mean = total / numBlocks;
    const auto rare = times[(size_t) ((double) (times.size() - 1) * 0.999)];
    const auto percent = 100.0 * total / (numBlocks * block / rate);
    MESSAGE ("\n| 4 s stereo response, 48 kHz, blocks of 128 | |\n|---|---|\n| % of a core | "
             << juce::String (percent, 2) << " |\n| worst block against the mean | " << juce::String (worst / mean, 2)
             << " |\n| one block in a thousand against the mean | " << juce::String (rare / mean, 2) << " |\n| the response made | "
             << milliseconds (made, 1) << " |\n");
    CHECK (percent < 10.0);    // in windows-profile
    CHECK (rare < 3.0 * mean); // in windows-profile, on a quiet machine
}

TEST_CASE ("Benchmark: the Amp's captures, each of its library's example models at 48 and 44.1 kHz in blocks of 128 samples, and a model "
           "made, of the heaviest captures it plays too"
           * doctest::test_suite ("benchmark") * doctest::skip())
{
    // A capture is nearly all that an Amp costs, and its network says how much. Each plays 20 s of noise as it does live, its
    // model made off the audio thread first: at 48 kHz, which the examples were made at, and at 44.1 kHz, where the sound goes
    // to the capture's rate and back (devices/amp/RateMatch.h). And a model made and warmed up, as one is for a capture loaded
    // and for a render that starts; this of files made to ask for nearly all the warming up that the Amp lets one ask for
    // (devices/amp/CaptureFile.cpp), each in a way of its own: matrices, long convolutions and activations.
    constexpr int block = 128;
    constexpr double seconds = 20.0;
    const auto values = phazite::test::probe::getDefaultValues (dev::Amp::info);
    auto files = juce::File (juce::String (PHAZITE_NAM_EXAMPLES)).findChildFiles (juce::File::findFiles, false, "*.nam");
    files.sort();
    juce::String report ("\n| Capture | % of a core at 48 kHz | At 44.1 kHz | Latency there | A model made |\n|---|---|---|---|---|\n");

    for (const auto& file : files)
    {
        CAPTURE (file.getFileName());
        const auto capture = phazite::decodeCapture (file).capture;
        REQUIRE (capture != nullptr);
        std::unique_ptr<dev::amp::Model> model;
        const auto made = millisecondsOf ([&] { model = capture->makeModel(); });
        REQUIRE (model != nullptr);
        report << "| " << file.getFileNameWithoutExtension();
        auto latency = 0.0;

        for (const auto rate : { 48000.0, 44100.0 })
        {
            const auto amp = std::make_unique<dev::Amp>();
            amp->setCapture (capture);
            amp->prepare (rate, block);
            const auto noise = phazite::test::probe::makeNoise ((int) (seconds * rate), 7, 0.25f);
            REQUIRE (phazite::test::runTimersUntil (
                [&]
                {
                    amp->releaseUnused();
                    auto start = phazite::test::probe::getPart (noise, 0, block);
                    phazite::test::playAmp (*amp, values, start, block, false);
                    return amp->getCaptureStage().isSettled();
                }));

            auto sound = noise;
            const auto took = millisecondsOf ([&] { phazite::test::playAmp (*amp, values, sound, block, false); });
            REQUIRE (phazite::test::probe::getPeak (sound) > 0.0);
            report << " | " << juce::String (took / 10.0 / seconds, 2); // milliseconds of so many seconds, in percent
            latency = 1000.0 * amp->getLatencySamples() / rate;
        }

        report << " | " << milliseconds (latency, 1) << " | " << milliseconds (made, 1) << " |\n";
    }

    const std::pair<const char*, juce::String> heaviest[] {
        { "Two LSTM layers of 90 cells",
          phazite::test::makeCaptureText ("LSTM", "{ \"num_layers\": 2, \"hidden_size\": 90, \"input_size\": 1 }", 98731) },
        { "20 layers of 64 channels, 3 taps 320 samples apart",
          phazite::test::makeLayersText ({ .count = 20, .channels = 64, .kernel = 3, .spacing = 320 }) },
        { "64 layers of 128 channels, each channel alone",
          phazite::test::makeLayersText ({ .count = 64, .channels = 128, .spacing = 120, .groups = 128 }) },
    };

    report << "\n| The heaviest | A model made |\n|---|---|\n";

    for (const auto& heavy : heaviest)
    {
        CAPTURE (heavy.first);
        const auto capture =
            phazite::decodeCapture (juce::MemoryBlock (heavy.second.toRawUTF8(), heavy.second.getNumBytesAsUTF8())).capture;
        REQUIRE (capture != nullptr);
        std::unique_ptr<dev::amp::Model> model;
        const auto made = millisecondsOf ([&] { model = capture->makeModel(); });
        REQUIRE (model != nullptr);
        report << "| " << heavy.first << " | " << milliseconds (made, 1) << " |\n";
    }

    MESSAGE (report);
}

TEST_CASE ("Benchmark: a sound file of 20 s at 192 kHz in stereo read for the Reverb and for the Sampler, as a project that plays it "
           "opens, on the message thread"
           * doctest::test_suite ("benchmark") * doctest::skip())
{
    // As SongPlayer::loadSounds() reads a device's sound when a project opens (model/devices/internal/ReverbSound.h,
    // SamplerSound.h): the file decoded, and for the sampler its hits found and its octaves made. Each read afresh.
    phazite::test::TemporaryFolder temp;
    const auto file = temp.folder.getChildFile ("Long.wav");
    {
        constexpr double fileRate = 192000.0;
        juce::AudioBuffer<float> noise (2, (int) (20.0 * fileRate));
        juce::Random random (3);

        for (int channel = 0; channel < 2; ++channel)
            for (int i = 0; i < noise.getNumSamples(); ++i)
                noise.setSample (channel, i, (random.nextFloat() - 0.5f) * 0.5f);

        std::unique_ptr<juce::OutputStream> stream = std::make_unique<juce::FileOutputStream> (file);
        auto writer = juce::WavAudioFormat().createWriterFor (
            stream, juce::AudioFormatWriterOptions {}.withSampleRate (fileRate).withNumChannels (2).withBitsPerSample (24));
        REQUIRE (writer != nullptr);
        REQUIRE (writer->writeFromAudioSampleBuffer (noise, 0, noise.getNumSamples()));
    }

    std::shared_ptr<const dev::impulse::Sound> reverbSound;
    std::shared_ptr<const dev::Sampler::Sound> samplerSound;
    const auto forReverb = millisecondsOf ([&] { reverbSound = phazite::decodeImpulseSound (file); });
    const auto forSampler = millisecondsOf ([&] { samplerSound = phazite::readSampleSound (file); });
    REQUIRE (reverbSound != nullptr);
    REQUIRE (samplerSound != nullptr);
    MESSAGE ("For the Reverb: " << milliseconds (forReverb, 0) << "; for the Sampler: " << milliseconds (forSampler, 0));
}

TEST_CASE ("Benchmark: a sound made ready for the sampler as it loads, a minute of it in stereo" * doctest::test_suite ("benchmark")
           * doctest::skip())
{
    // Noise with a hit every half second, at 48 kHz: where its hits begin found, then its octaves made.
    dev::Sampler::Sound sound;
    sound.audio.setSize (2, (int) (60.0 * benchRate));
    juce::Random random (7);

    for (int channel = 0; channel < 2; ++channel)
        for (int i = 0; i < sound.audio.getNumSamples(); ++i)
            sound.audio.setSample (channel, i, (random.nextFloat() - 0.5f) * (i % 24000 < 2400 ? 1.0f : 0.05f));

    const auto hits = millisecondsOf ([&] { sound.onsets = dev::detectOnsets (sound.audio, benchRate); });
    const auto octaves = millisecondsOf ([&] { dev::Sampler::makeOctaves (sound); });
    CHECK (sound.onsets.size() > 1);
    MESSAGE ("Its hits found: " << milliseconds (hits, 1) << "; its octaves made: " << milliseconds (octaves, 1));
}

TEST_CASE ("Benchmark: a wavetable of 256 frames made, as a sound file of Serum's becomes one" * doctest::test_suite ("benchmark")
           * doctest::skip())
{
    // The reviewer's finding 2 (2026-11-15).
    // 256 frames of 2048 samples, each a saw of its own phases (all 1024 harmonics), read back as a table: its 21 levels a
    // frame, and what its warps leave off centre (Wavetable::getArea(), getBentMean()). The best of three.
    std::vector<float> sound ((size_t) (256 * dev::Wavetable::frameSize));

    for (size_t i = 0; i < sound.size(); ++i)
    {
        const auto frame = (double) (i / (size_t) dev::Wavetable::frameSize);
        const auto t = (double) (i % (size_t) dev::Wavetable::frameSize) / dev::Wavetable::frameSize;
        sound[i] = (float) (std::fmod (t + 0.37 * frame / 256.0, 1.0) * 2.0 - 1.0);
    }

    auto best = 1.0e9;

    for (int run = 0; run < 3; ++run)
    {
        std::shared_ptr<const dev::Wavetable> table;
        best = std::min (best, millisecondsOf ([&] { table = dev::Wavetable::fromSound ("Bench", sound); }));
        REQUIRE (table->getNumFrames() == 256);
    }

    MESSAGE ("A table of 256 frames made: " << milliseconds (best, 1));
}

TEST_CASE ("Benchmark: an analyzer's work on a second of sound, as an EQ's editor shows it" * doctest::test_suite ("benchmark")
           * doctest::skip())
{
    // The spectrum of a device's sound (devices/core/Spectrum.h), worked out on the message thread while an editor shows it:
    // ten seconds of noise taken in as the display's refreshes take it, each refresh showing it and reading the curve's
    // levels as a paint does, a point every 2 pixels across a 600-pixel graph from 20 Hz to 20 kHz.
    for (const auto rate : { 48000.0, 96000.0 })
    {
        dev::Spectrum spectrum;
        spectrum.setSampleRate (rate);
        std::vector<float> sound ((size_t) (10.0 * rate));
        juce::Random random (11);

        for (auto& sample : sound)
            sample = random.nextFloat() - 0.5f;

        const auto perRefresh = (int) (rate / 30.0);
        auto levels = 0.0f;
        const auto ms = millisecondsOf (
            [&]
            {
                for (size_t at = 0; at + (size_t) perRefresh <= sound.size(); at += (size_t) perRefresh)
                {
                    spectrum.add (sound.data() + at, perRefresh);
                    spectrum.update (1.3f);

                    for (int x = 0; x < 600; x += 2)
                        levels += spectrum.getLevelOver (20.0 * std::pow (1000.0, x / 600.0), 20.0 * std::pow (1000.0, (x + 2) / 600.0));
                }
            });

        CHECK (levels < 0.0f);
        MESSAGE ("At " << (int) rate << " Hz: " << milliseconds (ms / 10.0) << " a second of sound, " << juce::String (ms / 100.0, 2)
                       << "% of a core");
    }
}

TEST_CASE ("Benchmark: a live note's way through Phazite's engine" * doctest::test_suite ("benchmark") * doctest::skip())
{
    auto& audio = phazite::getAudioIO (phazite::test::getEngineContext());
    HostedDevice device;

    // A project, as the app plays it, through Phazite's engine.
    auto song = phazite::createSong();
    phazite::ProjectContext context { phazite::test::getEngineContext() };
    phazite::setSong (context, song.get());
    const auto tracks = phazite::ensureTracks (*song, 2);
    addDevice (*song, tracks[0], dev::Synth::typeID);
    phazite::routeLiveMidiInput (*song);
    REQUIRE (phazite::getLiveMidiTrack (*song) == tracks[0]);
    phazite::test::settle (500);

    // Silence first, then a note played between two blocks, as the computer keyboard plays one. The engine's clock held, so
    // that the note comes in as the last block started: the engine places a live note as far into the next block as it came
    // after the last one started (LiveInput::take()), and on the wall clock that was however long the test took
    // between the two, some tens of samples that differed from note to note (70 alone and 115 with the limiter switched
    // off, on 2026-11-16, for the same 0 samples of delay). Held, what is measured is the engine's delay alone.
    const phazite::test::HeldClock clock;
    juce::String report ("\n");
    const auto playNote = [&] (const juce::String& what)
    {
        device.process (50);
        audio.playLive (juce::MidiMessage::noteOn (1, 60, (juce::uint8) 100));
        const auto samples = device.samplesToFirstSound();
        audio.playLive (juce::MidiMessage::noteOff (1, 60));
        device.process (200);
        report << what << ": heard "
               << (samples < 0 ? juce::String ("never")
                               : juce::String (samples) + " samples (" + milliseconds (samples * 1000.0 / benchRate) + ")")
               << " after the next block starts\n";
        return samples;
    };

    const auto alone = playNote ("A synth on a track");

    // A limiter on another track: delay compensation holds back the track played too.
    const auto limiter = addDevice (*song, tracks[1], dev::Limiter::typeID);
    phazite::test::settle (500);
    const auto withLimiter = playNote ("With a limiter on another track");

    // Switched off, the limiter delays nothing: the plan lines the tracks up without its latency (SongPlayer::addDevices()).
    phazite::setDeviceOn (*song, limiter, false);
    phazite::test::settle (500);
    const auto switchedOff = playNote ("With that limiter switched off");
    phazite::setDeviceOn (*song, limiter, true);

    // A limiter on the master too.
    addDevice (*song, phazite::getMasterID (*song), dev::Limiter::typeID);
    phazite::test::settle (500);
    const auto onMasterToo = playNote ("With a limiter on the master too");

    // Delays the engine adds, exact whatever the machine: a limiter's latency for each limiter the note goes through or is
    // lined up with, none for one switched off.
    dev::Limiter limiterAlone;
    limiterAlone.prepare (benchRate, benchBlock);
    const auto latency = limiterAlone.getLatencySamples();

    // The note's own track is already as late as its instrument (the Synth's 5 samples, its Quality's): lined up with the
    // limiter's track, it is held back by the rest.
    dev::Synth synthAlone;
    synthAlone.prepare (benchRate, benchBlock);
    const auto own = synthAlone.getLatencySamples();
    CHECK (alone >= 0);
    CHECK (switchedOff == alone);
    CHECK (withLimiter - alone == latency - own);
    CHECK (onMasterToo - alone == 2 * latency - own);
    MESSAGE (report);
    phazite::setSong (context, nullptr);
}

TEST_CASE ("Benchmark: a project's CPU, stopped and playing" * doctest::test_suite ("benchmark") * doctest::skip())
{
    HostedDevice device;

    enum class Kind
    {
        empty,
        synths,
        mutedSynths,
        drums
    };

    const auto makeSong = [] (int numTracks, Kind kind)
    {
        auto song = phazite::createSong();

        for (const auto track : phazite::ensureTracks (*song, numTracks))
        {
            if (kind == Kind::empty)
                continue;

            // A drum sampler with all its pads' parameters: a beat of a kick, a snare and sixteenth hats, the hats choking.
            if (kind == Kind::drums)
            {
                addDevice (*song, track, dev::DrumSampler::typeID);
                const auto clip =
                    phazite::test::addMidiClip (*song, track, { phazite::BeatPosition(), phazite::BeatPosition::fromBeats (32.0) }, "Beat");

                for (int sixteenth = 0; sixteenth < 128; ++sixteenth)
                {
                    const auto at = phazite::BeatPosition::fromBeats (sixteenth * 0.25);
                    const auto length = phazite::BeatDuration::fromBeats (0.2);
                    phazite::test::addMidiNote (*song, clip, sixteenth % 8 == 6 ? 46 : 42, at, length, 90);

                    if (sixteenth % 4 == 0)
                        phazite::test::addMidiNote (*song, clip, sixteenth % 8 == 0 ? 36 : 38, at, length, 110);
                }

                continue;
            }

            // Muted, a track plays on, its channel silencing it (known bug 78): it costs what it costs heard.
            if (kind == Kind::mutedSynths)
                phazite::setTrackMuted (*song, track, true);

            for (const auto* type : { dev::Synth::typeID, dev::Equalizer::typeID, dev::Compressor::typeID, dev::Reverb::typeID })
                addDevice (*song, track, type);

            // A chord on every beat for 32 beats.
            const auto clip =
                phazite::test::addMidiClip (*song, track, { phazite::BeatPosition(), phazite::BeatPosition::fromBeats (32.0) }, "Chords");

            for (int beat = 0; beat < 32; ++beat)
                for (int note : { 48, 52, 55, 59 })
                    phazite::test::addMidiNote (*song, clip, note, phazite::BeatPosition::fromBeats (beat),
                                                phazite::BeatDuration::fromBeats (0.9), 100);
        }

        return song;
    };

    // Each a project, as the app plays it through Phazite's engine, on one thread and then on four.
    auto& playing = phazite::getPlaybackHost (phazite::test::getEngineContext()).getEngine();
    const auto threads = playing.getNumThreads();
    juce::String report (
        "\n| Project | Threads | Stopped | Playing | The process's CPU playing, a block each block's length (% of a core) |\n"
        "|---|---|---|---|---|\n");

    // The whole process's CPU while blocks come as an audio device brings them, one each block's length: what threads
    // that wait for the next block cost meanwhile.
    const auto processCpuInRealTime = [&device] (int count)
    {
        const auto period = std::chrono::duration_cast<std::chrono::steady_clock::duration> (
            std::chrono::duration<double> (HostedDevice::blockSize / HostedDevice::sampleRate));
        auto next = std::chrono::steady_clock::now();
        const auto start = next;
        const auto cpuBefore = phazite::test::getProcessCpuSeconds();

        for (int block = 0; block < count; ++block)
        {
            next += period;
            device.process (1, {}, 0);
            std::this_thread::sleep_until (next);
        }

        const auto seconds = std::chrono::duration<double> (std::chrono::steady_clock::now() - start).count();
        return 100.0 * (phazite::test::getProcessCpuSeconds() - cpuBefore) / seconds;
    };

    for (const auto& [numTracks, kind] :
         { std::pair (20, Kind::empty), std::pair (20, Kind::synths), std::pair (20, Kind::mutedSynths), std::pair (20, Kind::drums) })
    {
        for (const auto numThreads : { 1, 4 })
        {
            playing.setNumThreads (numThreads); // while no block plays
            auto song = makeSong (numTracks, kind);
            phazite::ProjectContext context { phazite::test::getEngineContext() };
            phazite::setSong (context, song.get());
            phazite::routeLiveMidiInput (*song);
            phazite::test::settle (800);
            const auto stopped = device.percentOfRealTime (500);
            phazite::playOrStop (*song);
            phazite::test::settle (500);
            const auto played = device.percentOfRealTime (500);
            const auto processCpu = processCpuInRealTime (400);
            phazite::stopAndReturn (*song);
            phazite::test::settle (300);
            report << "| " << numTracks << (kind == Kind::mutedSynths ? " muted" : "")
                   << (kind == Kind::synths || kind == Kind::mutedSynths ? " tracks, each a synth, an EQ, a compressor and a reverb, chords"
                       : kind == Kind::drums                             ? " tracks, each a drum sampler, a beat"
                                                                         : " empty tracks")
                   << " | " << numThreads << " | " << juce::String (stopped, 2) << " % | " << juce::String (played, 2) << " % | "
                   << juce::String (processCpu, 1) << " % |\n";
            phazite::setSong (context, nullptr);
            song = nullptr;
            phazite::test::settle (300);
        }
    }

    // 20 tracks, each a plug-in synth in a helper (the tests' stand-in, all its instances in one helper, each with an audio
    // thread of its own), chords: what the round trips to helpers cost a project.
    {
        phazite::test::SandboxedPlugins sandboxed;

        for (const auto numThreads : { 1, 4 })
        {
            playing.setNumThreads (numThreads);
            phazite::test::TestSong song;

            for (int i = 0; i < 20; ++i)
            {
                const auto track = i == 0 ? song.firstTrack : song.addTrack ("Synth " + juce::String (i + 1));
                song.setInstrument (track, "PhaziteTestSynth");
                const auto clip = song.addMidiClip (track, 0.0, 32.0);

                for (int beat = 0; beat < 32; ++beat)
                    song.addChord (clip, { 48, 52, 55, 59 }, beat, 0.9);
            }

            phazite::test::settle (800);
            const auto stopped = device.percentOfRealTime (500);
            song.run ("transport.playStop");
            phazite::test::settle (500);
            const auto played = device.percentOfRealTime (500);
            const auto processCpu = processCpuInRealTime (400);
            song.run ("transport.playStop");
            phazite::test::settle (300);
            report << "| 20 tracks, each a plug-in synth in a helper (the tests' stand-in), chords | " << numThreads << " | "
                   << juce::String (stopped, 2) << " % | " << juce::String (played, 2) << " % | " << juce::String (processCpu, 1)
                   << " % |\n";
        }
    }

    playing.setNumThreads (threads);

    MESSAGE (report);
}

TEST_CASE ("Benchmark: a song of 100 tracks, its blocks at 128 and 512 samples, its plan and an edit" * doctest::test_suite ("benchmark")
           * doctest::skip())
{
    // The engine's scale (docs/performance.md): the benchmark song (BenchmarkSong.h) of 100 tracks, each an instrument
    // playing all the way, an EQ and a compressor (and a saturator or a chorus on some), sends to a reverb and a delay on
    // tracks of their own, buses of ten with a compressor each, automation on a quarter of the faders and on every Synth's
    // cutoff. Its blocks played one after another on the calling thread as the audio device's thread plays them, at 48 kHz,
    // each block's time as a share of its length (100 % = a dropout); its plan's compile, and the message thread's work for
    // an edit (the model, the session's new plan; no window is open, so no view's work is in it).
    phazite::test::TestSong s;
    const auto built = phazite::test::buildBenchmarkSong (s, 100, 64.0);
    auto* open = phazite::findSong (s.context);
    REQUIRE (open != nullptr);
    auto& song = *open;
    REQUIRE (s.getProject().save().wasOk());

    auto& engine = phazite::getPlaybackHost (phazite::test::getEngineContext()).getEngine();
    const auto threads = engine.getNumThreads();
    juce::String report ("\n| 100 tracks, 48 kHz | Threads | Render ahead | Stopped: mean / 99th percentile / most | Playing: mean / 99th "
                         "percentile / most |\n|---|---|---|---|---|\n");

    const auto shares = [] (const std::vector<double>& times, int block)
    {
        const auto length = block / benchRate;
        return juce::String (100.0 * phazite::test::meanOf (times) / length, 1) + " / "
               + juce::String (100.0 * phazite::test::percentileOf (times, 0.99) / length, 1) + " / "
               + juce::String (100.0 * phazite::test::percentileOf (times, 1.0) / length, 1) + " %";
    };

    for (const auto block : { 128, 512 })
    {
        phazite::test::EnginePlayback device (phazite::test::EnginePlayback::Input::silence,
                                              phazite::test::EnginePlayback::Timing::realTime, benchRate, block);
        const auto count = (int) (10.0 * benchRate / block); // ten seconds

        for (const auto numThreads : { 1, 4, 8 })
        {
            // Render ahead off and on in turns, three of each, so that what the machine does meanwhile falls on both alike;
            // on one thread no worker plays ahead, so it is measured off alone.
            for (int turn = 0; turn < (numThreads == 1 ? 1 : 6); ++turn)
            {
                const auto ahead = turn % 2 == 1;
                engine.setNumThreads (numThreads); // while no block plays
                engine.setRenderAhead (ahead);
                phazite::test::timeEngineBlocks (100, block);
                const auto stopped = phazite::test::timeEngineBlocks (count, block);
                phazite::playOrStop (song);
                phazite::test::timeEngineBlocks (100, block);
                const auto playing = phazite::test::timeEngineBlocks (count, block);
                phazite::stopAndReturn (song);
                report << "| Blocks of " << block << " samples (" << milliseconds (block * 1000.0 / benchRate) << ") | " << numThreads
                       << " | " << (ahead ? "on" : "off") << " | " << shares (stopped, block) << " | " << shares (playing, block) << " |\n";
            }
        }
    }

    engine.setRenderAhead (false);
    engine.setNumThreads (threads);

    // The message thread's work.
    auto* session = phazite::findPlayingSession (song);
    REQUIRE (session != nullptr);
    std::vector<double> compiles, notes, moves;

    for (int i = 0; i < 20; ++i)
    {
        compiles.push_back (millisecondsOf ([session] { session->update(); }));
        notes.push_back (millisecondsOf (
            [&]
            {
                phazite::addNote (s.context, built.clips[(size_t) i], 72, phazite::BeatPosition::fromBeats (2.5),
                                  phazite::BeatDuration::fromBeats (0.25), 100);
                phazite::test::dispatchPendingMessages();
            }));
        moves.push_back (millisecondsOf (
            [&]
            {
                phazite::moveClip (s.context, built.clips[(size_t) i], phazite::BeatPosition::fromBeats (1.0), built.tracks[(size_t) i]);
                phazite::test::dispatchPendingMessages();
            }));
    }

    // A whole compile, as a render's player makes it (every device made, and every value read).
    std::vector<double> whole;

    for (int i = 0; i < 5; ++i)
        whole.push_back (millisecondsOf ([&song] { phazite::SongPlayer (song).compile (benchRate, 512, std::nullopt); }));

    // A note added after every track's height changed (view state, which no plan holds): the note's plan reads no device's
    // values (known bug 145's review: each such change marked its channel, whose devices the next edit read again).
    std::vector<double> afterView;

    for (int i = 0; i < 5; ++i)
    {
        for (const auto track : built.tracks)
            phazite::setSavedTrackHeight (song, track, 60 + 10 * (i % 2));

        afterView.push_back (millisecondsOf (
            [&]
            {
                phazite::addNote (s.context, built.clips[(size_t) i], 74, phazite::BeatPosition::fromBeats (3.5),
                                  phazite::BeatDuration::fromBeats (0.25), 100);
                phazite::test::dispatchPendingMessages();
            }));
    }

    report << "\n| 100 tracks, the message thread | Median | Most |\n|---|---|---|\n";
    report << "| The plan's compile, given to the engine | " << milliseconds (phazite::test::percentileOf (compiles, 0.5)) << " | "
           << milliseconds (phazite::test::percentileOf (compiles, 1.0)) << " |\n";
    report << "| A whole compile, as a render's | " << milliseconds (phazite::test::percentileOf (whole, 0.5)) << " | "
           << milliseconds (phazite::test::percentileOf (whole, 1.0)) << " |\n";
    report << "| A note added, with its new plan | " << milliseconds (phazite::test::percentileOf (notes, 0.5)) << " | "
           << milliseconds (phazite::test::percentileOf (notes, 1.0)) << " |\n";
    report << "| A clip moved, with its new plan | " << milliseconds (phazite::test::percentileOf (moves, 0.5)) << " | "
           << milliseconds (phazite::test::percentileOf (moves, 1.0)) << " |\n";
    report << "| A note added after every track's height changed | " << milliseconds (phazite::test::percentileOf (afterView, 0.5)) << " | "
           << milliseconds (phazite::test::percentileOf (afterView, 1.0)) << " |\n";
    report << "| Save, after the song played and was edited | "
           << milliseconds (millisecondsOf ([&] { REQUIRE (s.getProject().save().wasOk()); }), 1) << " |  |\n";
    report << "| Save again, nothing changed | " << milliseconds (millisecondsOf ([&] { REQUIRE (s.getProject().save().wasOk()); }), 1)
           << " |  |\n";
    report << "\nThe project's file: " << juce::String (s.getProject().getFile().getSize() / 1024) << " KB\n";
    MESSAGE (report);
}

namespace
{
// A song's blocks of so many samples, at 48 kHz, played on so many threads both ways: back to back on the calling thread (10
// seconds of the song) and as an audio device asks for them (timeEngineBlocksLive(): on a thread at the priority of the
// engine's workers, each block at its time, 20 seconds). Each block's time as a share of its length, mean / 99th
// percentile / most; and of those at their times, how many took longer than the block's length, and how many ended after
// the next block was due (which counts those a late one made late too). Spinning until each block's time keeps that
// thread's core clocked up, and nothing else runs on the message thread meanwhile (no window, no timers): the figures at
// their times are kinder than what an audio device's thread meets.
juce::String timeBlocksBothWays (phazite::Song& song, int block, int numThreads, std::optional<bool> renderAhead = std::nullopt,
                                 phazite::TrackID playedLive = {})
{
    const auto length = block / benchRate;
    auto& engine = phazite::getPlaybackHost (phazite::test::getEngineContext()).getEngine();
    phazite::test::EnginePlayback device (phazite::test::EnginePlayback::Input::silence, phazite::test::EnginePlayback::Timing::realTime,
                                          benchRate, block);
    engine.setNumThreads (numThreads);
    engine.setRenderAhead (renderAhead.value_or (false));
    phazite::playOrStop (song);

    // A track played live, as live MIDI plays it: the track it goes to, and while the blocks play at their times, a note
    // every 40 ms from the calling thread, each held for 20 ms.
    std::function<void (int)> playing;

    if (playedLive.isValid())
    {
        REQUIRE (phazite::setLiveMidiTrack (song, playedLive));
        playing = [] (int times)
        {
            auto& io = phazite::getAudioIO (phazite::test::getEngineContext());
            const auto pitch = 60 + (times / 2) % 12;
            io.playLive (times % 2 == 0 ? juce::MidiMessage::noteOn (1, pitch, (juce::uint8) 100) : juce::MidiMessage::noteOff (1, pitch));
        };
    }

    phazite::test::timeEngineBlocks (100, block);
    const auto backToBack = phazite::test::timeEngineBlocks ((int) (10.0 * benchRate / block), block);
    const auto atTheirTimes = phazite::test::timeEngineBlocksLive ((int) (20.0 * benchRate / block), block, benchRate, playing);
    phazite::stopAndReturn (song);
    engine.setRenderAhead (false);

    const auto shares = [length] (const std::vector<double>& times)
    {
        return juce::String (100.0 * phazite::test::meanOf (times) / length, 1) + " / "
               + juce::String (100.0 * phazite::test::percentileOf (times, 0.99) / length, 1) + " / "
               + juce::String (100.0 * phazite::test::percentileOf (times, 1.0) / length, 1) + " %";
    };

    const auto over =
        std::count_if (atTheirTimes.times.begin(), atTheirTimes.times.end(), [length] (double time) { return time > length; });
    const auto ahead = (renderAhead.has_value() ? juce::String (*renderAhead ? ", on" : ", off") : juce::String())
                       + (playedLive.isValid() ? ", a track played live" : "");
    return "| " + juce::String (block) + ahead + " | " + juce::String (numThreads) + " | " + shares (backToBack) + " | "
           + shares (atTheirTimes.times) + " | " + juce::String ((int) over) + " of " + juce::String ((int) atTheirTimes.times.size())
           + " | " + juce::String (atTheirTimes.late) + " |\n";
}

const char* const bothWaysHeader =
    " | Threads | Back to back: mean / 99th percentile / most | At their times: mean / 99th percentile / most "
    "| Over the block's length | Ended after the next was due |\n|---|---|---|---|---|---|\n";
} // namespace

TEST_CASE ("Benchmark: a song of 100 tracks as an audio device plays it, blocks of 128 and 512 samples at their times"
           * doctest::test_suite ("benchmark") * doctest::skip())
{
    // Whether 100 busy tracks play at 128 samples on eight threads, and at 512 on four, with no block over its length (and
    // how close four threads come at 128): the benchmark song of 100 tracks (as above), its blocks played back to back and
    // as an audio device asks for them (timeBlocksBothWays()).
    phazite::test::TestSong s;
    phazite::test::buildBenchmarkSong (s, 100, 64.0);
    auto* open = phazite::findSong (s.context);
    REQUIRE (open != nullptr);
    auto& engine = phazite::getPlaybackHost (phazite::test::getEngineContext()).getEngine();
    const auto threads = engine.getNumThreads();
    juce::String report ("\n| 100 tracks, blocks of (samples), render ahead");
    report << bothWaysHeader;

    // Render ahead off and on in turns, three of each, so that what the machine does meanwhile falls on both alike.
    for (const auto block : { 128, 512 })
        for (const auto numThreads : { 4, 8 })
            for (int turn = 0; turn < 6; ++turn)
                report << timeBlocksBothWays (*open, block, numThreads, turn % 2 == 1);

    engine.setNumThreads (threads);
    MESSAGE (report);
}

TEST_CASE ("Benchmark: a song of 100 tracks as an audio device plays it, its first synth played live, blocks of 128 samples on "
           "four threads"
           * doctest::test_suite ("benchmark") * doctest::skip())
{
    // Render-ahead's check: the song of 100 tracks (as above), its first track's Synth played live (the track live MIDI goes
    // to, and notes from the benchmark's thread as the blocks play), at 128 samples on four threads, with no block over its
    // length at their times; render ahead off and on in turns, three of each.
    phazite::test::TestSong s;
    const auto built = phazite::test::buildBenchmarkSong (s, 100, 64.0);
    auto* open = phazite::findSong (s.context);
    REQUIRE (open != nullptr);
    auto& engine = phazite::getPlaybackHost (phazite::test::getEngineContext()).getEngine();
    const auto threads = engine.getNumThreads();
    juce::String report ("\n| 100 tracks, blocks of (samples), render ahead");
    report << bothWaysHeader;

    for (int turn = 0; turn < 6; ++turn)
        report << timeBlocksBothWays (*open, 128, 4, turn % 2 == 1, built.tracks.front());

    engine.setNumThreads (threads);
    MESSAGE (report);
}

TEST_CASE ("Benchmark: a key track ducking 40 others, blocks of 128 samples at their times" * doctest::test_suite ("benchmark")
           * doctest::skip())
{
    // A key track that 40 others' compressors listen to (buildDuckedSong()): at each block's start the key alone can play,
    // and the 40 become ready together after it, which the threads that wait for work meanwhile must come back for.
    phazite::test::TestSong s;
    phazite::test::buildDuckedSong (s, 40, 64.0);
    auto* open = phazite::findSong (s.context);
    REQUIRE (open != nullptr);
    auto& engine = phazite::getPlaybackHost (phazite::test::getEngineContext()).getEngine();
    const auto threads = engine.getNumThreads();
    juce::String report ("\n| A key and 40 tracks it ducks, blocks of (samples)");
    report << bothWaysHeader;

    for (const auto numThreads : { 4, 8 })
        report << timeBlocksBothWays (*open, 128, numThreads);

    engine.setNumThreads (threads);
    MESSAGE (report);
}

TEST_CASE ("Benchmark: where a song of 100 tracks' time goes, by device and by step, on one thread" * doctest::test_suite ("benchmark")
           * doctest::skip())
{
    // The benchmark song of 100 tracks (as above) playing in blocks of 128 samples on one thread, which a SamplingProfile
    // samples every half millisecond until 20,500 of its samples fall inside the engine's block (Engine::process()), after
    // 200 blocks to warm up: each device's process() with what it calls (its whole cost), and the steps that take the most of
    // their own time, devices' and the engine's alike. On one thread every strip plays on the calling thread, so the profile
    // holds the whole block, and what threads spend waiting for each other is none of it.
    if (! phazite::test::SamplingProfile::canSample())
    {
        MESSAGE ("No samples are taken in this build (only on Windows on x64, without AddressSanitizer): nothing measured.");
        return;
    }

    phazite::test::TestSong s;
    phazite::test::buildBenchmarkSong (s, 100, 64.0);
    auto* open = phazite::findSong (s.context);
    REQUIRE (open != nullptr);
    auto& engine = phazite::getPlaybackHost (phazite::test::getEngineContext()).getEngine();
    const auto threads = engine.getNumThreads();
    constexpr int block = 128, wanted = 20500, room = 60000;
    phazite::test::EnginePlayback device (phazite::test::EnginePlayback::Input::silence, phazite::test::EnginePlayback::Timing::realTime,
                                          benchRate, block);
    engine.setNumThreads (1);
    phazite::playOrStop (*open);
    phazite::test::timeEngineBlocks (200, block);

    juce::AudioBuffer<float> output (2, block), input (2, block);
    input.clear();
    const float* inputs[] = { input.getReadPointer (0), input.getReadPointer (1) };
    float* outputs[] = { output.getWritePointer (0), output.getWritePointer (1) };
    phazite::test::SamplingProfile profile (room, 500.0);
    profile.start();
    const auto started = std::chrono::steady_clock::now();

    while (profile.getSamplesMarked() < wanted && profile.getSamplesTaken() < room)
    {
        profile.markInside (true);
        engine.process (inputs, 2, outputs, 2, block);
        profile.markInside (false);

        if (std::chrono::duration<double> (std::chrono::steady_clock::now() - started).count() * 1000.0 > phazite::test::hangTimeout)
            break;
    }

    profile.stop();
    phazite::stopAndReturn (*open);
    engine.setNumThreads (threads);
    const auto result = profile.resolve ("phazite::engine::Engine::process");
    CHECK (result.inside >= 20000);

    juce::String report;
    report << "\n"
           << result.samples << " samples, " << result.inside << " inside the engine's block.\n\n"
           << "| A process() of the devices, with what it calls (a part's, such as a filter's, is inside its device's too) | Inside "
              "|\n|---|---|\n";

    for (const auto& step : result.steps)
        if (juce::String (step.name).startsWith ("phazite::devices::") && juce::String (step.name).endsWith ("::process"))
            report << "| " << stepName (step.name) << " | " << juce::String (shareOf (step.inside, result.inside), 1) << " % |\n";

    report << "\n| Step (1 % or more of its own) | Self | Inside |\n|---|---|---|\n";

    for (const auto& step : result.steps)
        if (shareOf (step.self, result.inside) >= 1.0)
            report << "| " << stepName (step.name) << " | " << juce::String (shareOf (step.self, result.inside), 1) << " % | "
                   << juce::String (shareOf (step.inside, result.inside), 1) << " % |\n";

    report << "\n| The engine's own steps (phazite::engine::), 2 % or more inside | Self | Inside |\n|---|---|---|\n";

    for (const auto& step : result.steps)
        if (juce::String (step.name).startsWith ("phazite::engine::") && shareOf (step.inside, result.inside) >= 2.0)
            report << "| " << juce::String (step.name).replace ("phazite::engine::", "") << " | "
                   << juce::String (shareOf (step.self, result.inside), 1) << " % | "
                   << juce::String (shareOf (step.inside, result.inside), 1) << " % |\n";

    MESSAGE (report);
}

TEST_CASE ("Benchmark: the versions' changes on a song of 100 tracks, the message thread's work for an edit"
           * doctest::test_suite ("benchmark") * doctest::skip())
{
    // What the versions promise (docs/design/versions-cut.md): the Versions view never stalls the window on a large song. The changes
    // since the last version are worked out on the history's thread (model/versions/internal/ChangesWorker.h): for each edit,
    // what the message thread does as the badge and the view ask for them (the song's state taken and handed over), how long
    // until they are in, and, against them, the whole song compared: as trees (what a merge's preview compares), as values of
    // states that share nothing (a version read as a state), and as values of the song's state against the one the version
    // was saved from (what the history compares after the 20 edits, the parts they didn't touch shared).
    phazite::test::TestSong s;
    const auto built = phazite::test::buildBenchmarkSong (s, 100, 64.0);
    auto& song = *phazite::findSong (s.context);
    REQUIRE (phazite::test::waitForVersionHistory (s.context));
    std::optional<juce::Result> result;
    REQUIRE (phazite::saveVersion (s.context, [&result] (juce::Result r) { result = r; }));
    REQUIRE (phazite::test::dispatchMessagesUntil ([&result] { return result.has_value(); }, phazite::test::versionHistoryTimeout));
    REQUIRE (phazite::test::waitForVersionHistory (s.context));
    phazite::test::withChangesIn (s.context);
    const auto saved = phazite::getSongState (song); // as the version was saved of it
    std::vector<double> asked, inAfter, whole, wholeValues, againstSaved;

    for (int i = 0; i < 20; ++i)
    {
        phazite::addNote (s.context, built.clips[(size_t) i], 72, phazite::BeatPosition::fromBeats (2.5),
                          phazite::BeatDuration::fromBeats (0.25), 100);
        phazite::test::dispatchPendingMessages();
        asked.push_back (millisecondsOf (
            [&]
            {
                phazite::countChanges (s.context);
                phazite::getChangesSinceLastVersion (s.context);
            }));
        inAfter.push_back (millisecondsOf ([&] { phazite::test::withChangesIn (s.context); }));
    }

    // The version's song as a tree, and read again as a state that shares nothing with the song's.
    const auto versionSong = phazite::writeSongTree (*phazite::getVersionHistory (s.context)->getLastVersionState());
    const auto versionState = phazite::readSongTree (versionSong);
    const auto stateNow = phazite::getSongState (song);

    for (int i = 0; i < 5; ++i)
    {
        whole.push_back (millisecondsOf ([&] { phazite::findChanges (versionSong, phazite::test::copyWholeSong (song)); }));
        wholeValues.push_back (millisecondsOf ([&] { phazite::findChanges (versionState, stateNow); }));
        againstSaved.push_back (millisecondsOf ([&] { phazite::findChanges (saved, stateNow); }));
    }

    const auto row = [] (const std::vector<double>& times) -> juce::String
    { return milliseconds (phazite::test::percentileOf (times, 0.5)) + " | " + milliseconds (phazite::test::percentileOf (times, 1.0)); };

    juce::String report ("\n| 100 tracks, the versions' changes | Median | Most |\n|---|---|---|\n");
    report << "| The message thread's work for an edit: the song's state taken and handed over | " << row (asked) << " |\n";
    report << "| Until the changes are in, worked out on the history's thread | " << row (inAfter) << " |\n";
    report << "| The whole song compared as trees, its tree written | " << row (whole) << " |\n";
    report << "| The whole song compared as values, two states that share nothing | " << row (wholeValues) << " |\n";
    report << "| The song's state compared with the one its version was saved from, after 20 edits | " << row (againstSaved) << " |\n";
    report << "\nChanges listed: " << juce::String (phazite::countChanges (s.context)) << "\n";
    MESSAGE (report);
}

TEST_CASE ("Benchmark: a version of a song of 100 tracks saved, and saved again after one small edit" * doctest::test_suite ("benchmark")
           * doctest::skip())
{
    // What a commit spends on the history's thread cutting the song into its pieces (model/versions/internal/SongPieces.h:
    // splitSong()), cold and after one note added (the split before it kept), and a whole Save Version after one note added,
    // to its end (its pieces written, its record, the branch's). The median of 5.
    phazite::test::TestSong s;
    const auto built = phazite::test::buildBenchmarkSong (s, 100, 64.0);
    auto& song = *phazite::findSong (s.context);
    REQUIRE (phazite::test::waitForVersionHistory (s.context));

    const auto commit = [&]
    {
        std::optional<juce::Result> result;
        REQUIRE (phazite::saveVersion (s.context, [&result] (juce::Result r) { result = r; }));
        REQUIRE (phazite::test::dispatchMessagesUntil ([&result] { return result.has_value(); }, phazite::test::versionHistoryTimeout));
        REQUIRE (result->wasOk());
        REQUIRE (phazite::test::waitForVersionHistory (s.context));
    };

    const auto addOneNote = [&] (int i)
    {
        phazite::addNote (s.context, built.clips[(size_t) i], 72 + i % 12, phazite::BeatPosition::fromBeats (2.5 + i),
                          phazite::BeatDuration::fromBeats (0.25), 100);
        phazite::test::dispatchPendingMessages();
    };

    std::vector<double> cold, afterEdit, saved;
    const auto first = phazite::getSongState (song);

    for (int i = 0; i < 5; ++i)
        cold.push_back (millisecondsOf ([&] { juce::ignoreUnused (phazite::splitSong (first)); }));

    for (int i = 0; i < 5; ++i)
    {
        phazite::SplitMemory memory;
        juce::ignoreUnused (phazite::splitSong (phazite::getSongState (song), {}, &memory));
        addOneNote (i);
        const auto edited = phazite::getSongState (song);
        afterEdit.push_back (millisecondsOf ([&] { juce::ignoreUnused (phazite::splitSong (edited, {}, &memory)); }));
    }

    commit();

    for (int i = 0; i < 5; ++i)
    {
        addOneNote (10 + i);
        saved.push_back (millisecondsOf (commit));
    }

    const auto row = [] (const std::vector<double>& times) -> juce::String
    { return milliseconds (phazite::test::percentileOf (times, 0.5)) + " | " + milliseconds (phazite::test::percentileOf (times, 1.0)); };

    juce::String report ("\n| 100 tracks, a version saved | Median | Most |\n|---|---|---|\n");
    report << "| The song cut into its pieces, cold | " << row (cold) << " |\n";
    report << "| ... after one note added, the split before it kept | " << row (afterEdit) << " |\n";
    report << "| Save Version after one note added, to its end | " << row (saved) << " |\n";
    MESSAGE (report);
}

TEST_CASE ("Benchmark: a song of 500 audio clips, its plan and an edit" * doctest::test_suite ("benchmark") * doctest::skip())
{
    // Known bug 124: 50 tracks of ten audio clips, each clip a file of its own (a song of recordings), half a second long, in
    // the project's Audio folder. A clip moved, and the tempo changed (which places every clip again), each with its new
    // plan through the song's session; and a whole compile, as a render's player makes it (every file opened).
    phazite::test::TestSong s;
    auto& song = *phazite::findSong (s.context);
    std::vector<phazite::TrackID> tracks { s.firstTrack };
    std::vector<phazite::ClipID> clips;

    while (tracks.size() < 50)
        tracks.push_back (s.addTrack ("Track " + juce::String (tracks.size() + 1)));

    for (size_t t = 0; t < tracks.size(); ++t)
    {
        for (int c = 0; c < 10; ++c)
        {
            const auto name = "Take " + juce::String ((int) t + 1) + "-" + juce::String (c + 1) + ".wav";
            const auto file = phazite::test::writeSound (s.getSoundsFolder().getChildFile (name), 0.5, 110.0 + 20.0 * c);
            clips.push_back (s.addAudioClip (tracks[t], file, c * 2.0));
        }
    }

    phazite::test::dispatchPendingMessages();
    std::vector<double> moves, tempos, whole;

    for (int i = 0; i < 20; ++i)
    {
        const auto t = (size_t) i % tracks.size();
        moves.push_back (millisecondsOf (
            [&]
            {
                phazite::moveClip (s.context, clips[t * 10], phazite::BeatPosition::fromBeats (i % 2 == 0 ? 0.5 : 0.0), tracks[t]);
                phazite::test::dispatchPendingMessages();
            }));
        tempos.push_back (millisecondsOf (
            [&]
            {
                s.setTempo (i % 2 == 0 ? 121.0 : 120.0);
                phazite::test::dispatchPendingMessages();
            }));
    }

    for (int i = 0; i < 5; ++i)
        whole.push_back (millisecondsOf ([&song] { phazite::SongPlayer (song).compile (benchRate, 512, std::nullopt); }));

    juce::String report ("\n| 500 audio clips of 500 files, the message thread | Median | Most |\n|---|---|---|\n");
    report << "| A clip moved, with its new plan | " << milliseconds (phazite::test::percentileOf (moves, 0.5)) << " | "
           << milliseconds (phazite::test::percentileOf (moves, 1.0)) << " |\n";
    report << "| The tempo changed, with its new plan | " << milliseconds (phazite::test::percentileOf (tempos, 0.5)) << " | "
           << milliseconds (phazite::test::percentileOf (tempos, 1.0)) << " |\n";
    report << "| A whole compile, as a render's | " << milliseconds (phazite::test::percentileOf (whole, 0.5)) << " | "
           << milliseconds (phazite::test::percentileOf (whole, 1.0)) << " |\n";
    MESSAGE (report);
}

TEST_CASE ("Benchmark: an everyday edit's block while its paths fade, on the benchmark song" * doctest::test_suite ("benchmark")
           * doctest::skip())
{
    // A send taken away and given back as the song plays (known bug 167's review, round 4): the leaving path fades out on the
    // plan played, which plays in place of the new one for those samples (never beside it), and the new one fades in
    // itself. The block in which the edit's plan is taken, against the blocks around it, at 48 kHz in blocks of 480.
    phazite::test::TestSong s;
    const auto built = phazite::test::buildBenchmarkSong (s, 100, 64.0);
    auto& song = *phazite::findSong (s.context);
    phazite::test::EnginePlayback device (phazite::test::EnginePlayback::Input::silence, phazite::test::EnginePlayback::Timing::realTime,
                                          benchRate, 480);
    phazite::playOrStop (song);
    phazite::test::timeEngineBlocks (200, 480);
    std::vector<double> steady, edited;

    for (int i = 0; i < 40; ++i)
    {
        const auto track = built.tracks[(size_t) i];
        const auto sends = phazite::getSends (s.context, track);
        REQUIRE (! sends.empty());
        const auto send = sends.front();

        for (const auto time : phazite::test::timeEngineBlocks (10, 480))
            steady.push_back (time);

        {
            const phazite::UndoStep step (song, "Remove Send");
            phazite::removeSend (song, send.id);
        }

        edited.push_back (phazite::test::timeEngineBlocks (1, 480).front());
        phazite::undo (song); // the send back: a path that comes
        edited.push_back (phazite::test::timeEngineBlocks (1, 480).front());
    }

    phazite::stopAndReturn (song);
    const auto length = 480 / benchRate;
    MESSAGE ("\n| 100 tracks, 48 kHz, blocks of 480 | Mean | 99th percentile |\n|---|---|---|\n| Blocks around | "
             << juce::String (100.0 * phazite::test::meanOf (steady) / length, 1) << " % | "
             << juce::String (100.0 * phazite::test::percentileOf (steady, 0.99) / length, 1)
             << " % |\n| A send taken away or given back | " << juce::String (100.0 * phazite::test::meanOf (edited) / length, 1) << " % | "
             << juce::String (100.0 * phazite::test::percentileOf (edited, 0.99) / length, 1) << " % |\n");
}

TEST_CASE ("Benchmark: a loop's wrap and a jump on a song of 200 tracks, against the blocks around them" * doctest::test_suite ("benchmark")
           * doctest::skip())
{
    // Known bug 85: the block in which the loop goes round (every note before the playhead looked through on every track for
    // those sounding, and each audio clip of a file at another rate starting its resampler from nothing) and the block in
    // which a jump lands (every device reset too), against the blocks around them. The benchmark song of 200 tracks, 256
    // beats of notes (about 176,000), and 40 tracks of audio clips of a file at 44.1 kHz, which the engine at 48 kHz
    // resamples, looping two beats near the song's end; blocks of 128 samples, on one thread and on four.
    phazite::test::TestSong s;
    const auto built = phazite::test::buildBenchmarkSong (s, 200, 256.0);
    auto& song = *phazite::findSong (s.context);
    const auto sound = phazite::test::writeSound (s.getSoundsFolder().getChildFile ("Pad.wav"), 12.0);

    for (int i = 0; i < 40; ++i)
        s.addAudioClip (s.addTrack ("Audio " + juce::String (i + 1)), sound, 240.0);

    constexpr double loopStart = 248.0, loopEnd = 250.0;
    phazite::loopBeats (song, { phazite::BeatPosition::fromBeats (loopStart), phazite::BeatPosition::fromBeats (loopEnd) });
    constexpr int block = 128;
    phazite::test::EnginePlayback device (phazite::test::EnginePlayback::Input::silence, phazite::test::EnginePlayback::Timing::realTime,
                                          benchRate, block);
    s.waitForClipRenders();
    phazite::test::dispatchPendingMessages();

    auto& engine = phazite::getPlaybackHost (phazite::test::getEngineContext()).getEngine();
    const auto threads = engine.getNumThreads();
    const auto loopLength = (std::int64_t) std::llround ((loopEnd - loopStart) * 0.5 * benchRate); // at 120 BPM
    juce::String report ("\n| 200 tracks and 40 resampled audio tracks, 48 kHz, blocks of 128 | Threads | Blocks around: median / 99th "
                         "percentile | The wrap's block: mean / most | A jump's block: mean / most |\n|---|---|---|---|---|\n");

    for (const auto numThreads : { 1, 4 })
    {
        engine.setNumThreads (numThreads);
        phazite::movePlayhead (song, phazite::BeatPosition::fromBeats (loopStart));
        phazite::playOrStop (song);
        const auto times = phazite::test::timeEngineBlocks ((int) (12.0 * benchRate / block), block);
        std::vector<double> around, wraps, jumps;

        // The block the wrap's work falls in: the one the loop's start plays from again in (the first, from where playback
        // started, isn't one). The first second warms up.
        for (size_t k = (size_t) (benchRate / block); k < times.size(); ++k)
        {
            const auto first = (std::int64_t) k * block, last = first + block;
            const auto wrapsIn = (last - 1) / loopLength > (first - 1) / loopLength;
            (wrapsIn ? wraps : around).push_back (times[k]);
        }

        // A jump to half a beat into the loop, in the middle of a round, where the resampled clips aren't made ready yet: the
        // most of the eight blocks after it is asked for (its fade out over 144 samples, the landing held while they are made
        // ready, and the landing).
        for (int jump = 0; jump < 20; ++jump)
        {
            phazite::test::timeEngineBlocks (100, block);
            phazite::movePlayhead (song, phazite::BeatPosition::fromBeats (loopStart + 0.5));
            const auto after = phazite::test::timeEngineBlocks (8, block);
            jumps.push_back (*std::max_element (after.begin(), after.end()));
        }

        phazite::stopAndReturn (song);
        const auto share = [] (double seconds) { return juce::String (100.0 * seconds * benchRate / block, 1); };
        report << "| | " << numThreads << " | " << share (phazite::test::percentileOf (around, 0.5)) << " / "
               << share (phazite::test::percentileOf (around, 0.99)) << " % | " << share (phazite::test::meanOf (wraps)) << " / "
               << share (phazite::test::percentileOf (wraps, 1.0)) << " % | " << share (phazite::test::meanOf (jumps)) << " / "
               << share (phazite::test::percentileOf (jumps, 1.0)) << " % |\n";
    }

    engine.setNumThreads (threads);
    MESSAGE (report << "\n(" << built.tracks.size() << " tracks of notes; a block's share of its 2.67 ms)\n");
}

TEST_CASE ("Benchmark: a loop's wrap's own work, on 200 tracks of notes and 40 resampled clips: the notes sounding found, the clips started"
           * doctest::test_suite ("benchmark") * doctest::skip())
{
    // Known bug 85, the wrap's two parts measured alone, without the devices' work around them: the notes sounding at the
    // loop's start found on 200 tracks of 256 beats (a chord of four on every beat, 1,024 notes a track), by a look through
    // every note before it (as before) and by the sequences' index; and a block of 128 samples played from the loop's start
    // by 40 clips of a stereo file at 44.1 kHz on a 48 kHz engine, their resamplers started from nothing (as before) and
    // their spares made ready beforehand. Each the median of 50.
    namespace engine = phazite::engine;
    std::vector<std::shared_ptr<const engine::NoteSequence>> tracks;

    for (int t = 0; t < 200; ++t)
    {
        std::vector<engine::NoteSequence::Note> notes;

        for (int beat = 0; beat < 256; ++beat)
            for (const auto pitch : { 48, 52, 55, 59 })
                notes.push_back ({ (double) beat, beat + 0.9, pitch + t % 12, 0.8f });

        tracks.push_back (std::make_shared<const engine::NoteSequence> (std::move (notes), std::vector<engine::NoteSequence::Control>()));
    }

    constexpr double at = 248.5; // in the chord on beat 248
    auto found = 0;
    std::vector<double> walked, indexed;

    for (int round = 0; round < 50; ++round)
    {
        walked.push_back (millisecondsOf (
            [&]
            {
                for (const auto& track : tracks)
                    for (const auto& note : track->getNotes())
                    {
                        if (note.start >= at)
                            break;

                        found += note.end > at ? 1 : 0;
                    }
            }));

        indexed.push_back (millisecondsOf (
            [&]
            {
                for (const auto& track : tracks)
                    track->forEachSounding (at, at, [&found] (const auto&) { ++found; });
            }));
    }

    struct NoiseReader final : engine::SampleReader
    {
        int getNumChannels() const override { return 2; }
        double getSampleRate() const override { return 44100.0; }
        std::int64_t getLength() const override { return (std::int64_t) (20.0 * 44100.0); }

        bool read (juce::AudioBuffer<float>& buffer, std::int64_t, int numSamples) override
        {
            for (int channel = 0; channel < 2; ++channel)
                for (int i = 0; i < numSamples; ++i)
                    buffer.setSample (channel, i, 0.3f * (random.nextFloat() * 2.0f - 1.0f));

            return true;
        }

        juce::Random random { 7 };
    };

    constexpr double engineRate = 48000.0;
    constexpr int block = 128;
    constexpr std::int64_t loopStart = 240000, playing = 400000;
    auto file = std::make_shared<engine::AudioFile> (std::make_unique<NoiseReader>(), nullptr);
    file->readNow (0, file->getLength());
    juce::AudioBuffer<float> out (2, block), scratch (2, 9 * block + 16);
    float* channels[] = { out.getWritePointer (0), out.getWritePointer (1) };
    const std::int64_t places[] = { loopStart };
    std::vector<double> fresh, warmed;

    for (int round = 0; round < 50; ++round)
    {
        std::vector<engine::AudioRegion> regions;

        for (int i = 0; i < 40; ++i)
        {
            engine::AudioRegion region;
            region.file = file;
            region.state = std::make_shared<engine::RegionState> (*file, engineRate);
            region.length = (std::int64_t) (19.0 * engineRate);
            region.play (channels, playing, block, engineRate, false, scratch); // playing elsewhere, as before the wrap
            regions.push_back (region);
        }

        fresh.push_back (millisecondsOf (
            [&]
            {
                for (const auto& region : regions)
                    region.play (channels, loopStart, block, engineRate, false, scratch);
            }));

        // Again, each made ready over the blocks before (as the engine does a little a block).
        for (auto& region : regions)
        {
            region.play (channels, playing, block, engineRate, false, scratch);

            for (int b = 0; b < 100; ++b)
                region.prepare (playing + block, true, places, engineRate, block);
        }

        warmed.push_back (millisecondsOf (
            [&]
            {
                for (const auto& region : regions)
                    region.play (channels, loopStart, block, engineRate, false, scratch);
            }));
    }

    // What a clip's resamplers hold: 400 clips' states made (each two resamplings of two channels, one of them the spare).
    const auto memoryBefore = phazite::test::getProcessMemoryBytes();
    std::vector<std::shared_ptr<engine::RegionState>> states;

    for (int i = 0; i < 400; ++i)
        states.push_back (std::make_shared<engine::RegionState> (*file, engineRate));

    const auto perClip = (double) (phazite::test::getProcessMemoryBytes() - memoryBefore) / 400.0;
    states.clear();

    // How much of the file the resampler takes before it gives out its first sample, as it starts from nothing.
    auto taken = 0;
    {
        phazite::engine::Resampler resampler (44100.0, engineRate, 1024);
        std::vector<double> zeros (64, 0.0);

        for (const double* given = nullptr; resampler.process (zeros.data(), 64, given) == 0;)
            taken += 64;
    }

    const auto share = [] (double ms) { return juce::String (100.0 * ms / (block * 1000.0 / engineRate), 1) + " %"; };
    MESSAGE ("\n| A loop's wrap, its own work, as a share of a block of 128 at 48 kHz | Before | Now |\n|---|---|---|\n"
             << "| The notes sounding at its start found on 200 tracks of 1,024 notes | "
             << share (phazite::test::percentileOf (walked, 0.5)) << " | " << share (phazite::test::percentileOf (indexed, 0.5)) << " |\n"
             << "| 40 clips at 44.1 kHz playing their first block from its start | " << share (phazite::test::percentileOf (fresh, 0.5))
             << " | " << share (phazite::test::percentileOf (warmed, 0.5)) << " |\n(" << found << " found)\n"
             << "A resampled clip's state, its two resamplings of two channels: " << juce::String (perClip / 1024.0, 0)
             << " KB; the resampler's start: " << taken << " samples of the file (44.1 to 48 kHz) before its first comes out ("
             << juce::String (taken * 1000.0 / 44100.0, 1) << " ms)\n");
}

TEST_CASE ("Benchmark: a long take dense with pressure: its compile after a note edited, what its sequence holds, the chase at a wrap"
           * doctest::test_suite ("benchmark") * doctest::skip())
{
    // Known bug 85's review: the index that the chase reads (NoteSequence::forEachControlAt()) is made with the track's
    // sequence at every compile of the track, and read at every start, jump and wrap of the loop.
    namespace engine = phazite::engine;
    using Type = dev::NoteEvent::Type;
    juce::String report ("\n");

    // A take of a minute, ten keys held with their pressure at 200 values a second each, in a clip; one note added, and
    // the session's compile of the song for it (the player's work, the sequence made again).
    {
        phazite::test::TestSong s;
        auto& song = *phazite::findSong (s.context);
        phazite::test::addTestDevice (song, s.firstTrack, phazite::test::TestTone::typeID);
        const auto clip = s.addMidiClip (s.firstTrack, 0.0, 120.0);
        std::vector<phazite::ControlValue> values;

        for (int key = 0; key < 10; ++key)
        {
            s.addNote (clip, 60 + key, 0.0, 120.0);

            for (int i = 0; i < 12000; ++i)
                values.push_back ({ phazite::BeatPosition::fromBeats (i * 0.01), phazite::ControlKind::aftertouch, 60 + key, i % 128 });
        }

        phazite::addControls (song, clip, values);
        phazite::test::EnginePlayback playback;
        playback.play (0.01);
        auto* session = phazite::findPlayingSession (song);
        std::vector<double> compiles;

        for (int i = 0; i < 10; ++i)
            compiles.push_back (millisecondsOf (
                [&]
                {
                    s.addNote (clip, 40 + i, 1.0 + i, 0.5);
                    session->update();
                }));

        const auto* plan = phazite::getPlaybackHost (phazite::test::getEngineContext()).getEngine().getPlan();
        REQUIRE (plan != nullptr);
        std::size_t bytes = 0;

        for (const auto& strip : plan->strips)
            if (strip.notes != nullptr)
                bytes += strip.notes->getBytes();

        report << "A take of a minute, ten keys' pressure at 200 values a second (120,000 values): a note added and the song compiled "
               << milliseconds (phazite::test::percentileOf (compiles, 0.5), 1) << " (median); its sequence holds "
               << juce::String ((double) bytes / (1024.0 * 1024.0), 2) << " MB\n";
    }

    // The bound a take keeps to (Take::controlSeconds): ten keys held for five minutes, each one's pressure a thousand
    // times a second, 3 million values: the sequence made, and what it holds.
    {
        std::vector<engine::NoteSequence::Note> notes;
        std::vector<engine::NoteSequence::Control> controls;

        for (int key = 0; key < 10; ++key)
        {
            notes.push_back ({ 0.0, 600.0, 60 + key, 0.8f });

            for (int i = 0; i < 300000; ++i)
                controls.push_back ({ i * 0.002, Type::aftertouch, 60 + key, (float) (i % 128) / 127.0f });
        }

        std::unique_ptr<engine::NoteSequence> sequence;
        const auto made = millisecondsOf ([&] { sequence = std::make_unique<engine::NoteSequence> (notes, controls); });
        report << "Five minutes of it at the bound (3 million values): the sequence made in " << milliseconds (made, 0) << ", holding "
               << juce::String ((double) sequence->getBytes() / (1024.0 * 1024.0), 1) << " MB\n";
    }

    // The chase at a wrap on a track dense with controllers: sixty of them, 2,000 changes each, and ten keys' pressure; its
    // values found where the loop starts, as a share of a block of 128 at 48 kHz (the median of 1,000).
    {
        std::vector<engine::NoteSequence::Note> notes;
        std::vector<engine::NoteSequence::Control> controls;

        for (int key = 0; key < 10; ++key)
            notes.push_back ({ 0.0, 600.0, 60 + key, 0.8f });

        for (int i = 0; i < 120000; ++i)
            controls.push_back ({ i * 0.005, Type::controller, i % 60, (float) (i % 128) / 127.0f });

        for (int i = 0; i < 20000; ++i)
            controls.push_back ({ i * 0.03, Type::aftertouch, 60 + i % 10, (float) (i % 128) / 127.0f });

        const engine::NoteSequence sequence (notes, controls);
        std::vector<double> chases;
        auto found = 0;

        for (int i = 0; i < 1000; ++i)
            chases.push_back (millisecondsOf (
                [&]
                {
                    const auto at = 100.0 + i * 0.37;
                    sequence.forEachControlAt (at, at, [&found] (const auto& control) { found += control.held ? 1 : 0; });
                }));

        report << "The chase at a wrap on a track of sixty controllers with 2,000 changes each and ten keys' pressure: "
               << juce::String (100.0 * phazite::test::percentileOf (chases, 0.5) * benchRate / 1000.0 / 128.0, 3)
               << " % of a block of 128 at 48 kHz (median; " << found << " found)\n";
    }

    MESSAGE (report);
}

TEST_CASE ("Benchmark: what the message thread waits for as a new plan keeps an audio file's clip start, while a chunk is read"
           * doctest::test_suite ("benchmark") * doctest::skip())
{
    // Known bug 85: the reading thread held a file's lock across its read from the disk, which the message thread takes at
    // every new plan (AudioFile::keep()). A file whose reads each take 20 ms, as a cold read of a chunk from a slow or busy
    // drive can, read by a thread of its own; the message thread's keep() at each of 200 "plans" meanwhile.
    namespace engine = phazite::engine;

    struct SlowReader final : engine::SampleReader
    {
        int getNumChannels() const override { return 2; }
        double getSampleRate() const override { return 48000.0; }
        std::int64_t getLength() const override { return (std::int64_t) (600.0 * 48000.0); }

        bool read (juce::AudioBuffer<float>& buffer, std::int64_t, int numSamples) override
        {
            juce::Thread::sleep (20);
            buffer.clear (0, numSamples);
            return true;
        }
    };

    std::atomic<std::uint64_t> blocks { 0 };
    engine::AudioFile file (std::make_unique<SlowReader>(), &blocks);
    std::atomic<bool> done { false };
    std::thread reading (
        [&]
        {
            for (int chunk = 0; ! done.load(); ++chunk)
            {
                file.want ((std::int64_t) (chunk % 800) * engine::AudioFile::chunkSamples);
                file.readNext();
            }
        });

    std::vector<double> waits;

    for (int plan = 0; plan < 200; ++plan)
    {
        waits.push_back (millisecondsOf ([&] { file.keep ((std::int64_t) plan * 4800); }));
        juce::Thread::sleep (3);
    }

    done.store (true);
    reading.join();
    MESSAGE ("\nkeep() while chunks of 20 ms are read: median " << milliseconds (phazite::test::percentileOf (waits, 0.5), 3) << ", most "
                                                                << milliseconds (phazite::test::percentileOf (waits, 1.0), 3) << "\n");
}

TEST_CASE ("Benchmark: 200 tracks each sending to 8 others, the rings' memory and a block's cost at 48 and 192 kHz"
           * doctest::test_suite ("benchmark") * doctest::skip())
{
    // Live, every path keeps a ring with a third of a second of room (known bug 167's review): one per path made 1,809
    // rings for this song; the paths from one point of a strip share one now (a track's sends after its fader, its way to
    // the master). 200 tracks, each a Synth holding a chord, sending after its fader to 8 others (each an EQ); one track's
    // 64 samples of latency lines the others up. The rings the plan's paths read, and its blocks of 10 ms played one after
    // another on the calling thread, on one thread and on four.
    phazite::test::TestSong s;
    auto& song = *phazite::findSong (s.context);
    std::vector<phazite::TrackID> tracks { s.firstTrack };

    while (tracks.size() < 200)
        tracks.push_back (s.addTrack ("Track " + juce::String (tracks.size() + 1)));

    for (const auto track : tracks)
    {
        s.setInstrument (track, dev::Synth::typeID);
        s.addChord (s.addMidiClip (track, 0.0, 64.0), { 48, 55, 64 }, 0.0, 64.0, 60);
    }

    for (int r = 0; r < 8; ++r)
    {
        const auto back = s.addEffectTrack (tracks.front(), dev::Equalizer::typeID, -12.0f);

        for (size_t t = 1; t < tracks.size(); ++t)
            s.addSend (tracks[t], back, -12.0f);
    }

    s.setParameter (phazite::test::addTestDevice (song, tracks.front(), phazite::test::TestLatency::typeID), "samples", 64.0f);
    phazite::test::dispatchPendingMessages();

    auto& engine = phazite::getPlaybackHost (phazite::test::getEngineContext()).getEngine();
    const auto threads = engine.getNumThreads();
    juce::String report ("\n| 200 tracks, 8 sent to | Rings | Their memory | Threads | Playing: mean / 99th percentile (% of the block) |\n"
                         "|---|---|---|---|---|\n");

    for (const auto rate : { 48000.0, 192000.0 })
    {
        const auto block = (int) (rate / 100.0);
        phazite::test::EnginePlayback device (phazite::test::EnginePlayback::Input::silence,
                                              phazite::test::EnginePlayback::Timing::realTime, rate, block);
        phazite::test::dispatchPendingMessages();
        const auto* plan = engine.getPlan();
        REQUIRE (plan != nullptr);

        // Each ring the plan's paths read once: the strips' taps and the delays' own.
        std::set<const phazite::engine::DelayLine*> rings;

        for (const auto& strip : plan->strips)
        {
            for (const auto& tap : strip.taps)
                rings.insert (tap.ring.get());

            for (const auto& input : strip.inputs)
                if (input.delay != nullptr && input.delay->getLine() != nullptr)
                    rings.insert (input.delay->getLine().get());
        }

        std::int64_t bytes = 0;

        for (const auto* ring : rings)
            bytes += ring->isAllocated() ? (std::int64_t) ring->getCapacity() * 2 * (std::int64_t) sizeof (float) : 0;

        for (const auto numThreads : { 1, 4 })
        {
            engine.setNumThreads (numThreads);
            phazite::playOrStop (song);
            phazite::test::timeEngineBlocks (100, block);
            const auto playing = phazite::test::timeEngineBlocks ((int) (5.0 * rate / block), block);
            phazite::stopAndReturn (song);
            const auto length = block / rate;
            report << "| " << juce::String (rate / 1000.0, 0) << " kHz, blocks of " << block << " | " << (int) rings.size() << " | "
                   << juce::String ((double) bytes / (1024.0 * 1024.0), 1) << " MB | " << numThreads << " | "
                   << juce::String (100.0 * phazite::test::meanOf (playing) / length, 1) << " / "
                   << juce::String (100.0 * phazite::test::percentileOf (playing, 0.99) / length, 1) << " % |\n";
        }
    }

    engine.setNumThreads (threads);
    MESSAGE (report);
}

TEST_CASE ("Benchmark: the benchmark song's stems exported, as it is and with a quarter of its tracks muted"
           * doctest::test_suite ("benchmark") * doctest::skip())
{
    // Each stem a render of one channel as it reaches the master: a render leaves out what it can't hear (what doesn't reach
    // that channel, and a muted track that feeds nothing heard), which it played whole before (known bug 78's review). And
    // what the message thread spends before the first stem starts, with the most the process's memory grew by meanwhile
    // (known bug 125: every stem's player and plan were compiled before the first started, and held until the end).
    juce::String report ("\n| Stems of the benchmark song, 20 tracks of 16 beats, 48 kHz | Seconds | Before the first starts | "
                         "Memory's peak, above what it was |\n|---|---|---|---|\n");

    for (const auto muted : { false, true })
    {
        phazite::test::TestSong s;
        const auto built = phazite::test::buildBenchmarkSong (s, 20, 16.0);
        auto& song = *phazite::findSong (s.context);

        if (muted)
            for (size_t i = 0; i < built.tracks.size(); i += 4)
                phazite::setTrackMuted (song, built.tracks[i], true);

        phazite::test::dispatchPendingMessages();
        phazite::ExportSettings settings;
        settings.stems = true;
        settings.sampleRate = 48000.0;
        std::optional<phazite::ExportReport> done;
        const auto memoryBefore = phazite::test::getProcessMemoryBytes();
        auto peak = memoryBefore;
        const auto started = juce::Time::getMillisecondCounterHiRes();
        const auto running = phazite::startExport (song, s.getSoundsFolder().getChildFile ("Song.wav"), settings,
                                                   [&done] (const phazite::ExportReport& r) { done = r; });
        const auto beforeFirst = juce::Time::getMillisecondCounterHiRes() - started;
        REQUIRE (phazite::test::dispatchMessagesUntil (
            [&]
            {
                peak = std::max (peak, phazite::test::getProcessMemoryBytes());
                return done.has_value();
            },
            3600000));
        REQUIRE (done->result.wasOk());
        report << "| " << (muted ? "A quarter of its tracks muted" : "As it is") << " (" << done->stems.size() << " stems) | "
               << juce::String ((juce::Time::getMillisecondCounterHiRes() - started) / 1000.0, 2) << " | " << milliseconds (beforeFirst)
               << " | " << juce::String ((double) (peak - memoryBefore) / (1024.0 * 1024.0), 1) << " MB |\n";
    }

    MESSAGE (report);
}

TEST_CASE ("Benchmark: saving and opening a big project" * doctest::test_suite ("benchmark") * doctest::skip())
{
    phazite::test::TemporaryFolder temp;
    juce::String error;
    auto project = phazite::Project::create (temp.folder, "Big", error);
    REQUIRE (project != nullptr);
    auto& song = project->getSong();
    const auto tracks = phazite::ensureTracks (song, 40);

    // 40 tracks, each a synth, an EQ and a compressor, and 16 bars of 16th notes: 10,240 notes.
    for (const auto track : tracks)
    {
        for (const auto* type : { dev::Synth::typeID, dev::Equalizer::typeID, dev::Compressor::typeID })
            addDevice (song, track, type);

        const auto clip =
            phazite::test::addMidiClip (song, track, { phazite::BeatPosition(), phazite::BeatPosition::fromBeats (64.0) }, "Notes");

        for (int step = 0; step < 256; ++step)
            phazite::test::addMidiNote (song, clip, 48 + step % 24, phazite::BeatPosition::fromBeats (step * 0.25),
                                        phazite::BeatDuration::fromBeats (0.2), 100);
    }

    phazite::test::settle (500);
    juce::String report ("\n");
    report << "Save (40 tracks, 10,240 notes): " << milliseconds (millisecondsOf ([&] { REQUIRE (project->save().wasOk()); }), 1);
    report << " (file " << juce::String (project->getFile().getSize() / 1024) << " KB)\n";
    phazite::test::settle (300);
    report << "Save again: " << milliseconds (millisecondsOf ([&] { REQUIRE (project->save().wasOk()); }), 1) << "\n";

    phazite::renameTrack (song, tracks[0], "Changed");
    phazite::test::settle (100);
    report << "Autosave: " << milliseconds (millisecondsOf ([&] { REQUIRE (project->autosave().wasOk()); }), 1) << "\n";

    const auto file = project->getFile();
    REQUIRE (project->save().wasOk());
    project = nullptr;
    phazite::test::settle (300);
    std::unique_ptr<phazite::Project> reopened;
    report << "Open: " << milliseconds (millisecondsOf ([&] { reopened = phazite::Project::open (file, false, error); }), 1) << "\n";
    REQUIRE (reopened != nullptr);
    MESSAGE (report);
}

TEST_CASE ("Benchmark: a song of 100,000 notes read from its text as it opens, and loaded from a version's pieces"
           * doctest::test_suite ("benchmark") * doctest::skip())
{
    // What opening a song costs before anything of it plays (model/project/internal/SongLoader.h: readSongText()), in its
    // parts, each on a line of its own so that each can be compared with what was measured before it: Phazite's reader of XML
    // alone (XmlReader.h: read()); the loader's passes alone, on a Document read already (makeDocumentConsistent(): what
    // makeConsistent() was on a tree, 226 ms on 2026-11-16); the areas' readers alone, on a Document made consistent and
    // complete (SongState.h: readSongElements()); and the whole. And what a version's song costs (model/versions/internal/
    // SongPieces.h): its pieces joined as a Document (joinSongDocument(): what joinSong() was, 599 ms), the loader on it
    // (loadCommitDocument()), and the whole. 40 tracks of 2,500 notes each, as a project file holds them. The median of 5.
    auto made = phazite::createSong();
    const auto tracks = phazite::ensureTracks (*made, 40);

    for (const auto track : tracks)
    {
        const auto clip =
            phazite::test::addMidiClip (*made, track, { phazite::BeatPosition(), phazite::BeatPosition::fromBeats (640.0) }, "Notes");

        for (int step = 0; step < 2500; ++step)
            phazite::test::addMidiNote (*made, clip, 48 + step % 24, phazite::BeatPosition::fromBeats (step * 0.25),
                                        phazite::BeatDuration::fromBeats (0.2), 100);
    }

    juce::MemoryOutputStream text;
    phazite::writeProjectText (text, phazite::getSongState (*made));
    const auto bytes = std::make_shared<const juce::MemoryBlock> (text.getData(), text.getDataSize());
    const auto readDocument = [&bytes]
    {
        auto read = phazite::xml::read (bytes, phazite::schema::getNameTable());
        REQUIRE (read.problem == phazite::xml::Problem::none);
        return std::move (read.document);
    };

    // The median of five runs of a part, each given what it starts from, made untimed before it.
    const auto median = [] (const std::function<std::function<void()>()>& prepare)
    {
        std::vector<double> times;

        for (int i = 0; i < 5; ++i)
        {
            const auto part = prepare();
            times.push_back (millisecondsOf (part));
        }

        std::sort (times.begin(), times.end());
        return times[2];
    };

    juce::String report ("\n");
    report << "Phazite's reader of XML of 100,000 notes: "
           << milliseconds (median ([&] { return std::function<void()> ([&] { juce::ignoreUnused (readDocument()); }); }), 1) << "\n";

    report << "the loader's passes on it: "
           << milliseconds (median (
                                [&]
                                {
                                    auto document = std::make_shared<phazite::xml::Document> (readDocument());
                                    return std::function<void()> (
                                        [document] { phazite::makeDocumentConsistent (*document, {}, phazite::ReadAs::whole); });
                                }),
                            1)
           << "\n";

    report << "the areas' readers on it, made consistent and complete: "
           << milliseconds (median (
                                [&]
                                {
                                    auto document = std::make_shared<phazite::xml::Document> (readDocument());
                                    phazite::makeDocumentConsistent (*document, {}, phazite::ReadAs::whole);
                                    REQUIRE (phazite::readConsistentSong (*document).has_value()); // completes it
                                    return std::function<void()> (
                                        [document]
                                        { juce::ignoreUnused (phazite::readSongElements (phazite::NodeView::root (*document))); });
                                }),
                            1)
           << "\n";

    report << "readSongText(), the whole: "
           << milliseconds (median (
                                [&]
                                {
                                    return std::function<void()> (
                                        [&]
                                        {
                                            juce::String whyNot;
                                            REQUIRE (phazite::readSongText (bytes, {}, whyNot).has_value());
                                        });
                                }),
                            1)
           << "\n";

    const auto pieces = phazite::splitSong (phazite::writeSongTree (phazite::getSongState (*made)));
    const phazite::ReadPiece read = [&pieces] (const juce::String& name) -> std::optional<juce::MemoryBlock>
    {
        const auto found = pieces.pieces.find (name);
        return found != pieces.pieces.end() ? std::optional (found->second) : std::nullopt;
    };

    report << "a version's song's pieces joined (joinSongDocument()): "
           << milliseconds (
                  median ([&]
                          { return std::function<void()> ([&] { REQUIRE (phazite::joinSongDocument (pieces.song, read).has_value()); }); }),
                  1)
           << "\n";

    report << "the loader on it (loadCommitDocument()): "
           << milliseconds (median (
                                [&]
                                {
                                    auto joined = phazite::joinSongDocument (pieces.song, read);
                                    REQUIRE (joined.has_value());
                                    auto document = std::make_shared<phazite::xml::Document> (std::move (*joined));
                                    return std::function<void()> ([document]
                                                                  { REQUIRE (phazite::loadCommitDocument (*document, {}).has_value()); });
                                }),
                            1)
           << "\n";

    report << "a version's song, the whole: "
           << milliseconds (median (
                                [&]
                                {
                                    return std::function<void()> (
                                        [&]
                                        {
                                            auto joined = phazite::joinSongDocument (pieces.song, read);
                                            REQUIRE (joined.has_value());
                                            REQUIRE (phazite::loadCommitDocument (*joined, {}).has_value());
                                        });
                                }),
                            1)
           << "\n";

    MESSAGE (report);
}

TEST_CASE ("Benchmark: rendering audio clips stretched and pitched" * doctest::test_suite ("benchmark") * doctest::skip())
{
    // What a clip that follows the tempo, or is pitched, waits for before it sounds (roadmap step 2.18): Rubber Band's R3
    // engine over its whole file (src/devices/stretch/Stretch.h), here stereo noise at 44.1 kHz with a hit on every eighth
    // note at 120 BPM.
    juce::String report ("\n");
    juce::Random random (5);

    for (const auto seconds : { 8.0, 60.0 })
    {
        juce::AudioBuffer<float> audio (2, (int) (seconds * 44100.0));

        for (int i = 0; i < audio.getNumSamples(); ++i)
            for (int channel = 0; channel < 2; ++channel)
                audio.setSample (channel, i, 0.3f * std::exp (-(float) (i % 11025) / 2000.0f) * (random.nextFloat() * 2.0f - 1.0f));

        const phazite::stretch::Source source { 2, 44100.0, audio.getNumSamples(),
                                                [&audio] (juce::AudioBuffer<float>& buffer, juce::int64 start, int frames)
                                                {
                                                    buffer.clear (0, frames);
                                                    const auto count = (int) std::min ((juce::int64) frames, audio.getNumSamples() - start);

                                                    for (int channel = 0; channel < 2 && count > 0; ++channel)
                                                        buffer.copyFrom (channel, 0, audio, channel, (int) start, count);
                                                } };
        const std::pair<const char*, phazite::stretch::Settings> cases[] = { { "stretched from 120 to 100 BPM", { 1.2, 0.0, false } },
                                                                             { "pitched up 3 semitones", { 1.0, 3.0, false } } };

        for (const auto& [name, settings] : cases)
        {
            const auto ms = millisecondsOf (
                [&] { REQUIRE (phazite::stretch::render (source, settings, [] (const juce::AudioBuffer<float>&, int) { return true; })); });
            report << juce::String (seconds, 0) << " s in stereo, " << name << ": " << milliseconds (ms, 0) << " ("
                   << juce::String (seconds * 1000.0 / ms, 1) << " times as fast as it plays)\n";
        }
    }

    MESSAGE (report);
}

TEST_CASE ("Benchmark: audio clips of files at another rate than the engine's" * doctest::test_suite ("benchmark") * doctest::skip())
{
    // What a clip costs as it plays (docs/archive/dsp-audit.md, 3.1): 64 clips of a stereo file, in memory, on an engine at 48 kHz,
    // played for 10 s in blocks of 512: a file at the engine's rate, which plays as it is, and files at 44.1 and 96 kHz.
    namespace engine = phazite::engine;

    struct NoiseReader final : engine::SampleReader
    {
        explicit NoiseReader (double rate)
            : fileRate (rate)
        {
        }

        int getNumChannels() const override { return 2; }
        double getSampleRate() const override { return fileRate; }
        std::int64_t getLength() const override { return (std::int64_t) (12.0 * fileRate); }

        bool read (juce::AudioBuffer<float>& buffer, std::int64_t, int numSamples) override
        {
            for (int channel = 0; channel < 2; ++channel)
                for (int i = 0; i < numSamples; ++i)
                    buffer.setSample (channel, i, 0.3f * (random.nextFloat() * 2.0f - 1.0f));

            return true;
        }

        double fileRate;
        juce::Random random { 7 };
    };

    constexpr double engineRate = 48000.0;
    constexpr int blockSize = 512, numClips = 64;
    juce::String report ("\n");

    for (const auto fileRate : { 48000.0, 44100.0, 96000.0 })
    {
        auto file = std::make_shared<engine::AudioFile> (std::make_unique<NoiseReader> (fileRate), nullptr);
        file->readNow (0, file->getLength());
        std::vector<engine::AudioRegion> regions;

        for (int i = 0; i < numClips; ++i)
        {
            engine::AudioRegion region;
            region.file = file;
            region.state = std::make_shared<engine::RegionState> (*file, engineRate);
            region.length = (std::int64_t) (10.0 * engineRate);
            regions.push_back (region);
        }

        juce::AudioBuffer<float> out (2, blockSize), scratch (2, 9 * blockSize + 16);
        const auto ms = millisecondsOf (
            [&]
            {
                for (std::int64_t at = 0; at < (std::int64_t) (10.0 * engineRate); at += blockSize)
                {
                    out.clear();
                    float* channels[] = { out.getWritePointer (0), out.getWritePointer (1) };

                    for (const auto& region : regions)
                        region.play (channels, at, blockSize, engineRate, false, scratch);
                }
            });

        report << numClips << " clips of a file at " << juce::String (fileRate / 1000.0, 1) << " kHz: " << juce::String (ms / 100.0, 2)
               << " % of a core (" << juce::String (ms / 100.0 / numClips, 3) << " % each)\n";
    }

    MESSAGE (report);
}

TEST_CASE ("Benchmark: a loop previewed in time, until it can start" * doctest::test_suite ("benchmark") * doctest::skip())
{
    // What the browser waits for before a loop it previews sounds (src/player/engine/internal/PreviewLoop.h): its start
    // stretched by Rubber Band, with the render running at least twice as fast as the loop plays. Four bars at 120 BPM of
    // stereo noise at 44.1 kHz, previewed at 100 BPM, played at 48 kHz.
    phazite::test::TemporaryFolder temp;
    const auto file = temp.folder.getChildFile ("Loop 120 BPM.wav");
    {
        juce::AudioBuffer<float> audio (2, (int) (8.0 * 44100.0));
        juce::Random random (5);

        for (int i = 0; i < audio.getNumSamples(); ++i)
            for (int channel = 0; channel < 2; ++channel)
                audio.setSample (channel, i, 0.3f * std::exp (-(float) (i % 11025) / 2000.0f) * (random.nextFloat() * 2.0f - 1.0f));

        std::unique_ptr<juce::OutputStream> stream = std::make_unique<juce::FileOutputStream> (file);
        auto writer = juce::WavAudioFormat().createWriterFor (
            stream, juce::AudioFormatWriterOptions {}.withSampleRate (44100.0).withNumChannels (2).withBitsPerSample (24));
        REQUIRE (writer != nullptr);
        writer->writeFromAudioSampleBuffer (audio, 0, audio.getNumSamples());
    }

    juce::String report ("\n");

    for (int run = 0; run < 3; ++run)
    {
        const auto started = juce::Time::getMillisecondCounterHiRes();
        phazite::StretchedLoop loop (file, 1.2, 48000.0);
        REQUIRE (loop.isValid());

        while (! loop.isReadyToPlay())
            juce::Thread::sleep (1);

        const auto ready = juce::Time::getMillisecondCounterHiRes() - started;

        while (! loop.isComplete())
            juce::Thread::sleep (1);

        const auto complete = juce::Time::getMillisecondCounterHiRes() - started;
        report << "Four bars, stretched from 120 to 100 BPM: ready to start in " << milliseconds (ready, 0) << ", all of it in "
               << milliseconds (complete, 0) << "\n";
    }

    MESSAGE (report);
}

TEST_CASE ("Benchmark: the UI's work on a big song" * doctest::test_suite ("benchmark") * doctest::skip())
{
    // A native image held throughout, as the app's window holds Direct2D's device on Windows for as long as it is open:
    // without one, the first native image painted (the time bar's overview's picture) made the device, about 200 ms, which
    // the whole window's paint then counted (2026-11-07).
    juce::Image keepsNativeImages (juce::Image::ARGB, 1, 1, true);
    {
        juce::Graphics g (keepsNativeImages);
    }

    phazite::test::AppScreen screen;
    screen.session.openAtStartup();
    auto* open = phazite::findSong (screen.session.getContext());
    REQUIRE (open != nullptr);
    auto& song = *open;

    // 16 tracks with a synth, each 16 clips of 4 bars with 64 notes: 256 clips and 16,384 notes.
    const auto tracks = phazite::ensureTracks (song, 16);
    phazite::ClipID firstClip;
    phazite::DeviceID synth; // the first synth added

    for (const auto track : tracks)
    {
        if (! phazite::getInstrument (song, track).isValid())
        {
            const auto added = addDevice (song, track, dev::Synth::typeID);

            if (! synth.isValid())
                synth = added;
        }

        for (int c = 0; c < 16; ++c)
        {
            const auto start = phazite::BeatPosition::fromBeats (c * 16.0);
            const auto clip = phazite::test::addMidiClip (song, track, { start, start + phazite::BeatDuration::fromBeats (16.0) }, "Part");

            for (int n = 0; n < 64; ++n)
                phazite::test::addMidiNote (song, clip, 48 + (n * 7) % 24, phazite::BeatPosition::fromBeats (n * 0.25),
                                            phazite::BeatDuration::fromBeats (0.2), 100);

            if (! firstClip.isValid())
                firstClip = clip;
        }
    }

    // The first clip selected, so that the piano roll shows it, with the other tracks' notes as ghosts.
    REQUIRE (firstClip.isValid());
    getSelection (screen.session.getContext()).selectOnly (firstClip);
    phazite::test::dispatchMessagesUntil ([] { return false; }, 1500);
    juce::String report ("\n| The UI's work, 16 tracks, 256 clips, 16,384 notes | Time |\n|---|---|\n");

    // A parameter's change, as a knob's drag makes one at each mouse move, and what the views do with it.
    REQUIRE (synth.isValid());
    auto cutoff = phazite::makeParameterHandle (song, { synth, "cutoff" }, "Change Cutoff");
    REQUIRE (cutoff.exists());
    double total = 0.0;
    const int changes = 20;
    cutoff.beginGesture();

    for (int i = 0; i < changes; ++i)
    {
        phazite::test::dispatchPendingMessages();
        cutoff.setValue (1000.0f + 100.0f * (float) i);
        total += millisecondsOf ([] { phazite::test::dispatchPendingMessages(); });
    }

    cutoff.endGesture();
    report << "| A parameter's change, as the views handle it | " << milliseconds (total / changes) << " |\n";

    const auto bounds = screen.shell.getLocalBounds();
    report << "| The whole window painted | " << milliseconds (paintTime (screen.shell, bounds), 1) << " |\n";

    const std::function<juce::Component*(juce::Component&, const std::function<bool (juce::Component&)>&)> find =
        [&find] (juce::Component& parent, const std::function<bool (juce::Component&)>& is) -> juce::Component*
    {
        for (auto* child : parent.getChildren())
        {
            if (is (*child))
                return child;

            if (auto* found = find (*child, is))
                return found;
        }

        return nullptr;
    };

    const auto columnOf = [] (juce::Component& c)
    {
        double sum = 0.0;

        for (int i = 0; i < 10; ++i)
            sum += paintTime (c, { 200 + i * 20, 0, 11, c.getHeight() });

        return sum / 10;
    };

    report << "| An 11-px column of the window, as a playhead repaints | " << milliseconds (columnOf (screen.shell)) << " |\n";

    if (auto* playlist = find (screen.shell, [] (juce::Component& c) { return dynamic_cast<phazite::ui::Playlist*> (&c) != nullptr; }))
        report << "| ... of the playlist | " << milliseconds (columnOf (*playlist)) << " |\n";

    if (auto* pianoRoll = find (screen.shell, [] (juce::Component& c) { return dynamic_cast<phazite::ui::PianoRoll*> (&c) != nullptr; }))
        report << "| ... of the piano roll | " << milliseconds (columnOf (*pianoRoll)) << " |\n";

    // Saved, then the check for unsaved changes (the title's star, Auto Save) after what changes nothing: a notification, a
    // hundred times, the first and the mean; a note added and taken back (its clip compared); a track moved and moved back
    // (every track compared, the most one edit asks).
    auto* project = screen.session.getProject();
    REQUIRE (project != nullptr);
    REQUIRE (project->save().wasOk());
    phazite::test::dispatchMessagesUntil ([] { return false; }, 300);
    std::vector<double> checks;

    for (int i = 0; i < 100; ++i)
    {
        // A notification that changes nothing: the track renamed, the rename undone.
        {
            const phazite::UndoStep step (song, "Rename Track");
            phazite::setTrackName (song, tracks[5], "Renamed");
        }

        phazite::undo (song);
        checks.push_back (millisecondsOf ([&] { REQUIRE_FALSE (project->hasUnsavedChanges()); }));
    }

    report << "| The check for unsaved changes after a notification that changes nothing, the first / the mean of 100 | "
           << milliseconds (checks.front()) << " / "
           << milliseconds (std::accumulate (checks.begin(), checks.end(), 0.0) / (double) checks.size()) << " |\n";

    // Each edit and its Undo one after the other, checked before the message loop goes on (where the title's star would
    // check first).
    {
        const phazite::UndoStep step (song, "Add Note");
        phazite::test::addMidiNote (song, firstClip, 90, phazite::BeatPosition::fromBeats (1.1), phazite::BeatDuration::fromBeats (0.2),
                                    100);
    }

    phazite::undo (song);
    report << "| ... after a note added and taken back | "
           << milliseconds (millisecondsOf ([&] { REQUIRE_FALSE (project->hasUnsavedChanges()); })) << " |\n";

    phazite::test::dispatchPendingMessages();
    phazite::moveTracksAfter (song, { tracks[0] }, tracks[1]);
    phazite::moveTracksAfter (song, { tracks[1] }, tracks[0]);
    report << "| ... after a track moved and moved back: every track compared | "
           << milliseconds (millisecondsOf ([&] { REQUIRE_FALSE (project->hasUnsavedChanges()); })) << " |\n";
    report << "| Save | " << milliseconds (millisecondsOf ([&] { REQUIRE (project->save().wasOk()); }), 1) << " |\n";

    // Autosave: what the UI thread does (the devices' states and a copy of the song), the rest on a background thread.
    phazite::renameTrack (song, tracks[3], "Changed");
    phazite::test::dispatchPendingMessages();
    report << "| Autosave, on the UI thread | " << milliseconds (millisecondsOf ([&] { project->autosaveInBackground(); }), 1) << " |\n";
    phazite::test::runTimersUntil ([project] { return ! project->isAutosaving(); }, 10000);

    // A note moved, as a drag moves it a grid step at a time: the views, and the engine given the song again.
    phazite::test::dispatchMessagesUntil ([] { return false; }, 300);
    const auto notes = phazite::getClipNotes (song, firstClip);
    REQUIRE_FALSE (notes.empty());
    const auto note = notes.front();
    const auto contentStart = phazite::getContentStart (song, firstClip);
    double moving = 0.0;

    for (int step = 1; step <= 10; ++step)
        moving += millisecondsOf (
            [&]
            {
                phazite::moveNote (song, note.getRef(), contentStart + phazite::BeatDuration::fromBeats (0.25 * step), note.pitch);
                phazite::test::dispatchMessagesUntil ([] { return false; }, 30); // the session gives the engine the song on the loop
            });

    report << "| A note moved a step, with what follows (the views, the engine's new plan) | " << milliseconds (moving / 10 - 30.0)
           << " |\n";

    MESSAGE (report);
}

TEST_CASE ("Benchmark: frosted glass behind popups over a big song" * doctest::test_suite ("benchmark") * doctest::skip())
{
    // What a tooltip, a menu and the command search cost on their frosted glass (ui/theme/Popups.h): as each opens, what
    // is behind it painted, shrunk, blurred and made into images of the screen's kind; then the glass painted, as a repaint
    // of the popup paints it, into an image of the screen's kind (Direct2D's on Windows). Over the playlist and the piano
    // roll of 16 tracks, each of 16 clips of 4 bars with 64 notes.
    phazite::ui::LookAndFeel lookAndFeel;
    phazite::test::AppScreen screen;
    screen.session.openAtStartup();
    auto* open = phazite::findSong (screen.session.getContext());
    REQUIRE (open != nullptr);
    auto& song = *open;

    for (const auto track : phazite::ensureTracks (song, 16))
    {
        for (int c = 0; c < 16; ++c)
        {
            const auto start = phazite::BeatPosition::fromBeats (c * 16.0);
            const auto clip = phazite::test::addMidiClip (song, track, { start, start + phazite::BeatDuration::fromBeats (16.0) }, "Part");

            for (int n = 0; n < 64; ++n)
                phazite::test::addMidiNote (song, clip, 48 + (n * 7) % 24, phazite::BeatPosition::fromBeats (n * 0.25),
                                            phazite::BeatDuration::fromBeats (0.2), 100);
        }
    }

    phazite::test::dispatchMessagesUntil ([] { return false; }, 1500);
    const auto scale = juce::Component::getApproximateScaleFactorForComponent (&screen.window);
    juce::String report;
    report << "\n| Frosted glass over the song, at " << juce::String (scale * 100.0f, 0)
           << " % | Taken as it opens | Painted |\n|---|---|---|\n";

    const std::pair<const char*, juce::Point<int>> popups[] = { { "A tooltip", { 220, 30 } },
                                                                { "A menu", { 220, 320 } },
                                                                { "The command search", { 530, 480 } } };

    for (const auto& [what, size] : popups)
    {
        juce::Component popup;
        popup.setLookAndFeel (&lookAndFeel);
        popup.setBounds (juce::Rectangle<int> (size.x, size.y).withCentre (screen.window.getLocalBounds().getCentre()));
        screen.window.addChildComponent (popup);
        auto& glass = phazite::ui::FrostedGlass::putBehind (popup, phazite::ui::FrostedGlass::Shape::rounded, false);
        juce::Image target (juce::Image::ARGB, size.x, size.y, true); // the screen's kind
        double taking = 0.0, painting = 0.0;
        constexpr int times = 10;

        for (int i = 0; i < times; ++i)
        {
            taking += millisecondsOf ([&] { popup.setVisible (true); });
            painting += millisecondsOf (
                [&]
                {
                    juce::Graphics g (target); // made and finished each time, as a repaint's context is
                    glass.paintEntireComponent (g, false);
                });
            popup.setVisible (false);
        }

        report << "| " << what << ", " << size.x << " x " << size.y << " | " << milliseconds (taking / times) << " | "
               << milliseconds (painting / times) << " |\n";
        screen.window.removeChildComponent (&popup);
        popup.setLookAndFeel (nullptr);
    }

    MESSAGE (report);
}

TEST_CASE ("Benchmark: scrolling and zooming a big song" * doctest::test_suite ("benchmark") * doctest::skip())
{
    // The app's look and feel lives as long as the app, and keeps the mouse pointers (ui/theme/LookAndFeel.h); not set as
    // the default here, so that the paint times compare with those of earlier runs.
    phazite::ui::LookAndFeel lookAndFeel;
    phazite::test::AppScreen screen;
    screen.session.openAtStartup();
    auto* open = phazite::findSong (screen.session.getContext());
    REQUIRE (open != nullptr);
    auto& song = *open;

    // 100 tracks, each with 24 clips of 4 bars and 16 notes: 2,400 clips and 38,400 notes.
    const auto tracks = phazite::ensureTracks (song, 100);
    phazite::ClipID lastClip;
    int numClips = 0;

    for (const auto track : tracks)
    {
        for (int c = 0; c < 24; ++c)
        {
            const auto start = phazite::BeatPosition::fromBeats (c * 16.0);
            const auto clip = phazite::test::addMidiClip (song, track, { start, start + phazite::BeatDuration::fromBeats (16.0) }, "Part");

            for (int n = 0; n < 16; ++n)
                phazite::test::addMidiNote (song, clip, 48 + (n * 5) % 24, phazite::BeatPosition::fromBeats (n),
                                            phazite::BeatDuration::fromBeats (0.5), 100);

            lastClip = clip;
            ++numClips;
        }
    }

    REQUIRE (lastClip.isValid());
    phazite::test::dispatchMessagesUntil ([] { return false; }, 1500);
    auto* playlist = phazite::test::findAll<phazite::ui::Playlist> (screen.shell).getFirst();
    REQUIRE (playlist != nullptr);

    juce::String report;
    report << "\n| The playlist: " << (int) tracks.size() << " tracks, " << numClips << " clips, " << numClips * 16
           << " notes | The UI thread's work | The playlist painted |\n|---|---|---|\n";

    // Each step: the event, what it posts, and the playlist painted afterwards as the screen would.
    const auto measure = [&] (const juce::String& what, int steps, const std::function<void()>& step)
    {
        double work = 0.0, painting = 0.0;

        for (int i = 0; i < steps; ++i)
        {
            work += millisecondsOf (
                [&]
                {
                    step();
                    phazite::test::dispatchPendingMessages();
                });
            painting += paintTime (*playlist, playlist->getLocalBounds());
        }

        report << "| " << what << " | " << milliseconds (work / steps) << " | " << milliseconds (painting / steps) << " |\n";
    };

    phazite::test::Mouse mouse (*playlist);
    const auto centre = playlist->getLocalBounds().getCentre(); // over the tracks' lanes
    constexpr auto notch = (float) phazite::ui::wheelNotch;     // a mouse wheel's notch, as JUCE reports it
    const auto ctrl = juce::ModifierKeys::ctrlModifier, shift = juce::ModifierKeys::shiftModifier;

    auto x = 0;
    measure ("The mouse moved a pixel over the tracks", 40, [&] { mouse.moveTo (centre.translated (++x % 2, 0)); });

    // Half a row apart: from a clip's upper half, which selects a range, to its lower half, which moves it, each with its
    // own pointer.
    auto y = 0;
    measure ("The mouse moved from one half of a clip to the other", 20, [&] { mouse.moveTo (centre.translated (0, ++y % 2 * 32)); });
    measure ("A wheel notch, scrolling down", 40, [&] { mouse.wheel (centre, -notch); });
    measure ("A wheel notch, scrolling up", 40, [&] { mouse.wheel (centre, notch); });
    measure ("Shift and a wheel notch, scrolling in time", 20, [&] { mouse.wheel (centre, -notch, shift); });
    measure ("Ctrl and a wheel notch, zooming in", 10, [&] { mouse.wheel (centre, notch, ctrl); });
    measure ("Ctrl and a wheel notch, zooming out", 10, [&] { mouse.wheel (centre, -notch, ctrl); });

    // A clip moved a beat at a time, as a drag moves it: what the views do with each change.
    auto beat = phazite::getClipRange (song, lastClip).getStart();
    measure ("A clip moved a beat", 20,
             [&]
             {
                 beat = beat + phazite::BeatDuration::fromBeats (1.0);
                 phazite::moveClip (song, lastClip, beat, phazite::getClipTrack (song, lastClip));
             });

    report << "\nClip components in the playlist: " << phazite::test::findAll<phazite::ui::ClipComponent> (*playlist).size() << "\n";
    MESSAGE (report);
}

TEST_CASE ("Benchmark: a song scrolling continuously as it plays, each frame painted as the window paints it"
           * doctest::test_suite ("benchmark") * doctest::skip())
{
    // Each frame painted as the window paints it on Windows: what it asked to repaint, into one native image (Direct2D's, its
    // device held as the window holds it), in the app's look and feel, with its audio clips' waveforms, at the owner's
    // screen size (docs/archive/performance-audit.md, section 16, options 15 and 16).
    juce::Image frameImage (juce::Image::ARGB, 1920, 1080, true);
    {
        juce::Graphics g (frameImage);
    }

    phazite::ui::LookAndFeel lookAndFeel;
    juce::LookAndFeel::setDefaultLookAndFeel (&lookAndFeel);
    phazite::ui::ClipWaveforms waveforms; // as the main window has them
    juce::String report;

    {
        phazite::test::AppScreen screen (&waveforms);
        screen.window.setSize (1920, 1080);
        screen.session.openAtStartup();
        REQUIRE (screen.registry.invoke ("help.example.houseGroove")); // 122 BPM, automation lanes, audio clips
        phazite::test::dispatchMessagesUntil ([] { return false; }, 2000);
        auto* song = phazite::findSong (screen.session.getContext());
        auto* playlist = phazite::test::findAll<phazite::ui::Playlist> (screen.shell).getFirst();
        auto* lanes = playlist != nullptr ? phazite::test::findComponentWithTitle (*playlist, "Tracks") : nullptr;
        REQUIRE (song != nullptr);
        REQUIRE (lanes != nullptr);

        // As the owner played a song: scrolling continuously, at about 22 pixels a beat, so that the song moves about 0.75 of a
        // pixel a frame at 122 BPM and 60 Hz.
        playlist->setScrollingContinuously (true);
        playlist->zoomTo ({ phazite::BeatPosition(), phazite::BeatPosition::fromBeats (lanes->getParentComponent()->getWidth() / 22.0) });
        phazite::playOrStop (*song);
        REQUIRE (phazite::isSongPlaying (*song));
        auto* session = phazite::findPlayingSession (*song);
        REQUIRE (session != nullptr);

        // What each part takes to paint, as JUCE times it (ComponentListener::componentPainted()), summed over a frame.
        struct PartTimes : juce::ComponentListener
        {
            void componentPainted (juce::Component&, const juce::ComponentPaintDiagnostics& d) override
            {
                total += d.totalPaintDuration.get<juce::Milliseconds>();
                own += d.paintDuration.get<juce::Milliseconds>();
            }

            void reset() { total = own = 0.0; }
            double total = 0.0, own = 0.0;
        };

        PartTimes lanesTimes, automationTimes, barTimes, midiTimes, audioTimes;
        lanes->addComponentListener (&lanesTimes);
        std::vector<juce::Component*> automationLanes, timeBar;

        for (auto* each : phazite::test::findAll<juce::Component> (*lanes))
            if (each->getTitle().startsWith ("Automation of"))
                automationLanes.push_back (each);

        for (const auto* title : { "Timeline", "Sections", "Chords" })
            if (auto* part = phazite::test::findComponentWithTitle (*playlist, title))
                timeBar.push_back (part);

        for (auto* part : automationLanes)
            part->addComponentListener (&automationTimes);

        for (auto* part : timeBar)
            part->addComponentListener (&barTimes);

        struct Frame
        {
            double work, painted, lanes, background, automation, midi, audio, bar;
        };

        std::vector<Frame> frames;
        const auto beatsPerFrame = 122.0 / 60.0 / 60.0;
        auto beat = 64.0, time = juce::Time::getMillisecondCounterHiRes();
        playlist->showFrame (time / 1000.0);
        screen.window.takeRepaintedArea();

        for (int f = 0; f < 600; ++f)
        {
            beat += beatsPerFrame;
            time += 1000.0 / 60.0;
            // Where the song is at this frame: the tests' engine plays no blocks, so the song waits where it is put.
            session->locate (phazite::BeatPosition::fromBeats (beat));
            lanesTimes.reset();
            automationTimes.reset();
            barTimes.reset();
            midiTimes.reset();
            audioTimes.reset();

            // The clips in view, which come and go: each heard once.
            for (auto* clip : phazite::test::findAll<phazite::ui::ClipComponent> (*playlist))
            {
                auto& times = clip->getInfo().kind == phazite::ClipType::audio ? audioTimes : midiTimes;
                clip->removeComponentListener (&times);
                clip->addComponentListener (&times);
            }

            Frame frame {};
            frame.work = millisecondsOf (
                [&]
                {
                    playlist->showFrame (time / 1000.0);
                    phazite::test::dispatchPendingMessages();
                });

            const auto area = screen.window.takeRepaintedArea();
            frame.painted = millisecondsOf (
                [&]
                {
                    juce::Graphics g (frameImage);

                    if (g.reduceClipRegion (area))
                        screen.window.paintEntireComponent (g, false);
                });

            frame.lanes = lanesTimes.total;
            frame.background = lanesTimes.own;
            frame.automation = automationTimes.total;
            frame.midi = midiTimes.total;
            frame.audio = audioTimes.total;
            frame.bar = barTimes.total;
            frames.push_back (frame);
        }

        phazite::playOrStop (*song);
        lanes->removeComponentListener (&lanesTimes);

        for (auto* part : automationLanes)
            part->removeComponentListener (&automationTimes);

        for (auto* part : timeBar)
            part->removeComponentListener (&barTimes);

        const auto clips = phazite::test::findAll<phazite::ui::ClipComponent> (*playlist);
        auto kept = 0;

        for (auto* clip : clips)
        {
            clip->removeComponentListener (&midiTimes);
            clip->removeComponentListener (&audioTimes);
            kept += clip->getCachedComponentImage() != nullptr ? 1 : 0;
        }

        const auto row = [&frames, &report] (const juce::String& what, double Frame::* value)
        {
            std::vector<double> values;

            for (const auto& frame : frames)
                values.push_back (frame.*value);

            std::sort (values.begin(), values.end());
            const auto mean = std::accumulate (values.begin(), values.end(), 0.0) / (double) values.size();
            report << "| " << what << " | " << milliseconds (mean) << " | " << milliseconds (values[values.size() * 95 / 100]) << " | "
                   << milliseconds (values.back()) << " |\n";
        };

        report << "\n| Each of 600 frames, House Groove scrolling continuously at " << juce::String (playlist->getView().pixelsPerBeat, 1)
               << " pixels a beat, 1920 x 1080 | Mean | 95th percentile | Most |\n|---|---|---|---|\n";
        row ("The frame's work: the song's position shown, and what that posts", &Frame::work);
        row ("Its paint, through Direct2D, of what it asked to repaint", &Frame::painted);
        row ("... of which the lanes, with their clips and automation lanes", &Frame::lanes);
        row ("... ... the lanes' grid and sections (their own paint)", &Frame::background);
        row ("... ... the automation lanes", &Frame::automation);
        row ("... ... the MIDI clips", &Frame::midi);
        row ("... ... the audio clips", &Frame::audio);
        row ("... the ruler, the sections' strip and the chord lane", &Frame::bar);

        const auto slow = std::count_if (frames.begin(), frames.end(), [] (const Frame& f) { return f.work + f.painted > 8.0; });
        const auto slowest = std::max_element (frames.begin(), frames.end(),
                                               [] (const Frame& a, const Frame& b) { return a.work + a.painted < b.work + b.painted; });
        report << "\nFrames whose work and paint took more than half a frame (8 ms): " << (int) slow << " of " << (int) frames.size()
               << "; the slowest is frame " << (int) std::distance (frames.begin(), slowest) + 1
               << "\nAutomation lanes: " << (int) automationLanes.size() << "; clip components at the end: " << clips.size()
               << ", of which kept as pictures: " << kept << "\n";
    }

    juce::LookAndFeel::setDefaultLookAndFeel (nullptr);
    MESSAGE (report);
}

namespace
{
// A kind of component as typeid() names it, without "class " or "struct " before it.
juce::String kindName (const std::string& name)
{
    return juce::String (name).fromLastOccurrenceOf ("class ", false, false).fromLastOccurrenceOf ("struct ", false, false);
}

// The value a share of the values lie below, between the two nearest where it falls between them: the median of an
// even count is the mean of the middle two.
double percentile (std::vector<double> values, int percent)
{
    if (values.empty())
        return 0.0;

    std::sort (values.begin(), values.end());
    const auto at = (double) (values.size() - 1) * percent / 100.0;
    const auto below = (size_t) at;
    const auto above = std::min (below + 1, values.size() - 1);
    return values[below] + (values[above] - values[below]) * (at - (double) below);
}
} // namespace

TEST_CASE ("Benchmark: a frame of the window in each look and mode, painted as the window paints it" * doctest::test_suite ("benchmark")
           * doctest::skip())
{
    // The three looks (ui::Look: Classic, Porcelain, Slate), each dark and light, switched as Settings switches them
    // (LookFrames.h: the look and feel's theme, ui::refreshTheme()), so that each warms what it keeps as the app does.
    // Each frame painted as the window paints it (Direct2D on Windows; each table names what drew it), the window's
    // paint timed apart from the image's end: the song scrolling continuously as it plays, the window given the
    // display's frames as the app's window is, what each frame asked to repaint (the time line, and the top bar's
    // position and time as they change), at the owner's screen (3440 x 1440 at 180 Hz) and at 1920 x 1080 at 60 Hz; and
    // the whole window at once, as a theme switch or a window brought back repaints it, with the mixer over the Devices
    // view showing a Synth's editor, so that every material is on screen. The looks take turns, in rounds, each run
    // starting where the others did after a few frames that warm it up; then, at 3440 x 1440, where each look's paint
    // goes, by kind of component.
    using phazite::test::LookFrames;
    using phazite::ui::Look;
    using phazite::ui::ThemeMode;
    LookFrames frames;
    juce::String report;

    struct Scene
    {
        const char* name;
        LookFrames::Scene scene;
        int width, height;
        double framesPerSecond;
        int framesPerRun;
        bool breakdown; // where each look's paint goes, by kind of component
    };

    // Scrolling first: the mixing scene's layout stays.
    const Scene scenes[] = {
        { "The song scrolling continuously, 3440 x 1440 at 180 Hz", LookFrames::Scene::scrolling, 3440, 1440, 180.0, 50, true },
        { "The song scrolling continuously, 1920 x 1080 at 60 Hz", LookFrames::Scene::scrolling, 1920, 1080, 60.0, 50, false },
        { "The whole window, the mixer over a Synth's editor, 3440 x 1440", LookFrames::Scene::mixing, 3440, 1440, 60.0, 12, true },
        { "The whole window, the mixer over a Synth's editor, 1920 x 1080", LookFrames::Scene::mixing, 1920, 1080, 60.0, 12, false },
    };

    constexpr int rounds = 3, warmUp = 4;
    const std::pair<Look, const char*> looks[] = { { Look::classic, "Classic" },
                                                   { Look::porcelain, "Porcelain" },
                                                   { Look::slate, "Slate" } };
    const std::pair<ThemeMode, const char*> modes[] = { { ThemeMode::dark, "dark" }, { ThemeMode::light, "light" } };

    for (const auto& scene : scenes)
    {
        frames.show (scene.scene, scene.width, scene.height, scene.framesPerSecond);

        struct Measured
        {
            std::vector<double> paints, withEnds;
            int made = 0; // what the look made of what it keeps (getMaterialsMade()) while measured: none once warm
        };

        std::map<phazite::ui::ThemeName, Measured> measured;

        for (int round = 0; round < rounds; ++round)
        {
            for (const auto& [mode, modeName] : modes)
            {
                for (const auto& [look, lookName] : looks)
                {
                    const auto theme = phazite::ui::getThemeFor (look, mode);
                    auto& m = measured[theme];
                    frames.setTheme (theme);
                    frames.startRun();

                    for (int f = 0; f < warmUp; ++f)
                        frames.paintFrame();

                    const auto before = phazite::ui::getMaterialsMade();

                    for (int f = 0; f < scene.framesPerRun; ++f)
                    {
                        const auto frame = frames.paintFrame();
                        m.paints.push_back (frame.paint);
                        m.withEnds.push_back (frame.withEnd);
                    }

                    const auto after = phazite::ui::getMaterialsMade();
                    m.made += after.outlines - before.outlines + after.knobPictures - before.knobPictures + after.shadows - before.shadows
                              + after.glows - before.glows + after.partPictures - before.partPictures;
                }
            }
        }

        report << "\n| " << scene.name << ", " << rounds * scene.framesPerRun << " frames each, painted through "
               << frames.describeRenderer()
               << " | The window's paint: median / 95th percentile | Against Classic's in its mode | With the "
                  "image's end (Direct2D's EndDraw, JUCE's copy back): median | Kept things made once warm |\n"
                  "|---|---|---|---|---|\n";

        for (const auto& [mode, modeName] : modes)
        {
            const auto& classic = measured[phazite::ui::getThemeFor (Look::classic, mode)];
            const auto classicMedian = percentile (classic.paints, 50), classic95 = percentile (classic.paints, 95);

            for (const auto& [look, lookName] : looks)
            {
                const auto& m = measured[phazite::ui::getThemeFor (look, mode)];
                const auto median = percentile (m.paints, 50), at95 = percentile (m.paints, 95);
                report << "| " << lookName << ", " << modeName << " | " << milliseconds (median) << " / " << milliseconds (at95) << " | "
                       << juce::String (median / classicMedian, 2) << " / " << juce::String (at95 / classic95, 2) << " | "
                       << milliseconds (percentile (m.withEnds, 50)) << " | " << m.made << " |\n";
            }
        }

        if (! scene.breakdown)
            continue;

        // Where each look's paint goes in each mode: the kinds of component whose paint differs most from Classic's.
        for (const auto& [mode, modeName] : modes)
        {
            std::map<Look, std::map<std::string, double>> byKind;

            for (const auto& [look, lookName] : looks)
            {
                frames.setTheme (phazite::ui::getThemeFor (look, mode));
                frames.startRun();

                for (int f = 0; f < warmUp; ++f)
                    frames.paintFrame();

                byKind[look] = frames.paintByKind (scene.framesPerRun);
            }

            std::map<std::string, double> difference; // the most a look's own paint exceeds Classic's
            std::map<Look, double> totals;
            const auto& classicKinds = byKind[Look::classic];

            for (const auto& [look, kinds] : byKind)
            {
                for (const auto& [kind, ms] : kinds)
                {
                    totals[look] += ms;
                    const auto classicMs = classicKinds.contains (kind) ? classicKinds.at (kind) : 0.0;
                    difference[kind] = std::max (difference[kind], ms - classicMs);
                }
            }

            std::vector<std::pair<double, std::string>> ranked;

            for (const auto& [kind, more] : difference)
                ranked.emplace_back (more, kind);

            std::sort (ranked.rbegin(), ranked.rend());
            report << "\n| " << scene.name << ", " << modeName
                   << ": each kind's own paint a frame, and the time between the paints | Classic | Porcelain | Slate |\n"
                   << "|---|---|---|---|\n";

            for (size_t i = 0; i < std::min<size_t> (12, ranked.size()); ++i)
            {
                const auto& kind = ranked[i].second;
                report << "| " << kindName (kind);

                for (const auto& [look, lookName] : looks)
                    report << " | " << milliseconds (byKind[look].contains (kind) ? byKind[look][kind] : 0.0, 3);

                report << " |\n";
            }

            report << "| Every kind | " << milliseconds (totals[Look::classic], 3) << " | " << milliseconds (totals[Look::porcelain], 3)
                   << " | " << milliseconds (totals[Look::slate], 3) << " |\n";
        }
    }

    MESSAGE (report);
}

TEST_CASE ("Benchmark: the mouse moving over the playlist while the song scrolls continuously, at the display's pace"
           * doctest::test_suite ("benchmark") * doctest::skip())
{
    // The owner, 2026-11-07: "when i move my mouse around on top of the playlist though, i can get visual stuttering". Frames
    // at 60 Hz in real time, so that timers run as in the app, with the mouse moving over the track headers and the lanes
    // between them as Windows reports it (four moves a frame) for two seconds, then resting for one, as a hand does; first
    // without the window's tooltips, then with them, on frosted glass as the main window has them (docs/archive/performance-audit.md,
    // section 16).
    juce::Image frameImage (juce::Image::ARGB, 1920, 1080, true);
    {
        juce::Graphics g (frameImage);
    }

    phazite::ui::LookAndFeel lookAndFeel;
    juce::LookAndFeel::setDefaultLookAndFeel (&lookAndFeel);
    juce::String report;

    {
        phazite::test::AppScreen screen;
        screen.window.setSize (1920, 1080);
        screen.session.openAtStartup();
        REQUIRE (screen.registry.invoke ("help.example.houseGroove"));
        phazite::test::dispatchMessagesUntil ([] { return false; }, 2000);
        auto* song = phazite::findSong (screen.session.getContext());
        auto* playlist = phazite::test::findAll<phazite::ui::Playlist> (screen.shell).getFirst();
        auto* lanes = playlist != nullptr ? phazite::test::findComponentWithTitle (*playlist, "Tracks") : nullptr;
        REQUIRE (song != nullptr);
        REQUIRE (lanes != nullptr);
        playlist->setScrollingContinuously (true);
        playlist->zoomTo ({ phazite::BeatPosition(), phazite::BeatPosition::fromBeats (lanes->getParentComponent()->getWidth() / 22.0) });
        phazite::test::dispatchPendingMessages();
        std::unique_ptr<phazite::ui::Tooltips> tips;

        // A tooltip shown over the lanes: what showing it takes, with the clips under it kept as pictures and without.
        const auto timeTips = [&]
        {
            std::vector<double> times;
            const auto centre = lanes->localPointToGlobal (lanes->getLocalBounds().getCentre());

            for (int i = 0; i < 20; ++i)
            {
                const auto at = centre + juce::Point<int> ((i % 5) * 120 - 240, (i % 4) * 48 - 96);
                times.push_back (millisecondsOf ([&] { tips->displayTip (at, "A tip over the clips, " + juce::String (i)); }));
                tips->hideTip();
            }

            std::sort (times.begin(), times.end());
            return times;
        };

        tips = std::make_unique<phazite::ui::Tooltips> (screen.window, true);
        const auto overPictures = timeTips();

        for (auto* clip : phazite::test::findAll<phazite::ui::ClipComponent> (*playlist))
            clip->setBufferedToImage (false); // until the view moves

        const auto overClips = timeTips();
        tips = nullptr;
        report << "\n| A tooltip shown over the lanes, on frosted glass (20 times) | Median | Most |\n|---|---|---|\n"
               << "| Over clips kept as pictures | " << milliseconds (overPictures[10]) << " | " << milliseconds (overPictures.back())
               << " |\n| Over clips painted afresh | " << milliseconds (overClips[10]) << " | " << milliseconds (overClips.back())
               << " |\n";

        // The frames, paced as the display's: a frame's work (the mouse's moves before it, the song's position shown and what
        // that posts) and its paint, and the frames missed while one took longer than a frame.
        const auto area =
            juce::Rectangle<int> (0, lanes->getParentComponent()->getY(), playlist->getWidth(), lanes->getHeight()).reduced (8);
        const auto pathAt = [area] (int step)
        {
            const auto t = step * 0.003;
            return juce::Point<int> (area.getCentreX() + juce::roundToInt (area.getWidth() * 0.5 * std::sin (t * 0.9)),
                                     area.getCentreY() + juce::roundToInt (area.getHeight() * 0.5 * std::sin (t * 0.37)));
        };

        const auto run = [&] (const juce::String& name, bool moving)
        {
            phazite::playOrStop (*song);
            REQUIRE (phazite::isSongPlaying (*song));
            auto* session = phazite::findPlayingSession (*song);
            REQUIRE (session != nullptr);
            phazite::test::Mouse mouse (*playlist);
            std::vector<double> work, paint, moves, windowPaints;
            auto missed = 0, shows = 0, over = 0;
            auto showing = false;
            auto beat = 64.0;
            constexpr double interval = 1000.0 / 60.0;
            auto due = juce::Time::getMillisecondCounterHiRes();

            for (int f = 0; f < 1200; ++f)
            {
                due += interval;

                while (juce::Time::getMillisecondCounterHiRes() < due)
                    std::this_thread::yield();

                beat += 122.0 / 60.0 / 60.0;
                session->locate (phazite::BeatPosition::fromBeats (beat));

                work.push_back (millisecondsOf (
                    [&]
                    {
                        if (moving && f % 180 < 120)
                            for (int m = 0; m < 4; ++m)
                                moves.push_back (millisecondsOf ([&] { mouse.moveTo (pathAt (f * 4 + m)); }));

                        playlist->showFrame (due / 1000.0);
                        phazite::test::dispatchPendingMessages();
                    }));

                const auto repainted = screen.window.takeRepaintedArea();
                // The window's paint, and with it what the image costs as its Graphics goes: JUCE copies a Direct2D image back
                // from the graphics card then (its persistent backup), waiting for the card, which a window's frame doesn't.
                auto windowPaint = 0.0;

                paint.push_back (millisecondsOf (
                    [&]
                    {
                        juce::Graphics g (frameImage);

                        if (g.reduceClipRegion (repainted))
                            windowPaint = millisecondsOf ([&] { screen.window.paintEntireComponent (g, false); });
                    }));

                windowPaints.push_back (windowPaint);
                over += work.back() + windowPaint > 8.0 ? 1 : 0;
                shows += tips != nullptr && tips->isVisible() && ! showing ? 1 : 0;
                showing = tips != nullptr && tips->isVisible();

                // The vertical blanks that went by meanwhile.
                for (const auto now = juce::Time::getMillisecondCounterHiRes(); due + interval < now; due += interval)
                    ++missed;
            }

            phazite::playOrStop (*song);
            const auto row = [&report] (const juce::String& what, std::vector<double> values)
            {
                std::sort (values.begin(), values.end());
                const auto mean = std::accumulate (values.begin(), values.end(), 0.0) / (double) values.size();
                report << " | " << what << " " << milliseconds (mean) << " / " << milliseconds (values[values.size() * 95 / 100]) << " / "
                       << milliseconds (values.back());
            };

            report << "| " << name;

            if (moves.empty())
                report << " | -";
            else
                row ("", moves);

            row ("", work);
            row ("", windowPaints);
            row ("", paint);
            report << " | " << over << " | " << missed << " | " << shows << " |\n";
        };

        // The mouse still again after it moved: the image's copy back from the graphics card grows as a run goes on, the mouse
        // moving or not (2026-11-16), so the window's paint is its own column.
        report << "\n| 1,200 frames at 60 Hz, House Groove scrolling continuously, the mouse moving over the playlist | A move of the "
                  "mouse, mean / 95th percentile / most | A frame's work, with its moves | The window's paint | Its paint with the "
                  "image copied back from the graphics card | Frames whose work and the window's paint took over 8 ms | Frames "
                  "missed | Tooltips shown |\n|---|---|---|---|---|---|---|---|\n";
        run ("The mouse still", false);
        run ("Without tooltips", true);
        run ("The mouse still again", false);
        tips = std::make_unique<phazite::ui::Tooltips> (screen.window, true);
        run ("With the window's tooltips", true);
        tips = nullptr;
    }

    juce::LookAndFeel::setDefaultLookAndFeel (nullptr);
    MESSAGE (report);
}

TEST_CASE ("Benchmark: the time bar's overview dragged, at each of the mouse's reports and at the display's frames"
           * doctest::test_suite ("benchmark") * doctest::skip())
{
    // The owner, 2026-11-16: "when scrolling the horizontal bar on a playlist song, it can be visually choppy/laggy". The
    // part in view dragged along the overview a pixel at each of the mouse's reports, as a hand moving it gives them, sixteen
    // a frame (a mouse that reports a thousand times a second, a display at 60 Hz): each report's work on the message
    // thread, a frame's own work, and its paint through Direct2D of what was asked to repaint. JUCE takes every report
    // Windows gives, and a frame paints only once Windows has no report waiting, so a frame bears its paint and the work of
    // every report since the last. First as it was until that day, each report moving the view (a window that gets no frames
    // still does); then as the app does it, the view moved at the display's frames (TimelineEditor::scrollViewTo()).
    juce::Image frameImage (juce::Image::ARGB, 1920, 1080, true);
    {
        juce::Graphics g (frameImage);
    }

    phazite::ui::LookAndFeel lookAndFeel;
    juce::LookAndFeel::setDefaultLookAndFeel (&lookAndFeel);
    phazite::ui::ClipWaveforms waveforms; // as the main window has them
    juce::String report;

    {
        phazite::test::AppScreen screen (&waveforms);
        screen.window.setSize (1920, 1080);
        screen.session.openAtStartup();
        REQUIRE (screen.registry.invoke ("help.example.houseGroove"));
        phazite::test::dispatchMessagesUntil ([] { return false; }, 2000);
        auto* playlist = phazite::test::findAll<phazite::ui::Playlist> (screen.shell).getFirst();
        auto* lanes = playlist != nullptr ? phazite::test::findComponentWithTitle (*playlist, "Tracks") : nullptr;
        REQUIRE (lanes != nullptr);
        playlist->zoomTo ({ phazite::BeatPosition(), phazite::BeatPosition::fromBeats (lanes->getParentComponent()->getWidth() / 22.0) });
        phazite::test::dispatchPendingMessages();
        auto* overviewFound = phazite::test::findComponentWithTitle (*playlist, "Overview");
        REQUIRE (overviewFound != nullptr);
        auto& overview = *overviewFound;

        // A first paint, which makes the clips' pictures.
        {
            juce::Graphics g (frameImage);
            screen.window.paintEntireComponent (g, false);
        }

        screen.window.takeRepaintedArea();

        struct Times
        {
            std::vector<double> reports, frames, paints;
            double songPixels = 0.0; // the song's pixels a pixel of the bar
        };

        // Along the overview and back, a pixel a report, a frame after each sixteen, and frames on until the view rests.
        auto seconds = 100.0;
        const auto run = [&] (bool atFrames)
        {
            constexpr int distance = 480, reportsPerFrame = 16;
            const auto startX = 40, y = overview.getHeight() / 2;
            Times times;
            playlist->setScrollingAtFrames (atFrames);
            phazite::test::Mouse mouse (overview);
            mouse.setEventInterval (1);
            mouse.press ({ startX, y });
            phazite::test::dispatchPendingMessages();
            screen.window.takeRepaintedArea();
            const auto viewBefore = playlist->getView().start.inBeats();
            auto farthest = viewBefore;

            const auto frame = [&]
            {
                seconds += 1.0 / 60.0;
                times.frames.push_back (millisecondsOf (
                    [&]
                    {
                        playlist->showFrame (seconds);
                        phazite::test::dispatchPendingMessages();
                    }));
                const auto repainted = screen.window.takeRepaintedArea();
                juce::Graphics g (frameImage);

                if (g.reduceClipRegion (repainted))
                    times.paints.push_back (millisecondsOf ([&] { screen.window.paintEntireComponent (g, false); }));
            };

            for (int step = 1; step <= distance * 2; ++step)
            {
                const auto x = startX + (step <= distance ? step : distance * 2 - step);
                times.reports.push_back (millisecondsOf (
                    [&]
                    {
                        mouse.dragTo ({ x, y });
                        phazite::test::dispatchPendingMessages();
                    }));
                farthest = std::max (farthest, playlist->getScrollTarget().inBeats());

                if (step % reportsPerFrame == 0)
                    frame();
            }

            mouse.release();

            for (int rest = 0; rest < 30; ++rest)
                frame();

            playlist->setScrollingAtFrames (false);
            times.songPixels = (farthest - viewBefore) * playlist->getView().pixelsPerBeat / distance;
            return times;
        };

        const auto stats = [] (std::vector<double> values)
        {
            std::sort (values.begin(), values.end());
            const auto mean = std::accumulate (values.begin(), values.end(), 0.0) / (double) std::max<size_t> (1, values.size());
            return std::array<double, 3> { mean, values.empty() ? 0.0 : values[values.size() * 95 / 100],
                                           values.empty() ? 0.0 : values.back() };
        };

        const auto atReports = run (false), atFrames = run (true);
        report << "\nHouse Groove, 1920 x 1080, " << juce::String (playlist->getView().pixelsPerBeat, 1)
               << " pixels a beat: the overview's part in view dragged. A pixel of the bar moves the song "
               << juce::String (atReports.songPixels, 1) << " pixels.\n"
               << "\n| Mean / 95th percentile / most | Each report moving the view | The view moved at the display's frames "
                  "|\n|---|---|---|\n";

        const auto row = [&] (const juce::String& what, std::vector<double> Times::* values)
        {
            const auto before = stats (atReports.*values), after = stats (atFrames.*values);
            report << "| " << what << " | " << milliseconds (before[0]) << " / " << milliseconds (before[1]) << " / "
                   << milliseconds (before[2]) << " | " << milliseconds (after[0]) << " / " << milliseconds (after[1]) << " / "
                   << milliseconds (after[2]) << " |\n";
        };

        row ("A report of the mouse", &Times::reports);
        row ("A frame's own work: the view moved, and what that posts", &Times::frames);
        row ("A frame's paint, through Direct2D, of what was asked to repaint", &Times::paints);

        for (const auto rate : { 125, 500, 1000 })
        {
            const auto each = rate / 60.0;
            const auto load = [&] (const Times& times, int at)
            { return each * stats (times.reports)[(size_t) at] + stats (times.frames)[(size_t) at] + stats (times.paints)[(size_t) at]; };
            report << "| A frame's reports, work and paint at " << rate << " reports a second (" << juce::String (each, 1)
                   << " a frame), of its 16.7 ms: mean / at the 95th percentiles | " << milliseconds (load (atReports, 0)) << " / "
                   << milliseconds (load (atReports, 1)) << " | " << milliseconds (load (atFrames, 0)) << " / "
                   << milliseconds (load (atFrames, 1)) << " |\n";
        }
    }

    juce::LookAndFeel::setDefaultLookAndFeel (nullptr);
    MESSAGE (report);
}

TEST_CASE ("Benchmark: starting up, and the window at rest" * doctest::test_suite ("benchmark") * doctest::skip())
{
    // Starting up as Main.cpp and MainWindow do, but for the process itself and the audio device, which the tests' engine
    // context opens once: the services, the commands and the window's content; the project the first start opens, shown;
    // and an example song opened from Help, shown.
    phazite::ui::LookAndFeel lookAndFeel;
    juce::String report ("\n| Starting up, and at rest | |\n|---|---|\n");
    std::unique_ptr<phazite::test::AppScreen> screen;
    report << "| The services, the commands and the window's content | "
           << milliseconds (millisecondsOf ([&] { screen = std::make_unique<phazite::test::AppScreen>(); }), 1) << " |\n";
    report << "| The first start's project, open and the window painted | "
           << milliseconds (millisecondsOf (
                                [&]
                                {
                                    screen->session.openAtStartup();
                                    phazite::test::dispatchPendingMessages();
                                    paintTime (screen->shell, screen->shell.getLocalBounds());
                                }),
                            1)
           << " |\n";
    report << "| An example song (House Groove, 80 bars) opened from Help and the window painted | "
           << milliseconds (millisecondsOf (
                                [&]
                                {
                                    REQUIRE (screen->registry.invoke ("help.example.houseGroove"));
                                    phazite::test::dispatchPendingMessages();
                                    paintTime (screen->shell, screen->shell.getLocalBounds());
                                }),
                            1)
           << " |\n";

    // At rest with the song open and stopped: what the window asks to repaint, and the process's CPU (the tests' process,
    // with no audio device: the message thread's timers and the threads that wait). The message thread waits as the app's
    // message loop does, asleep until a message comes, then dispatches what there is.
    const auto rest = [] (double milliseconds)
    {
        const auto until = juce::Time::getMillisecondCounterHiRes() + milliseconds;

        for (auto now = juce::Time::getMillisecondCounterHiRes(); now < until; now = juce::Time::getMillisecondCounterHiRes())
            if (phazite::test::waitForMessages ((int) (until - now) + 1))
                phazite::test::dispatchWaitingMessages();
    };

    rest (2000.0);
    screen->window.takeRepaintedArea();
    const auto cpuBefore = phazite::test::getProcessCpuSeconds(), messageThreadBefore = phazite::test::getThreadCpuSeconds();
    const auto start = juce::Time::getMillisecondCounterHiRes();
    rest (5000.0);
    const auto seconds = (juce::Time::getMillisecondCounterHiRes() - start) / 1000.0;
    const auto cpu = (phazite::test::getProcessCpuSeconds() - cpuBefore) / seconds;
    const auto messageThread = (phazite::test::getThreadCpuSeconds() - messageThreadBefore) / seconds;
    const auto repainted = screen->window.takeRepaintedArea().getBounds();
    report << "| At rest for 5 s: the process's CPU | " << juce::String (cpu * 100.0, 2) << " % of a core |\n";
    report << "| ... of which the message thread's | " << juce::String (messageThread * 100.0, 2) << " % of a core |\n";
    report << "| At rest for 5 s: asked to repaint | "
           << (repainted.isEmpty() ? juce::String ("nothing")
                                   : juce::String (repainted.getWidth()) + " x " + juce::String (repainted.getHeight()) + " px")
           << " |\n";
    screen = nullptr;

    // The first start of the window above is the first in the process too (fonts, text shaping, icons), which swings by
    // several milliseconds from run to run: the same made again ten times, the median.
    std::vector<double> again;

    for (int i = 0; i < 10; ++i)
    {
        again.push_back (millisecondsOf ([&] { screen = std::make_unique<phazite::test::AppScreen>(); }));
        screen = nullptr;
    }

    std::sort (again.begin(), again.end());
    report << "| The services, the commands and the window's content again, the median of 10 | " << milliseconds (again[5], 1) << " |\n";
    MESSAGE (report);
}

TEST_CASE ("Benchmark: a device's graph repainted, its curve kept or worked out again" * doctest::test_suite ("benchmark")
           * doctest::skip())
{
    // Known bug 130: the EQ worked its curves out at each repaint (30 a second while its analyzer moves), the reverb its tail's
    // shape at each of its own. Each graph painted 200 times into a software image (paintTime()): with its values as they
    // were, as it repaints now that it keeps its curve, and with a value changed before each paint, as every repaint worked
    // it out before. And the sampler's sound drawn, a repaint as a voice plays makes it.
    phazite::test::TestSong song;
    constexpr int paints = 200;
    juce::String report = "| Graph | Kept | Worked out again |\n|---|---|---|\n";

    const auto measure = [&report] (const juce::String& name, juce::Component& graph, const std::function<void (int)>& change)
    {
        auto kept = 0.0, again = 0.0;

        for (int i = 0; i < paints; ++i)
        {
            change (-1); // as it was
            kept += paintTime (graph, graph.getLocalBounds());
        }

        for (int i = 0; i < paints; ++i)
        {
            change (i);
            again += paintTime (graph, graph.getLocalBounds());
        }

        report << "| " << name << " | " << milliseconds (kept / paints, 3) << " | " << milliseconds (again / paints, 3) << " |\n";
    };

    {
        const auto id = addDevice (*phazite::findSong (song.context), song.firstTrack, dev::Equalizer::typeID);
        phazite::ui::EqEditor editor (phazite::getDeviceHandle (song.context, id));
        phazite::test::TestWindow window (editor, editor.getWidth(), editor.getHeight());
        auto gain = phazite::getParameter (song.context, { id, "band4Gain" });
        measure ("EQ", editor.getGraph(),
                 [&] (int i)
                 {
                     gain.setValue (i < 0 ? 0.0f : (i % 2 == 0 ? 1.0f : 2.0f));
                     editor.refresh();
                 });
    }

    {
        const auto id = addDevice (*phazite::findSong (song.context), song.firstTrack, dev::Reverb::typeID);
        phazite::ui::ReverbEditor editor (phazite::getDeviceHandle (song.context, id));
        phazite::test::TestWindow window (editor, editor.getWidth(), editor.getHeight());
        auto decay = phazite::getParameter (song.context, { id, "decay" });
        measure ("Reverb", editor.getGraph(),
                 [&] (int i)
                 {
                     decay.setValue (i < 0 ? 2.0f : (i % 2 == 0 ? 2.5f : 3.0f));
                     editor.refresh();
                 });
    }

    {
        const auto id = song.setInstrument (song.firstTrack, dev::Sampler::typeID);
        phazite::ui::SamplerEditor editor (phazite::getDeviceHandle (song.context, id));
        phazite::test::TestWindow window (editor, editor.getWidth(), editor.getHeight());
        auto start = phazite::getParameter (song.context, { id, "start" });
        measure ("Sampler's sound", editor.getSampleView(),
                 [&] (int i)
                 {
                     start.setValue (i < 0 ? 0.0f : (i % 2 == 0 ? 0.1f : 0.2f));
                     editor.refresh();
                 });
    }

    MESSAGE (report);
}

//==============================================================================
TEST_CASE ("Benchmark: what a branch switch and a merge spend on the message thread, by part" * doctest::test_suite ("benchmark")
           * doctest::skip())
{
    // What is left of known bug 126: a switch and the start of a merge read whole songs on the message thread. Their parts
    // timed on their own beside the whole: the song left on the branch split into pieces (and written: its pieces are the
    // store's already but its own), a commit's song read, and what is left of the whole (the song made the other's, and
    // what plays it compiled again; the merge's three-way merge).
    phazite::test::TestSong s;
    const auto built = phazite::test::buildBenchmarkSong (s, 32, 64.0);
    auto& song = *phazite::findSong (s.context);
    auto* history = phazite::getVersionHistory (s.context);
    const auto save = [] (std::function<void (bool)> then) { then (true); };
    const auto commit = [&]
    {
        REQUIRE (phazite::test::waitForVersionHistory (s.context));
        std::optional<juce::Result> result;
        REQUIRE (phazite::saveVersion (s.context, [&result] (juce::Result r) { result = r; }));
        REQUIRE (phazite::test::dispatchMessagesUntil ([&result] { return result.has_value(); }, phazite::test::versionHistoryTimeout));
        REQUIRE (phazite::test::waitForVersionHistory (s.context));
        return phazite::getLastVersion (s.context)->id;
    };

    commit();
    const auto main = phazite::getCurrentBranch (s.context)->id;
    REQUIRE (phazite::newBranch (s.context, {}, save));
    const auto idea = phazite::getCurrentBranch (s.context)->id;
    phazite::setChannelVolume (song, built.tracks[1], -9.0f);
    const auto theirs = commit();
    REQUIRE (phazite::test::finished (s.context, [&] { return phazite::switchBranch (s.context, main, save); }));
    phazite::setChannelVolume (song, built.tracks[2], -3.0f);
    commit();
    phazite::setChannelVolume (song, built.tracks[3], -2.0f); // a change left on main as it switches

    const auto time = [] (const std::function<void()>& work)
    {
        const auto start = juce::Time::getMillisecondCounterHiRes();
        work();
        return juce::Time::getMillisecondCounterHiRes() - start;
    };

    const auto split = time ([&] { juce::ignoreUnused (phazite::splitSong (phazite::getSongState (song))); }); // as a commit cuts it
    const auto read = time ([&] { juce::ignoreUnused (history->readSong (theirs)); });
    const auto made = time ([&] { juce::ignoreUnused (phazite::makeSong (phazite::test::copyWholeSong (song))); });

    // Each command to its end (known bug 126: they read on the history's thread, and take what they read in after): how long its
    // call kept the message thread, the longest any one message kept it after (taking it in among them), and the whole.
    struct Kept
    {
        double call = 0.0, longest = 0.0, whole = 0.0;
    };

    const auto keep = [history, &s] (const std::function<bool()>& command)
    {
        Kept kept;
        const auto start = juce::Time::getMillisecondCounterHiRes();
        REQUIRE (command());
        kept.call = juce::Time::getMillisecondCounterHiRes() - start;

        while (history->isReadingForCommand() && juce::Time::getMillisecondCounterHiRes() - start < phazite::test::versionHistoryTimeout)
        {
            const auto before = juce::Time::getMillisecondCounterHiRes();
            phazite::test::dispatchPendingMessages();
            kept.longest = juce::jmax (kept.longest, juce::Time::getMillisecondCounterHiRes() - before);
        }

        kept.whole = juce::Time::getMillisecondCounterHiRes() - start;
        REQUIRE (history->didLastReading());
        REQUIRE (phazite::test::waitForVersionHistory (s.context));
        return kept;
    };

    const auto describe = [] (const Kept& kept)
    { return juce::String (kept.call, 1) + " + " + juce::String (kept.longest, 1) + " ms of " + juce::String (kept.whole, 1) + " ms"; };

    const auto splitsBefore = phazite::countSongsSplit().onMessageThread;
    auto songsRead = phazite::VersionStore::countSongsRead();
    const auto toIdea = keep ([&] { return phazite::switchBranch (s.context, idea, save); });
    const auto back = keep ([&] { return phazite::switchBranch (s.context, main, save); });
    const auto switchReads = phazite::VersionStore::countSongsRead().onMessageThread - songsRead.onMessageThread;
    const auto switchSplits = phazite::countSongsSplit().onMessageThread - splitsBefore;

    songsRead = phazite::VersionStore::countSongsRead();
    const auto merge = keep ([&] { return phazite::startMerge (s.context, theirs); });
    const auto mergeReads = phazite::VersionStore::countSongsRead().onMessageThread - songsRead.onMessageThread;

    MESSAGE ("32 tracks, 64 beats, the message thread kept by the call + the longest message after, of the whole: a switch "
             << describe (toIdea) << " (back " << describe (back) << "), reading " << switchReads << " songs and splitting " << switchSplits
             << " on the message thread; the song split into pieces " << split << " ms; a commit's song read (with the loader's checks) "
             << read << " ms; the start of a merge " << describe (merge) << ", reading " << mergeReads
             << " songs; a song made of a commit's (what a DAWproject import does on the message thread) " << made << " ms");
}

namespace
{
// What a piece of work costs on the calling thread: its allocations (PerformanceCounts.h: in the Windows Debug and Linux
// builds), and the shortest of three runs' times.
struct MergeCost
{
    int allocations = 0;
    double milliseconds = 0.0;
};

MergeCost costOf (const std::function<void()>& work)
{
    MergeCost cost;
    cost.allocations = phazite::test::countAllocations (work).value_or (-1);
    cost.milliseconds = 1.0e9;

    for (int run = 0; run < 3; ++run)
    {
        const auto start = juce::Time::getMillisecondCounterHiRes();
        work();
        cost.milliseconds = std::min (cost.milliseconds, juce::Time::getMillisecondCounterHiRes() - start);
    }

    return cost;
}

// A merge's list and Merge's merge of three songs, as the versions make them (VersionsModel.cpp: workOutMerge(), takeMergeIn()),
// measured three ways: the tree form, as the versions merged before they merged states (ReferenceMerge.h: the list merged the
// store's trees; Merge merged them again and read its song); the first form of the values' merge (the list read the parting's and
// the other's states, wrote the three songs and merged them whole; Merge wrote them again, merged them and read its song); and
// now (the list reads the states as the history reads a version's, its pieces joined as a Document and read into a state,
// SongPieces.h: joinSongInPart(), with no tree; writes the three once and finds the clashes alone; Merge merges the list's
// written songs and reads its song). The songs' trees, for the forms before, as the store reads a version's (MergeAlike.h:
// readAsVersion()), this side's as it writes itself.
juce::String measureMerge (const juce::String& name, const phazite::SongState& base, const phazite::SongState& ours,
                           const phazite::SongState& theirs)
{
    const auto baseTree = phazite::test::readAsVersion (base), theirsTree = phazite::test::readAsVersion (theirs);
    const auto oursTree = phazite::writeSongTree (ours);
    const auto lines = phazite::findChanges (baseTree, theirsTree);
    const auto floor = std::max ({ phazite::findNextID (baseTree), phazite::findNextID (oursTree), phazite::findNextID (theirsTree) });
    std::uint64_t next = floor;
    const std::function<std::uint64_t()> makeID = [&next] { return next++; };
    const auto baseState = std::optional (phazite::readSongTree (baseTree));
    const auto theirsState = phazite::readSongTree (theirsTree);
    const auto baseParts = phazite::splitSong (base), theirsParts = phazite::splitSong (theirs);

    // A version's song as the history reads it for a merge (VersionHistory.h: readCommitSongInPart()).
    const auto readVersion = [] (const phazite::SongPieces& pieces)
    {
        const auto read = phazite::joinSongInPart (
            pieces.song,
            [&pieces] (const juce::String& piece)
            {
                const auto found = pieces.pieces.find (piece);
                return found != pieces.pieces.end() ? std::optional<juce::MemoryBlock> (found->second) : std::nullopt;
            },
            nullptr, nullptr, {}, nullptr, phazite::JoinedAs::commit);
        REQUIRE (read.has_value());
        return read->state;
    };

    // The same as the list read it while the store gave trees: the version's song joined and written as a tree
    // (VersionStore::readSong()), then read into a state.
    const auto readVersionAsTree = [] (const phazite::SongPieces& pieces)
    {
        return phazite::readSongTree (phazite::test::toTree (phazite::joinSong (
            pieces.song,
            [&pieces] (const juce::String& piece)
            {
                const auto found = pieces.pieces.find (piece);
                return found != pieces.pieces.end() ? std::optional<juce::MemoryBlock> (found->second) : std::nullopt;
            },
            nullptr, nullptr, {}, nullptr, phazite::JoinedAs::commit)));
    };

    const auto treeList = costOf (
        [&]
        {
            next = floor;
            phazite::reference::mergeSongs (baseTree, oursTree, theirsTree, lines, makeID);
        });
    const auto treeMerge = costOf (
        [&]
        {
            next = floor;
            const auto merged = phazite::reference::mergeSongs (baseTree, oursTree, theirsTree, lines, makeID);
            phazite::readSongTreeInPart (merged.song);
        });

    const auto firstList = costOf (
        [&]
        {
            next = floor;
            const auto b = std::optional (phazite::readSongTree (baseTree));
            const auto t = phazite::readSongTree (theirsTree);
            phazite::mergeSongs (b, ours, t, lines, makeID);
        });
    const auto firstMerge = costOf (
        [&]
        {
            next = floor;
            phazite::mergeSongs (baseState, ours, theirsState, lines, makeID);
        });

    phazite::MergeWritten written;
    const auto nowList = costOf (
        [&]
        {
            next = floor;
            const auto b = std::optional (readVersion (baseParts));
            const auto t = readVersion (theirsParts);
            written = phazite::writeForMerge (b, ours, t);
            phazite::findMergeClashes (b, ours, t, lines, makeID, &written);
        });
    const auto nowMerge = costOf (
        [&]
        {
            next = floor;
            phazite::mergeSongs (baseState, ours, theirsState, lines, makeID, &written);
        });

    // Now's list by its parts: the two states read of the versions' pieces, the three songs written, and the clashes found.
    const auto reads = costOf (
        [&]
        {
            readVersion (baseParts);
            readVersion (theirsParts);
        });
    const auto readsAsTrees = costOf (
        [&]
        {
            readVersionAsTree (baseParts);
            readVersionAsTree (theirsParts);
        });
    const auto writes = costOf ([&] { written = phazite::writeForMerge (baseState, ours, theirsState); });
    const auto clashes = costOf (
        [&]
        {
            next = floor;
            phazite::findMergeClashes (baseState, ours, theirsState, lines, makeID, &written);
        });

    const auto row = [] (const juce::String& what, const MergeCost& list, const MergeCost& merge)
    {
        return "  " + what + ": the list " + juce::String (list.allocations) + " allocations, " + juce::String (list.milliseconds, 1)
               + " ms; Merge " + juce::String (merge.allocations) + " allocations, " + juce::String (merge.milliseconds, 1) + " ms\n";
    };

    const auto part = [] (const juce::String& what, const MergeCost& cost)
    { return what + " " + juce::String (cost.allocations) + " allocations, " + juce::String (cost.milliseconds, 1) + " ms"; };

    return name + "\n" + row ("the tree form", treeList, treeMerge) + row ("the values' first form", firstList, firstMerge)
           + row ("now", nowList, nowMerge) + "  now's list by its parts: " + part ("the states read", reads)
           + " (as trees, as the list read them before: " + part ("", readsAsTrees).trimStart() + "); " + part ("the three written", writes)
           + "; " + part ("the clashes found", clashes) + "\n";
}

// Three songs of a merge from one: the song as the parting, and two lines of it, each changed by edit (its side, 0 or 1).
struct MergeLines
{
    phazite::SongState base, ours, theirs;
};

MergeLines makeMergeLines (const phazite::SongState& parting, const std::function<void (phazite::Song&, int)>& edit)
{
    MergeLines lines { parting, {}, {} };

    for (int side = 0; side < 2; ++side)
    {
        auto line = phazite::makeSong (parting);

        {
            const phazite::UndoStep step (*line, "Line");
            edit (*line, side);
        }

        (side == 0 ? lines.ours : lines.theirs) = phazite::getSongState (*line);
    }

    return lines;
}
} // namespace

TEST_CASE ("Benchmark: a merge's list and Merge's merge, as trees and as states, of the speed gate's song and of a song of 2,000 "
           "MIDI clips with notes"
           * doctest::test_suite ("benchmark") * doctest::skip())
{
    using phazite::test::at;
    using phazite::test::lasting;
    juce::String report;

    // The speed gate's song (PerformanceGateTests.cpp: a branch switch, a whole version's restore, the start of a merge...):
    // four tracks of 8 beats; each line turns a track of its own down.
    {
        phazite::test::TestSong s;
        const auto built = phazite::test::buildBenchmarkSong (s, 4, 8.0);
        const auto lines = makeMergeLines (phazite::getSongState (*phazite::findSong (s.context)), [&built] (phazite::Song& song, int side)
                                           { phazite::setChannelVolume (song, built.tracks[(size_t) (1 + side)], -9.0f); });
        report += measureMerge ("The speed gate's song", lines.base, lines.ours, lines.theirs);
    }

    // 20 tracks of 100 MIDI clips with 8 notes each; each line turns a track of its own down and moves a note of its own.
    {
        auto song = phazite::createSong();
        const auto tracks = phazite::ensureTracks (*song, 20);

        for (const auto track : tracks)
        {
            for (int c = 0; c < 100; ++c)
            {
                const auto clip = phazite::insertMidiClip (*song, track, { at (c * 4.0), at (c * 4.0 + 4.0) }, nullptr);
                std::vector<phazite::NoteData> notes;

                for (int n = 0; n < 8; ++n)
                    notes.push_back ({ .clip = clip, .pitch = 48 + n, .start = at (n * 0.5), .length = lasting (0.25) });

                phazite::setClipNotes (*song, clip, notes);
            }
        }

        const auto lines = makeMergeLines (phazite::getSongState (*song),
                                           [&tracks] (phazite::Song& line, int side)
                                           {
                                               phazite::setChannelVolume (line, tracks[(size_t) (1 + side)], -9.0f);
                                               const auto clip = phazite::getClips (line, tracks[(size_t) (3 + side)]).front();
                                               const auto notes = phazite::getClipNotes (line, clip);
                                               phazite::setNoteVelocities (line, { phazite::NoteRef { clip, notes.front().id } }, 64);
                                           });
        report += measureMerge ("2,000 MIDI clips of 8 notes on 20 tracks", lines.base, lines.ours, lines.theirs);
    }

    MESSAGE (report);
}

namespace
{
// The message thread's work a tick of the strips makes: what was posted before delivered first, then every display looks
// again (DisplayTicker::tickNow(): the mixer's strips and their meters are the displays there), timed.
double nextTicks()
{
    phazite::test::dispatchPendingMessages();
    auto& ticker = *juce::SharedResourcePointer<phazite::ui::DisplayTicker>();
    return millisecondsOf ([&ticker] { ticker.tickNow(); });
}

// What JUCE's timers have due after a while, done (the mixer's outlines, a quarter of a second after its devices changed).
void runTimersAfter (int milliseconds)
{
    std::this_thread::sleep_for (std::chrono::milliseconds (milliseconds)); // a lower bound only
    phazite::test::dispatchPendingMessages();
}

// The song's plans not compiled from here on (its session lent, as to a render: PlaybackSession::lendToRender()), so that
// what a benchmark of a view times is the view's work alone: a plan of 200 tracks takes tens of milliseconds of its own
// (known bug 145).
void withoutPlans (phazite::ProjectContext& context)
{
    auto* session = phazite::getSession (context);
    REQUIRE (session != nullptr);
    session->lendToRender (true);
}
} // namespace

TEST_CASE ("Benchmark: the mixer of 200 tracks" * doctest::test_suite ("benchmark") * doctest::skip())
{
    // 200 tracks, each with a synth and an EQ, in a mixer as wide as a window of 1600 pixels: about a dozen strips in view.
    auto song = phazite::createSong();
    const auto tracks = phazite::ensureTracks (*song, 200);

    for (const auto track : tracks)
    {
        addDevice (*song, track, dev::Synth::typeID);
        addDevice (*song, track, dev::Equalizer::typeID);
    }

    phazite::ProjectContext context { phazite::test::getEngineContext() };
    setSong (context, song.get());
    withoutPlans (context);
    phazite::test::dispatchPendingMessages();
    phazite::CommandRegistry registry;
    phazite::ui::CommandBridge commands { registry };
    std::unique_ptr<phazite::ui::MixerView> mixer;
    std::unique_ptr<phazite::test::TestWindow> window;
    juce::String report ("\n| The mixer, 200 tracks, a synth and an EQ on each | The message thread's work |\n|---|---|\n");

    report << "| Opened: its strips made and laid out | "
           << milliseconds (millisecondsOf (
                                [&]
                                {
                                    mixer = std::make_unique<phazite::ui::MixerView> (commands, context);
                                    window = std::make_unique<phazite::test::TestWindow> (*mixer, 1600, 800);
                                    phazite::test::dispatchPendingMessages();
                                }),
                            1)
           << " |\n";

    report << "| Strips made / components in the mixer | " << phazite::test::findAll<phazite::ui::ChannelStrip> (*mixer).size() << " / "
           << phazite::test::findAll<juce::Component> (*mixer).size() << " |\n";

    // At rest: the strips' ticks, eight times a second, which bring their controls' values up to date.
    nextTicks();
    double rest = 0.0;

    for (int i = 0; i < 10; ++i)
        rest += nextTicks();

    report << "| At rest: a tick of the strips (8 a second) | " << milliseconds (rest / 10) << " |\n";

    // A device added on a track in view, and on one out of view: the change heard, then shown at the strips' next tick, then
    // the mixer's outlines a quarter of a second later.
    for (const auto& [what, track] : { std::pair ("in view", tracks[1]), std::pair ("out of view", tracks[150]) })
    {
        runTimersAfter (400); // what is due before is done
        double heard = 0.0, shown = 0.0;

        for (int i = 0; i < 5; ++i)
        {
            heard += millisecondsOf (
                [&, track = track]
                {
                    addDevice (*song, track, dev::Delay::typeID);
                    phazite::test::dispatchPendingMessages();
                });
            shown += nextTicks();
            runTimersAfter (300);
        }

        report << "| A device added to a track " << what << ": the change heard | " << milliseconds (heard / 5) << " |\n";
        report << "| ... and shown at the strips' next tick | " << milliseconds (shown / 5) << " |\n";
    }

    // A fader's drag: a step changes the track's volume, which the strips' next tick shows.
    {
        auto volume = phazite::getVolume (context, tracks[1]);
        REQUIRE (volume.exists());
        volume.beginGesture();
        double step = 0.0, shown = 0.0;

        for (int i = 0; i < 10; ++i)
        {
            step += millisecondsOf (
                [&]
                {
                    volume.setValue (0.4f + 0.02f * (float) i);
                    phazite::test::dispatchPendingMessages();
                });
            shown += nextTicks();
        }

        volume.endGesture();
        report << "| A fader's drag: a step | " << milliseconds (step / 10) << " |\n";
        report << "| ... and the strips' next tick | " << milliseconds (shown / 10) << " |\n";
    }

    // Scrolled sideways a strip at a time, as the wheel scrolls it.
    {
        auto* channels = dynamic_cast<juce::Viewport*> (phazite::test::findComponentWithTitle (*mixer, "Channels"));
        REQUIRE (channels != nullptr);
        double scrolling = 0.0;

        for (int i = 1; i <= 20; ++i)
            scrolling += millisecondsOf (
                [&]
                {
                    channels->setViewPosition (i * phazite::ui::ChannelStrip::width, 0);
                    phazite::test::dispatchPendingMessages();
                });

        report << "| Scrolled a strip sideways | " << milliseconds (scrolling / 20) << " |\n";

        // The scroll bar's thumb dragged from one end to the other, in 60 of the mouse's events: each a jump of three strips
        // or more, a whole view's at the most.
        channels->setViewPosition (0, 0);
        phazite::test::dispatchPendingMessages();
        // Each event's own work (what the frame after it waits for), and with what it leaves for the next turns of the message
        // loop (the strips a jump can't make in a part of a frame).
        const auto widest = channels->getViewedComponent()->getWidth() - channels->getViewWidth();
        double total = 0.0, worst = 0.0, withRest = 0.0;

        for (int i = 1; i <= 60; ++i)
        {
            const auto event = millisecondsOf ([&] { channels->setViewPosition (widest * i / 60, 0); });
            withRest += event + millisecondsOf ([] { phazite::test::dispatchPendingMessages(); });
            total += event;
            worst = std::max (worst, event);
        }

        report << "| The scroll bar's thumb dragged end to end, 60 events: each / the worst / each with what it left for later | "
               << milliseconds (total / 60) << " / " << milliseconds (worst) << " / " << milliseconds (withRest / 60) << " |\n";
    }

    MESSAGE (report);
    window = nullptr;
    mixer = nullptr;
    setSong (context, nullptr);
}

TEST_CASE ("Benchmark: the playlist of 200 tracks and 4,800 clips" * doctest::test_suite ("benchmark") * doctest::skip())
{
    // 200 tracks, each with 24 clips of 4 bars and 16 notes: 4,800 clips and 76,800 notes, in a playlist 1600 by 900 pixels.
    phazite::test::PlaylistScreen screen;
    withoutPlans (screen.context);
    screen.window.setSize (1600, 900);
    const auto tracks = phazite::ensureTracks (*screen.song, 200);
    std::vector<std::vector<phazite::ClipID>> clips;

    for (const auto track : tracks)
    {
        auto& onTrack = clips.emplace_back();

        for (int c = 0; c < 24; ++c)
        {
            const auto start = phazite::BeatPosition::fromBeats (c * 16.0);
            const auto clip =
                phazite::test::addMidiClip (*screen.song, track, { start, start + phazite::BeatDuration::fromBeats (16.0) }, "Part");

            for (int n = 0; n < 16; ++n)
                phazite::test::addMidiNote (*screen.song, clip, 48 + (n * 5) % 24, phazite::BeatPosition::fromBeats (n),
                                            phazite::BeatDuration::fromBeats (0.5), 100);

            onTrack.push_back (clip);
        }
    }

    phazite::test::dispatchPendingMessages();
    auto& playlist = screen.playlist;
    juce::String report ("\n| The playlist, 200 tracks, 4,800 clips, 76,800 notes | The message thread's work | Asked to repaint |\n"
                         "|---|---|---|\n");

    const auto measure = [&] (const juce::String& what, int steps, const std::function<void (int)>& step)
    {
        double work = 0.0;
        juce::Rectangle<int> repainted;

        for (int i = 0; i < steps; ++i)
        {
            screen.window.takeRepaintedArea();
            work += millisecondsOf (
                [&]
                {
                    step (i);
                    phazite::test::dispatchPendingMessages();
                });
            repainted = screen.window.takeRepaintedArea().getBounds();
        }

        report << "| " << what << " | " << milliseconds (work / steps) << " | " << repainted.getWidth() << " x " << repainted.getHeight()
               << " px |\n";
    };

    const auto componentCounts = [&]
    {
        return juce::String (phazite::test::findAll<phazite::ui::TrackHeader> (playlist).size()) + " headers, "
               + juce::String (phazite::test::findAll<phazite::ui::ClipComponent> (playlist).size()) + " clips, "
               + juce::String (phazite::test::findAll<juce::Component> (playlist).size()) + " components";
    };

    const auto shown = componentCounts();
    const auto clip = clips[1][1]; // in view
    measure ("A note added to a clip in view", 20,
             [&] (int i)
             {
                 phazite::addNote (screen.context, clip, 72 + i % 12, phazite::BeatPosition::fromBeats (16.0 + 0.25 * i),
                                   phazite::BeatDuration::fromBeats (0.25), 100);
             });
    measure ("A note added to a clip out of view", 20,
             [&] (int i)
             {
                 phazite::addNote (screen.context, clips[150][20], 72 + i % 12, phazite::BeatPosition::fromBeats (320.0 + 0.25 * i),
                                   phazite::BeatDuration::fromBeats (0.25), 100);
             });

    auto beat = phazite::getClipRange (*screen.song, clips[2][0]).getStart();
    measure ("A clip moved a beat, as a drag's step moves it", 20,
             [&] (int)
             {
                 beat = beat + phazite::BeatDuration::fromBeats (1.0);
                 phazite::moveClip (*screen.song, clips[2][0], beat, tracks[2]);
             });

    phazite::test::Mouse mouse (*screen.lanes);
    const auto centre = screen.lanes->getLocalBounds().getCentre();
    constexpr auto notch = (float) phazite::ui::wheelNotch;
    measure ("A wheel notch, scrolling down", 40, [&] (int) { mouse.wheel (centre, -notch); });
    measure ("A wheel notch, scrolling up", 40, [&] (int) { mouse.wheel (centre, notch); });
    {
        // The rows' scroll bar's thumb dragged from the top to the bottom, in 60 of the mouse's events.
        juce::ScrollBar* rowsBar = nullptr;

        for (auto* bar : phazite::test::findAll<juce::ScrollBar> (playlist))
            if (bar->isVertical() && bar->getParentComponent() == &playlist)
                rowsBar = bar;

        REQUIRE (rowsBar != nullptr);
        rowsBar->setCurrentRangeStart (0.0, juce::sendNotificationSync);
        phazite::test::dispatchPendingMessages();
        const auto end = rowsBar->getMaximumRangeLimit() - rowsBar->getCurrentRangeSize();
        double total = 0.0, worst = 0.0, withRest = 0.0;

        for (int i = 1; i <= 60; ++i)
        {
            const auto event = millisecondsOf ([&] { rowsBar->setCurrentRangeStart (end * i / 60.0, juce::sendNotificationSync); });
            withRest += event + millisecondsOf ([] { phazite::test::dispatchPendingMessages(); });
            total += event;
            worst = std::max (worst, event);
        }

        report << "| The rows' scroll bar's thumb dragged top to bottom, 60 events: each / the worst / each with what it left for later | "
               << milliseconds (total / 60) << " / " << milliseconds (worst) << " / " << milliseconds (withRest / 60) << " | |\n";
        rowsBar->setCurrentRangeStart (0.0, juce::sendNotificationSync);
        phazite::test::dispatchPendingMessages();
    }

    measure ("A track renamed", 10, [&] (int i) { phazite::renameTrack (screen.context, tracks[3], "Renamed " + juce::String (i)); });
    measure ("A track added at the end", 10, [&] (int) { phazite::addTrackAtEnd (screen.context, false); });

    report << "\nShown: " << shown << "\n";
    MESSAGE (report);
}

//==============================================================================
TEST_CASE ("Benchmark: a clip of 5,000 notes edited in the piano roll, and what views read of a song of 4,800 clips"
           * doctest::test_suite ("benchmark") * doctest::skip())
{
    // Known bug 122: notes and clips were found by looking through the song at every call, so that editing many notes cost
    // the square of them. Each made through the window, as the mouse and the keys make it, the song's changes delivered after.
    using phazite::test::at;
    using phazite::test::lasting;

    const auto averageOf = [] (int times, const std::function<void (int)>& work)
    {
        double total = 0.0;

        for (int i = 0; i < times; ++i)
            total += millisecondsOf ([&] { work (i); });

        return total / times;
    };

    juce::String report ("\n| A clip of 5,000 notes, with another track's 5,000 as ghosts | Time |\n|---|---|\n");

    {
        phazite::test::PianoRollScreen screen;
        auto& song = screen.getSong();
        phazite::addNoteCommands (screen.registry, screen.context,
                                  [] (phazite::BeatPosition) { return phazite::BeatDuration::fromBeats (1.0); });
        constexpr int count = 5000;
        const auto length = count * 0.25;
        const auto middle = screen.middlePitch();
        phazite::trimClipEnd (song, screen.clip, at (length));
        const auto ghostClip = phazite::insertMidiClip (song, screen.tracks[1], { at (0.0), at (length) }, nullptr);

        // Four a beat, just off the grid (for Quantize), within six rows of the middle.
        const auto notesOf = [&] (phazite::ClipID clip, int offset)
        {
            std::vector<phazite::NoteData> made;

            for (int i = 0; i < count; ++i)
                made.push_back (
                    { .clip = clip, .pitch = middle - 6 + (i * 7 + offset) % 12, .start = at (i * 0.25 + 0.03), .length = lasting (0.2) });

            return made;
        };

        phazite::setClipNotes (song, screen.clip, notesOf (screen.clip, 0));
        phazite::setClipNotes (song, ghostClip, notesOf (ghostClip, 5));
        song.getHistory().clear();
        phazite::test::deliverChanges();
        const auto notes = screen.getAll();
        REQUIRE (notes.size() == (size_t) count);

        const auto run = [&] (const char* id)
        {
            REQUIRE (screen.registry.invoke (id));
            phazite::test::deliverChanges();
        };

        // The mouse over the whole clip: on the notes' rows, and above them, where only ghosts could be.
        screen.pianoRoll.zoomTo ({ at (0.0), at (length) });
        phazite::test::deliverChanges();
        phazite::test::Mouse mouse (*screen.notes);
        const auto width = screen.notes->getWidth();
        const auto across = [width] (int i, int of) { return 10 + i * (width - 20) / of; };
        report << "| The mouse moved over the notes (hover) | "
               << milliseconds (averageOf (50, [&] (int i) { mouse.moveTo ({ across (i, 50), screen.yOf (middle) }); }), 3) << " |\n";
        report << "| ... over empty rows, where ghosts are looked for | "
               << milliseconds (averageOf (50, [&] (int i) { mouse.moveTo ({ across (i, 50), screen.yOf (middle + 9) }); }), 3) << " |\n";

        // A rectangle drawn across the clip (Ctrl+drag), from empty rows down over every note.
        mouse.press ({ 2, screen.yOf (middle + 9) }, juce::ModifierKeys::commandModifier);
        const auto band = averageOf (20,
                                     [&] (int i)
                                     {
                                         mouse.dragTo ({ across (i + 1, 20), screen.yOf (middle - 8) });
                                         phazite::test::deliverChanges();
                                     });
        report << "| A step of a rectangle selecting across the clip | " << milliseconds (band) << " |\n";
        mouse.release();
        phazite::test::deliverChanges();

        // 500 of them dragged a beat at a time, by the note in the middle row (the 7th).
        screen.pianoRoll.zoomTo ({ at (0.0), at (16.0) });
        phazite::test::deliverChanges();
        screen.selection().selectNotes (getRefs (std::vector<phazite::NoteData> (notes.begin(), notes.begin() + 500)));
        phazite::test::deliverChanges();
        const auto pressed = notes[6].getRef();
        REQUIRE (screen.get (pressed).pitch == middle);
        const auto from = screen.middleOf (pressed);
        mouse.press (from);
        mouse.dragTo (from.translated (5, 0)); // past the drag's threshold, by less than half a beat
        const auto step = averageOf (10,
                                     [&] (int i)
                                     {
                                         mouse.dragTo (from.translated (screen.widthOf (i + 1.0), 0));
                                         phazite::test::deliverChanges();
                                     });
        report << "| A step of a drag of 500 notes | " << milliseconds (step) << " |\n";
        mouse.release();
        phazite::test::deliverChanges();
        CHECK (screen.get (pressed).start == notes[6].start + lasting (10.0));
        report << "| ... its Undo | " << milliseconds (millisecondsOf ([&] { run ("edit.undo"); })) << " |\n";

        // Every note: selected, then each edit and its Undo.
        report << "| Select All | " << milliseconds (millisecondsOf ([&] { run ("note.selectAll"); })) << " |\n";
        REQUIRE (screen.getSelected().size() == (size_t) count);

        for (const auto& [id, what] :
             { std::pair { "note.transposeUp", "Transpose Up (the up arrow)" }, std::pair { "edit.quantize", "Quantize" },
               std::pair { "edit.duplicate", "Duplicate" }, std::pair { "edit.delete", "Delete" } })
        {
            run ("note.selectAll");
            report << "| " << what << ", every note | " << milliseconds (millisecondsOf ([&] { run (id); })) << " |\n";
            report << "| ... its Undo | " << milliseconds (millisecondsOf ([&] { run ("edit.undo"); })) << " |\n";
        }

        CHECK (screen.getAll().size() == (size_t) count);
    }

    // What the playlist reads of a song of 200 tracks of 24 clips of 16 notes each.
    {
        auto song = phazite::createSong();
        phazite::ProjectContext context (phazite::test::getEngineContext());
        const auto tracks = phazite::ensureTracks (*song, 200);
        std::vector<phazite::ClipID> clips;

        for (const auto track : tracks)
        {
            for (int c = 0; c < 24; ++c)
            {
                const auto clip = phazite::insertMidiClip (*song, track, { at (c * 16.0), at (c * 16.0 + 16.0) }, nullptr);
                std::vector<phazite::NoteData> clipNotes;

                for (int n = 0; n < 16; ++n)
                    clipNotes.push_back ({ .clip = clip, .pitch = 48 + n, .start = at (c * 16.0 + n), .length = lasting (0.5) });

                phazite::setClipNotes (*song, clip, clipNotes);
                clips.push_back (clip);
            }
        }

        song->getHistory().clear();
        phazite::setSong (context, song.get());
        phazite::test::dispatchPendingMessages();

        report << "\n| What views read of 200 tracks of 24 clips of 16 notes | Time |\n|---|---|\n";
        const auto everyTrack = millisecondsOf (
            [&]
            {
                for (const auto track : tracks)
                    REQUIRE (phazite::getClips (context, track).size() == 24);
            });
        report << "| Every track's clips (getClips()) | " << milliseconds (everyTrack) << " |\n";
        report << "| A clip's info by its ID (getClip()) | "
               << milliseconds (averageOf (480, [&] (int i) { REQUIRE (phazite::getClip (context, clips[(size_t) i * 10]).has_value()); }),
                                4)
               << " |\n";
        // A lookup alone, in the song's clips' area (SongValues.h).
        const auto lookups = millisecondsOf (
            [&]
            {
                for (int i = 0; i < 100000; ++i)
                    if (song->getValues()->findClip (clips[(size_t) (i * 7919) % clips.size()]) == nullptr)
                        FAIL ("a clip not found");
            });
        report << "| A clip found by its ID (SongValues::findClip()) | " << juce::String (lookups * 10.0, 1) << " ns |\n";
        report << "| A track's row (getTrackRow()) | "
               << milliseconds (averageOf (200, [&] (int i) { REQUIRE (phazite::getTrackRow (context, tracks[(size_t) i]).has_value()); }),
                                4)
               << " |\n";
        report << "| A clip's note shapes (getNoteShapes()) | "
               << milliseconds (
                      averageOf (480, [&] (int i) { REQUIRE (phazite::getNoteShapes (context, clips[(size_t) i * 10]).size() == 16); }), 4)
               << " |\n";
        report << "| A clip moved, as a drag's step moves it (the model alone) | "
               << milliseconds (
                      averageOf (20, [&] (int i) { phazite::moveClip (context, clips[2400], at (24 * 16.0 + i * 4.0), tracks[100]); }), 4)
               << " |\n";
        phazite::setSong (context, nullptr);
    }

    MESSAGE (report);
}

//==============================================================================
TEST_CASE ("Benchmark: a clip's 5,000 notes read and changed through the model: its value whole or a note by its ID, one edit or many"
           * doctest::test_suite ("benchmark") * doctest::skip())
{
    // What reading a clip's notes and changing them costs, by how a note is reached, the clip's notes a
    // value the song holds beside its tree (model/base/internal/SongValues.h; model/notes/internal/Notes.h). Each way does the
    // same work on the same clip, in turns, so that what the machine does meanwhile falls on all of them alike.
    using phazite::test::at;
    using phazite::test::lasting;

    auto song = phazite::createSong();
    const auto track = phazite::ensureTracks (*song, 1).front();
    constexpr int count = 5000;
    const auto clip = phazite::insertMidiClip (*song, track, { at (0.0), at (count * 0.25) }, nullptr);
    std::vector<phazite::NoteData> made;

    for (int i = 0; i < count; ++i)
        made.push_back ({ .clip = clip, .pitch = 54 + (i * 7) % 12, .start = at (i * 0.25 + 0.03), .length = lasting (0.2) });

    phazite::setClipNotes (*song, clip, made);
    song->getHistory().clear();
    const auto refs = getRefs (phazite::getClipNotes (*song, clip));
    REQUIRE (refs.size() == (size_t) count);

    // In another order than the clip holds them, as a selection's notes are: each found by its ID.
    auto shuffled = refs;
    juce::Random random (20261121);

    for (size_t i = shuffled.size(); i > 1; --i)
        std::swap (shuffled[i - 1], shuffled[(size_t) random.nextInt ((int) i)]);

    struct Way
    {
        const char* name;
        std::function<double (int)> pass; // what it read, or 0
        std::vector<double> times {};
        double read = 0.0;
        int notes = count; // the notes it reads or changes
    };

    //==========================================================================
    // Reading three values of every note of the clip (start, length, pitch), as the playlist's note shapes do.
    std::vector<Way> reads {
        { "1. The clip's value, read whole (getClipNotesValue())",
          [&] (int)
          {
              auto sum = 0.0;

              for (const auto& note : phazite::getClipNotesValue (*song, clip).notes)
                  sum += note.start.inBeats() + note.length.inBeats() + note.pitch;

              return sum;
          } },
        { "2. The clip's notes as the piano roll reads them (getClipNotes())",
          [&] (int)
          {
              auto sum = 0.0;

              for (const auto& note : phazite::getClipNotes (*song, clip))
                  sum += note.start.inBeats() + note.length.inBeats() + note.pitch;

              return sum;
          } },
        { "3. By the song and IDs, a lookup for each note (getNoteData())",
          [&] (int)
          {
              auto sum = 0.0;

              for (const auto& ref : refs)
                  if (const auto note = phazite::getNoteData (*song, ref))
                      sum += note->start.inBeats() + note->length.inBeats() + note->pitch;

              return sum;
          } },
    };

    //==========================================================================
    // Changing two values of every note (start and pitch), each named by its ID, in the undo history, as a step of a drag
    // changes them. Each pass moves every note on from where the pass before left it, so that every write is a change.
    auto& undo = song->getHistory();
    const auto startOf = [] (int pass, size_t i) { return (double) i * 0.25 + 0.03 + (pass + 1) * 0.001; };
    const auto pitchOf = [] (int pass, size_t i) { return 54 + (int) ((i * 7 + (size_t) pass) % 12); };
    auto writePass = 0; // one count for every way, so that none writes what is there already

    std::vector<Way> writes {
        { "1. One edit of them all, as a drag's step (placeNotes())",
          [&] (int)
          {
              undo.beginStep ({});
              const auto pass = ++writePass;
              std::vector<phazite::NoteData> placed;

              for (size_t i = 0; i < shuffled.size(); ++i)
                  placed.push_back ({ .clip = clip,
                                      .id = shuffled[i].note,
                                      .pitch = pitchOf (pass, i),
                                      .start = at (startOf (pass, i)),
                                      .length = lasting (0.2) });

              phazite::placeNotes (*song, placed);
              return 0.0;
          } },
        { "2. An edit for each of 100 of them (placeNote())",
          [&] (int)
          {
              undo.beginStep ({});
              const auto pass = ++writePass;

              for (size_t i = 0; i < shuffled.size() / 50; ++i)
                  phazite::placeNote (*song, shuffled[i], at (startOf (pass, i)), pitchOf (pass, i), lasting (0.2));

              return 0.0;
          },
          {},
          0.0,
          count / 50 },
    };

    constexpr int passes = 41;

    const auto run = [&] (std::vector<Way>& ways, bool clearsUndo)
    {
        for (int pass = 0; pass < passes; ++pass)
        {
            for (auto& way : ways)
            {
                way.times.push_back (millisecondsOf ([&] { way.read = way.pass (pass); }));

                if (clearsUndo)
                    undo.clear(); // not timed: the steps' memory, let go between the ways
            }
        }
    };

    run (reads, false);
    run (writes, true);

    for (const auto& way : reads)
        CHECK (way.read == doctest::Approx (reads.front().read));

    const auto table = [] (const char* title, std::vector<Way>& ways)
    {
        juce::String text;
        text << "\n| " << title << " | Median | Least | For each note |\n|---|---|---|---|\n";

        for (auto& way : ways)
        {
            std::sort (way.times.begin(), way.times.end());
            const auto median = way.times[way.times.size() / 2];
            text << "| " << way.name << " | " << juce::String (median, 3) << " ms | " << juce::String (way.times.front(), 3) << " ms | "
                 << juce::String (median * 1.0e6 / way.notes, 0) << " ns |\n";
        }

        return text;
    };

    juce::String report;
    report << table ("Three values of each of 5,000 notes read", reads);
    report << table ("Two values of each of 5,000 notes changed, in the undo history", writes);
    MESSAGE (report);
}

TEST_CASE ("Benchmark: notes as values on a song of 100 tracks: a drag's step and its undo, a transpose, a delete, a note added, "
           "an edit through aliases, a whole copy, and what a drag keeps"
           * doctest::test_suite ("benchmark") * doctest::skip())
{
    // The notes as values (model/base/internal/SongValues.h), each edit one change
    // of its clip's value in the song's undo history. A song of 100 tracks, each with a clip of 16 notes, the first with one
    // of 5,000, and a clip of 64 notes with seven aliases on other tracks. Each timing the median of its runs.
    using phazite::test::at;
    using phazite::test::lasting;

    auto song = phazite::createSong();
    const auto tracks = phazite::ensureTracks (*song, 100);
    const auto fill = [&song] (phazite::ClipID clip, int count, double start)
    {
        std::vector<phazite::NoteData> notes;

        for (int i = 0; i < count; ++i)
            notes.push_back ({ .clip = clip, .pitch = 48 + (i * 7) % 24, .start = at (start + i * 0.25), .length = lasting (0.2) });

        phazite::setClipNotes (*song, clip, notes);
    };

    for (size_t t = 1; t < tracks.size(); ++t)
        fill (phazite::insertMidiClip (*song, tracks[t], { at (0.0), at (4.0) }, nullptr), 16, 0.0);

    constexpr int count = 5000;
    const auto clip = phazite::insertMidiClip (*song, tracks[0], { at (0.0), at (count * 0.25) }, nullptr);
    fill (clip, count, 0.0);
    const auto linked = phazite::insertMidiClip (*song, tracks[1], { at (64.0), at (80.0) }, nullptr);
    fill (linked, 64, 64.0);

    for (int i = 0; i < 7; ++i)
    {
        const auto alias = phazite::copyClips (*song, { linked }, true).front();
        phazite::moveClip (*song, alias, at (64.0), tracks[(size_t) i + 2]);
    }

    song->getHistory().clear();
    const auto refs = getRefs (phazite::getClipNotes (*song, clip));
    REQUIRE (refs.size() == (size_t) count);
    const std::vector<phazite::NoteRef> dragged (refs.begin(), refs.begin() + 500);

    const auto medianOf = [] (std::vector<double> times)
    {
        std::sort (times.begin(), times.end());
        return times[times.size() / 2];
    };

    const auto stepped = [&song] (const juce::String& name, const std::function<void()>& edit)
    {
        return millisecondsOf (
            [&]
            {
                const phazite::UndoStep step (*song, name);
                edit();
            });
    };

    constexpr int runs = 21;
    std::vector<double> dragSteps, dragUndos, transposes, transposeUndos, deletes, deleteUndos, added, aliasEdits, copies;

    for (int run = 0; run < runs; ++run)
    {
        // A drag of 500 notes: a step of it, as the piano roll places them at each move; then the drag undone whole.
        {
            phazite::Gesture drag (*song, "Move Notes");

            for (int move = 1; move <= 5; ++move)
            {
                std::vector<phazite::NoteData> placed;

                for (const auto& note : phazite::getNoteData (*song, dragged))
                {
                    auto moved = note;
                    moved.start = note.start + lasting (0.01 * move);
                    placed.push_back (moved);
                }

                dragSteps.push_back (millisecondsOf ([&] { phazite::placeNotes (*song, placed); }));
            }

            drag.commit();
        }

        dragUndos.push_back (millisecondsOf ([&] { phazite::undo (*song); }));

        transposes.push_back (stepped ("Transpose", [&] { phazite::transposeNotes (*song, refs, run % 2 == 0 ? 1 : -1); }));
        transposeUndos.push_back (millisecondsOf ([&] { phazite::undo (*song); }));
        deletes.push_back (stepped ("Delete Notes", [&] { phazite::deleteNotes (*song, dragged); }));
        deleteUndos.push_back (millisecondsOf ([&] { phazite::undo (*song); }));
        added.push_back (stepped ("Add Note", [&] { phazite::addNote (*song, clip, 60, at (3.1), lasting (0.2), 100); }));
        aliasEdits.push_back (stepped ("Add Note", [&] { phazite::addNote (*song, linked, 72, at (70.1), lasting (0.2), 100); }));
        copies.push_back (millisecondsOf ([&] { juce::ignoreUnused (phazite::copyWholeSong (*song).getNumChildren()); }));
        song->getHistory().clear();
    }

    // What a drag of 500 notes over 60 moves keeps in the history: the process's memory before it and after it is committed.
    const auto before = phazite::test::getProcessMemoryBytes();

    {
        phazite::Gesture drag (*song, "Move Notes");

        for (int move = 1; move <= 60; ++move)
        {
            std::vector<phazite::NoteData> placed;

            for (const auto& note : phazite::getNoteData (*song, dragged))
            {
                auto moved = note;
                moved.pitch = 30 + (note.pitch + move) % 60;
                placed.push_back (moved);
            }

            phazite::placeNotes (*song, placed);
        }

        drag.commit();
    }

    const auto kept = phazite::test::getProcessMemoryBytes() - before;

    juce::String report ("\n| Notes as values, a song of 100 tracks | Median |\n|---|---|\n");
    report << "| A step of a drag of 500 notes of a clip of 5,000 (placeNotes() in a Gesture) | " << milliseconds (medianOf (dragSteps), 3)
           << " |\n";
    report << "| The drag undone | " << milliseconds (medianOf (dragUndos), 3) << " |\n";
    report << "| 5,000 notes transposed | " << milliseconds (medianOf (transposes), 3) << " |\n";
    report << "| ...and undone | " << milliseconds (medianOf (transposeUndos), 3) << " |\n";
    report << "| 500 notes deleted | " << milliseconds (medianOf (deletes), 3) << " |\n";
    report << "| ...and undone | " << milliseconds (medianOf (deleteUndos), 3) << " |\n";
    report << "| A note added to the clip of 5,000 | " << milliseconds (medianOf (added), 3) << " |\n";
    report << "| A note added through a clip with seven aliases | " << milliseconds (medianOf (aliasEdits), 3) << " |\n";
    report << "| The song copied whole (copyWholeSong()) | " << milliseconds (medianOf (copies), 3) << " |\n";
    report << "| What a drag of 500 notes over 60 moves keeps in the history (the process's memory) | "
           << juce::String ((double) kept / 1024.0, 0) << " KB |\n";
    MESSAGE (report);
}

TEST_CASE (
    "Benchmark: a start's walk of 20,000 small sounds in 400 folders, with nothing kept, with the facts kept, and with the index kept"
    * doctest::test_suite ("benchmark") * doctest::skip())
{
    // Small WAV files (a hundredth of a second each), whose headers the walk reads for their loop data. Their folders are in
    // the system's cache from making them: the times are a warm cache's.
    phazite::test::TemporaryFolder temp;
    const auto sounds = temp.folder.getChildFile ("Sounds"), facts = temp.folder.getChildFile ("Settings/Library facts.txt");
    const auto made = phazite::test::writeSound (temp.folder.getChildFile ("Made.wav"), 0.01);
    juce::MemoryBlock bytes;
    REQUIRE (made.loadFileAsData (bytes));

    for (int folder = 0; folder < 400; ++folder)
    {
        const auto in = sounds.getChildFile ("Pack " + juce::String (folder / 20)).getChildFile ("Folder " + juce::String (folder));
        REQUIRE (in.createDirectory());

        for (int sound = 0; sound < 50; ++sound)
            REQUIRE (in.getChildFile ("Kick " + juce::String (sound) + ".wav").replaceWithData (bytes.getData(), bytes.getSize()));
    }

    phazite::Settings settings;
    settings.set (phazite::Settings::browserFolders, juce::StringArray { sounds.getFullPathName() });

    // From the library made to search finding everything it will find (or, with an index kept, what that holds), and to its
    // walk's end (the headers read, the facts and the index kept).
    const auto start = [&]
    {
        const auto started = juce::Time::getMillisecondCounterHiRes();
        phazite::Library library (phazite::test::getEngineContext(), settings, {}, {}, {}, facts);
        std::optional<double> searchable;

        REQUIRE (phazite::test::runTimersUntil (
            [&]
            {
                if (! searchable.has_value() && library.getIndex()->size() == 20000)
                    searchable = juce::Time::getMillisecondCounterHiRes() - started;

                return ! library.isIndexing();
            }));

        CHECK (library.getIndex()->size() == 20000);
        return std::pair { searchable.value_or (0.0), juce::Time::getMillisecondCounterHiRes() - started };
    };

    juce::String report (
        "\n| A start, 20,000 sounds in 400 folders (a warm cache) | Search finds them after | The walk ends after | Listing "
        "| Items (and presets' headers) | Loop data's headers (and those items again) | Making the index | The kept index read |\n"
        "|---|---|---|---|---|---|---|---|\n");

    const auto add = [&report, &start] (const char* what)
    {
        phazite::Library::resetTimeSpent();
        const auto times = start();
        const auto spent = phazite::Library::getTimeSpent();
        report << "| " << what << " | " << milliseconds (times.first, 0) << " | " << milliseconds (times.second, 0) << " | "
               << milliseconds (spent.listing, 0) << " | " << milliseconds (spent.items, 0) << " | " << milliseconds (spent.headers, 0)
               << " | " << milliseconds (spent.publishing, 0) << " | " << milliseconds (spent.kept, 0) << " |\n";
    };

    add ("The first: nothing kept, every header read");
    const auto kept = facts.getSiblingFile ("Library index.bin");
    REQUIRE (kept.existsAsFile());
    REQUIRE (kept.deleteFile());
    add ("With the facts kept, no index (every start before the index was kept)");
    REQUIRE (kept.existsAsFile());
    add ("With the facts and the index kept");
    MESSAGE (report);
}

namespace
{
// What an index holds in memory, counted from its structure: each vector's capacity times its element's size, the text of
// each juce::String once (copies share it) with a header of 16 bytes, each std::string longer than its own buffer (15
// characters), each node of a std::map as 32 bytes besides its key and value.
size_t countIndexBytes (const phazite::LibraryIndex& index)
{
    std::set<const void*> texts;
    size_t bytes = sizeof (phazite::LibraryIndex);

    const auto text = [&] (const juce::String& s)
    {
        if (s.isNotEmpty() && texts.insert (s.getCharPointer().getAddress()).second)
            bytes += s.getNumBytesAsUTF8() + 1 + 16;
    };

    const auto ownText = [&bytes] (const std::string& s)
    {
        if (s.capacity() > 15)
            bytes += s.capacity() + 1;
    };

    for (const auto* items : { &index.files, &index.folders })
    {
        bytes += items->capacity() * sizeof (phazite::LibraryItem);

        for (const auto& item : *items)
        {
            text (item.name);
            text (item.file.getFullPathName());
            bytes += (size_t) item.tags.size() * sizeof (juce::String);

            for (const auto& tag : item.tags)
                text (tag);

            if (item.preset.has_value())
                text (item.preset->device);
        }
    }

    for (const auto* keys : { &index.fileKeys, &index.folderKeys })
    {
        bytes += keys->capacity() * sizeof (phazite::SearchKey);

        for (const auto& key : *keys)
            for (const auto* each : { &key.name, &key.words, &key.text, &key.folders })
                ownText (*each);
    }

    constexpr size_t node = 32;

    for (const auto& [path, at] : index.byPath)
    {
        text (path);
        bytes += node + sizeof (path) + sizeof (at);
    }

    for (const auto& [path, children] : index.children)
    {
        text (path);
        bytes += node + sizeof (path) + sizeof (children) + (children.folders.capacity() + children.files.capacity()) * sizeof (size_t);
    }

    for (const auto& [tag, count] : index.soundTags)
    {
        text (tag);
        bytes += node + sizeof (tag) + sizeof (count);
    }

    return bytes;
}
} // namespace

TEST_CASE ("Benchmark: an index of 200,000 sounds made, searched as the user types, kept and read again, and what it holds in memory"
           * doctest::test_suite ("benchmark") * doctest::skip())
{
    // Made as a walk makes it once it has listed the files (tags from their names and folders, search keys, each folder's
    // rows), without the disk: names as sample packs name them, 1 in 1,000 with "Zebra" in it. As many as the library
    // indexes, and its kept index reads.
    constexpr int sounds = 200000;
    static_assert (sounds == phazite::Library::maxIndexed, "the benchmark measures the largest index the library makes");
    static const char* kinds[] = { "Kick", "Snare", "Hat", "Clap", "Bass", "Pad", "Lead", "Vox", "FX", "Perc", "Tom", "Ride" };
    static const char* folderNames[] = { "Drums/Kicks",  "Drums/Snares", "Drums/Hats", "Drums/Claps",      "Bass",       "Synths/Pads",
                                         "Synths/Leads", "Vocals",       "FX",         "Drums/Percussion", "Drums/Toms", "Drums/Cymbals" };
    static const char* words[] = { "Deep", "Dusty", "Punchy", "Warm", "Dark", "Bright", "Tight", "Wide", "Lofi", "Crisp" };

    const auto root = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("Phazite benchmark library");
    const juce::Array<juce::File> roots { juce::File(), root, juce::File(), juce::File() };
    const auto extensions = phazite::test::getEngineContext().getAudioFileExtensions();

    auto index = std::make_shared<phazite::LibraryIndex>();
    auto tagsTime = 0.0, keysTime = 0.0, childrenTime = 0.0;
    const auto build = millisecondsOf (
        [&]
        {
            std::set<juce::String> folders;

            for (int i = 0; i < sounds; ++i)
            {
                const auto kind = i % 12;
                const auto folder = root.getChildFile ("Pack " + juce::String (i / 2000)).getChildFile (folderNames[kind]);
                const auto name = juce::String (words[(i / 12) % 10]) + " " + kinds[kind] + (i % 1000 == 0 ? " Zebra " : " ")
                                  + juce::String (i % 97) + " " + juce::String (i);

                for (auto f = folder; f.isAChildOf (root); f = f.getParentDirectory())
                {
                    if (! folders.insert (f.getFullPathName()).second)
                        break;

                    phazite::LibraryItem item;
                    item.kind = phazite::LibraryItem::Kind::folder;
                    item.name = f.getFileName();
                    item.file = f;
                    index->addFolder (std::move (item), root);
                }

                phazite::LibraryItem item;
                item.kind = phazite::LibraryItem::Kind::sound;
                item.file = folder.getChildFile (name + ".wav");
                item.name = name;
                tagsTime += millisecondsOf ([&] { item.tags = phazite::getSoundTags (item.file, root); });
                item.size = 1000 + i;
                item.modified = 1700000000000 + i;
                keysTime += millisecondsOf ([&] { index->addFile (std::move (item), root); });
            }

            index->rootsGiven = roots;
            index->walkedRoots.add (root);
            index->wholeRoots.add (root);
            childrenTime = millisecondsOf ([&] { index->makeChildren(); });
        });

    REQUIRE (index->files.size() == (size_t) sounds);

    // Each search at its fastest of five, as the browser's thread runs it.
    juce::String report ("\n| An index of 200,000 sounds | Time | Matches |\n|---|---|---|\n");
    report << "| Made from what a walk lists | " << milliseconds (build, 0) << " | |\n";
    report << "| ...of which its tags, its item and search key, the folders' rows | " << milliseconds (tagsTime, 0) << ", "
           << milliseconds (keysTime, 0) << ", " << milliseconds (childrenTime, 0) << " | |\n";

    for (const auto* typed : { "k", "zebra", "deep kick", "xylophonic" })
    {
        auto fastest = std::numeric_limits<double>::max();
        auto total = 0;

        for (int round = 0; round < 5; ++round)
            fastest =
                std::min (fastest, millisecondsOf ([&] { total = phazite::Library::searchIndex (*index, {}, typed, 200, nullptr).total; }));

        report << "| Search \"" << typed << "\" | " << milliseconds (fastest, 1) << " | " << total << " |\n";
    }

    phazite::Library::KeptIndex kept;
    const auto write = millisecondsOf ([&] { kept = phazite::Library::writeKeptIndex (*index); });
    std::shared_ptr<phazite::LibraryIndex> read;
    const auto readTime =
        millisecondsOf ([&] { read = phazite::Library::readKeptIndex (kept.bytes.getData(), kept.bytes.getSize(), roots, extensions); });
    REQUIRE (read != nullptr);
    CHECK (read->files.size() == (size_t) sounds);

    report << "| The kept index written (" << juce::String ((double) kept.bytes.getSize() / (1024.0 * 1024.0), 1) << " MB) | "
           << milliseconds (write, 0) << " | |\n";
    report << "| The kept index read, its index made | " << milliseconds (readTime, 0) << " | |\n";
    report << "| What the index holds in memory (counted from its structure) | "
           << juce::String ((double) countIndexBytes (*index) / (1024.0 * 1024.0), 1) << " MB | |\n";
    MESSAGE (report);
}
