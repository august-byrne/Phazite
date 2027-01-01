// SPDX-License-Identifier: AGPL-3.0-or-later
// The Amp: a guitar's or a bass's way from its cable to the microphone, on a capture of a real amp or pedal the user loads
// (Capture.h: a Neural Amp Modeler file, .nam) and a cabinet's impulse response, a sound file. None comes with Phazite.
//
// In order:
// - Gain: how hard the capture is driven, as an amp's own input takes a louder guitar.
// - Gate: silence between the notes, before the capture, whose drive would make the hum and hiss of a guitar as loud as its
//   notes. It hears both sides as one after the Gain; it opens in half a millisecond, so that a pick's attack stays, once a
//   sample passes its Threshold; closes once none has reached half of that (6 dB under it, so that a note dying away
//   doesn't chatter) for 30 ms, longer than half a wave of a bass's lowest string; and then falls 60 dB over its Release.
// - The capture (CaptureStage.h), which is one amp heard by one microphone: both sides go in as one and come out alike.
//   With none loaded the sound passes as it is, in stereo, through the rest.
// - Bass, Middle and Treble: a shelf at 150 Hz, a bell at 500 Hz and a shelf at 2 kHz, up to 12 dB either way. They follow the
//   capture, as a capture already holds its amp's own tone controls where they were set: these are a mixer's, plain filters
//   around where those controls work, and flat at 0 dB, where they pass the sound bit for bit. (A tone stack of a particular
//   amp is never flat, and would colour a capture a second time.)
// - Cabinet: the sound through a response of a speaker and its microphone, by the Reverb's convolution
//   (reverb/ImpulseSpace.h), at no latency; at the length it was recorded at, up to cabinetSeconds, and at a level made even,
//   so that a loud response and a quiet one compare fairly. Many captures hold their cabinet already: its switch turns it
//   off without losing the file. With none loaded it does nothing.
// - Output: the level after all of it.
//
// Its latency is the capture's, where the capture's rate isn't the engine's (RateMatch.h), and none otherwise.
#pragma once

#include "Capture.h"
#include "CaptureStage.h"
#include "devices/core/DeviceInfo.h"
#include "devices/core/DeviceParameter.h"
#include "devices/core/Glide.h"
#include "devices/core/LiveValue.h"
#include "devices/core/MeterValue.h"
#include "devices/core/Processor.h"
#include "devices/dsp/Filters.h"
#include "devices/reverb/ImpulseSpace.h"

#include <array>
#include <atomic>
#include <cstdint>
#include <memory>
#include <span>
#include <utility>

namespace phazite::devices
{
class Amp final : public Processor
{
public:
    static constexpr const char* typeID = "phaziteAmp";

    enum Parameter
    {
        inputGain,
        gate,
        gateThreshold,
        gateRelease,
        bass,
        middle,
        treble,
        cabinet,
        outputGain,
        numParameters
    };

    static const DeviceInfo info;

    static constexpr double cabinetSeconds = 1.5; // the most of a cabinet's response that plays
    static constexpr double gateOpenSeconds = 0.0005, gateHoldSeconds = 0.03;
    static constexpr float gateCloses = 0.5f; // of its threshold
    static constexpr double bassFrequency = 150.0, middleFrequency = 500.0, trebleFrequency = 2000.0;

    Amp();

    // Message thread: the capture it plays (nullptr for none), and its cabinet's response (nullptr for none), with those it
    // holds. The model loads them from the song (model/devices/internal/AmpSound.h). A capture that would change its latency
    // plays once the device is made anew (CaptureStage.h). The numbers change each time one is set (any thread), so that its
    // editor asks for them only then.
    void setCapture (std::shared_ptr<const amp::Capture> newCapture) { captureStage.setCapture (std::move (newCapture)); }
    std::shared_ptr<const amp::Capture> getCapture() const { return captureStage.getCapture(); }
    std::uint32_t getCaptureNumber() const noexcept { return captureStage.getCaptureNumber(); }
    void setCabinet (std::shared_ptr<const impulse::Sound>);
    std::shared_ptr<const impulse::Sound> getCabinet() const { return cabinetSpace.getSound(); }
    std::uint32_t getCabinetNumber() const noexcept { return cabinetSpace.getSoundNumber(); }

    // For its editor: the loudest sample after the Gain since it last asked (one reader), and how far open the gate is, from
    // 0 to 1.
    float takeInputPeak() noexcept { return inputPeak.take(); }
    float getGateOpening() const noexcept { return gateOpening.get(); }

    // Its capture's stage and its cabinet's convolution, for tests.
    const amp::CaptureStage& getCaptureStage() const noexcept { return captureStage; }
    const ImpulseSpace& getCabinetSpace() const noexcept { return cabinetSpace; }

    // The response the cabinet's convolution makes of its sound: as long as it is recorded, up to cabinetSeconds.
    static ImpulseSpace::Recipe getCabinetRecipe() noexcept;

    void prepare (double sampleRate, int maximumBlockSize) override;
    void reset() override;
    Played process (const ProcessContext&) override;
    int getLatencySamples() const override { return captureStage.getLatencySamples(); }
    int getLatencySamplesFor (std::span<const float> valuesSetByHand) const override;
    void takeValuesBeforePrepare (std::span<const float> valuesSetByHand) override;
    double getTailSeconds() const override { return (double) tailSeconds.load (std::memory_order_relaxed); }
    void releaseUnused() override;

private:
    static constexpr int chunk = 256;   // the samples it works on at a time
    static constexpr int toneStep = 32; // the samples between two settings of the tone's filters, while they glide
    static constexpr int numTones = 3;

    double sampleRate = 44100.0;
    float smoothing = 0.001f; // of the way, per sample
    OnePoleGlide<float> inputLevel, outputLevel;

    // The gate.
    float openStep = 0.1f; // of the way to open, per sample
    float gateGain = 0.0f; // as it is now
    int gateHeld = 0;      // the samples until it closes
    int holdSamples = 1;
    bool gateStarted = false; // whether a block has played since a reset

    amp::CaptureStage captureStage;

    // The tone: each filter's gain in decibels as it glides, and what each side's filters hold.
    std::array<OnePoleGlide<float>, numTones> tones {};
    std::array<dsp::FilterCoefficients, numTones> toneFilters {};
    std::array<std::array<dsp::Filter, numTones>, 2> toneStates {};
    std::array<float, numTones> toneMade {}; // the gains the filters were made for
    bool tonesMade = false;

    // The cabinet: its share of the sound (0: as it was before it).
    ImpulseSpace cabinetSpace;
    std::atomic<bool> hasCabinet { false };
    OnePoleGlide<float> cabinetShare;
    float cabinetSmoothing = 0.001f;
    bool cabinetWanted = false; // as the values before prepare() say: its convolution made then
    bool cabinetPlays = false;  // heard by the block before
    std::array<std::array<float, chunk>, 2> cabinetOut {};

    MeterValue inputPeak;
    LiveValue gateOpening { 1.0f };
    std::atomic<float> tailSeconds { 0.0f };

    void playGate (float* const* channels, int numChannels, int from, int length, std::span<const float> values) noexcept;
    void playTone (float* const* channels, int numChannels, int from, int length, std::span<const float> values) noexcept;
    void playCabinet (float* const* channels, int numChannels, int from, int length, bool isSwitchedOn, bool rendering) noexcept;
};

// Its enum of its parameters, which editors name them by (DeviceParameter.h).
template <>
inline constexpr bool namesParameters<Amp::Parameter> = true;
} // namespace phazite::devices
