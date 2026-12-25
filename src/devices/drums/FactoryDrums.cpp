// SPDX-License-Identifier: AGPL-3.0-or-later
#include "FactoryDrums.h"
#include "DrumMachines.h"
#include "DrumSynthesis.h"
#include "MeasuredHits.h"
#include "devices/dsp/Math.h"

#include <PhaziteText/devices-drums.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <future>
#include <iterator>
#include <mutex>
#include <span>
#include <string_view>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>

namespace phazite::devices
{
namespace
{
    namespace words = ::phazite::text::devices::drums;

    using drums::DustShape;
    using drums::HatShape;
    using drums::makeClap;
    using drums::makeHat;
    using drums::makeKick;
    using drums::makeSnare;
    using Audio = drums::Sound;

    constexpr double rate = 48000.0;  // what they are made at: the sampler plays them at any rate
    constexpr double fadeShare = 0.3; // of a kit's sound, fading out at its end

    //==============================================================================
    // Real drums, kept as measurements (MeasuredHits.h): a drum's hits from soft to hard, so many semitones over its own pitch,
    // each worked on by what is given.
    using Hits = std::vector<Audio>;

    std::uint32_t seedOf (std::string_view drum, size_t strength)
    {
        auto seed = 2166136261u; // each drum's noise its own (FNV-1a)

        for (const auto letter : drum)
            seed = (seed ^ (std::uint32_t) (unsigned char) letter) * 16777619u;

        return seed + (std::uint32_t) strength;
    }

    constexpr double whole = 100.0; // seconds: as long as it rings

    Audio realHit (std::string_view kit, std::string_view drum, size_t strength, double semitones = 0.0, double longest = whole)
    {
        const auto& from = drums::getMeasuredHits (kit);
        const auto found = from.drums.find (drum);

        if (found == from.drums.end())
            return Audio (1, 1);

        strength = std::min (strength, found->second.size() - 1);
        return drums::makeHit (from, found->second[strength], rate, seedOf (drum, strength), std::exp2 (semitones / 12.0), longest);
    }

    constexpr size_t hardest = 100; // whichever is the last

    template <typename Finish>
    Hits real (std::string_view kit, std::string_view drum, double semitones, Finish&& finish, double longest = whole)
    {
        const auto& from = drums::getMeasuredHits (kit);
        const auto found = from.drums.find (drum);
        Hits hits;

        for (size_t strength = 0; strength < (found != from.drums.end() ? found->second.size() : 1); ++strength)
            hits.push_back (finish (realHit (kit, drum, strength, semitones, longest)));

        return hits;
    }

    Hits real (std::string_view kit, std::string_view drum, double semitones = 0.0)
    {
        return real (kit, drum, semitones, [] (Audio hit) { return hit; });
    }

    constexpr const char* acoustic = "Acoustic";     // not user text: the names of the drums' files
    constexpr const char* percussion = "Percussion"; // not user text: as above

    //==============================================================================
    // What an engineer does to a hit.
    float getPeak (const Audio& sound)
    {
        return sound.getMagnitude (0, sound.getNumSamples());
    }

    Audio peakingAt (Audio sound, double decibels)
    {
        if (const auto peak = getPeak (sound); peak > 0.0f)
            sound.applyGain (dsp::decibelsToGain ((float) decibels) / peak);

        return sound;
    }

    // At a gain in decibels for each moment, in straight lines from one 32nd sample to the next.
    template <typename Gain>
    Audio withGain (Audio sound, Gain&& gainAt)
    {
        constexpr int step = 32;
        auto gain = dsp::decibelsToGain ((float) gainAt (0.0));

        for (int from = 0; from < sound.getNumSamples(); from += step)
        {
            const auto next = dsp::decibelsToGain ((float) gainAt ((from + step) / rate));
            sound.applyGainRamp (from, std::min (step, sound.getNumSamples() - from), gain, next);
            gain = next;
        }

        return sound;
    }

    // Its first milliseconds, and what rings after them, each so many decibels louder or quieter.
    Audio shaped (Audio sound, double attack, double sustain)
    {
        return withGain (std::move (sound),
                         [=] (double t) { return attack * std::exp (-t / 0.008) + sustain * (1.0 - std::exp (-t / 0.03)); });
    }

    // Driven so many decibels into a soft clip, its peak where it was.
    Audio driven (Audio sound, double decibels)
    {
        const auto peak = std::max (1.0e-6f, getPeak (sound));
        const auto drive = dsp::decibelsToGain ((float) decibels) / peak, level = peak / std::tanh (drive * peak);

        for (int channel = 0; channel < sound.getNumChannels(); ++channel)
            for (auto* samples = sound.getWritePointer (channel); auto& sample : std::span (samples, (size_t) sound.getNumSamples()))
                sample = level * std::tanh (drive * sample);

        return sound;
    }

    Audio withoutLows (Audio sound, double hertz)
    {
        for (int channel = 0; channel < sound.getNumChannels(); ++channel)
        {
            juce::IIRFilter filter;
            filter.setCoefficients (juce::IIRCoefficients::makeHighPass (rate, hertz, 0.707));
            filter.processSamples (sound.getWritePointer (channel), sound.getNumSamples());
        }

        return sound;
    }

    // Sounds added together, each at its gain: as long as the longest, in stereo if any of them is.
    Audio layered (std::initializer_list<std::pair<Audio, float>> layers)
    {
        auto channels = 1, length = 0;

        for (const auto& layer : layers)
        {
            channels = std::max (channels, layer.first.getNumChannels());
            length = std::max (length, layer.first.getNumSamples());
        }

        Audio mixed (channels, length);
        mixed.clear();

        for (const auto& layer : layers)
            for (int channel = 0; channel < channels; ++channel)
                mixed.addFrom (channel, 0, layer.first, std::min (channel, layer.first.getNumChannels() - 1), 0,
                               layer.first.getNumSamples(), layer.second);

        return mixed;
    }

    // As an old sampler plays it back, read at a low rate and few bits, dull and warm.
    Audio dusty (Audio sound, const DustShape& shape)
    {
        drums::makeDusty (sound, rate, shape);
        return sound;
    }

    //==============================================================================
    // The default kit: a real kit worked on as for a record, tight and forward, its kick over a sub. Its drums are the Acoustic
    // kit's; that one plays them as they are.
    Hits studioKick()
    {
        // not user text: a measured drum's name in its file
        return real (acoustic, "Kick", -3.0,
                     [] (Audio hit)
                     {
                         return driven (layered ({ { peakingAt (shaped (std::move (hit), 2.0, -4.0), 0.0), 1.0f },
                                                   { makeKick (rate, 130.0, 47.0, 0.022, 0.16, 0.5, 0.0, 1.0), 0.75f } }),
                                        5.0);
                     });
    }

    // Damped, as a drummer tapes a head for a record: a second of it is all there is.
    Hits studioTom (const char* drum, double semitones)
    {
        return real (
            acoustic, drum, semitones,
            [] (Audio hit)
            {
                return driven (withGain (shaped (std::move (hit), 2.0, -2.0), [] (double t) { return -25.0 * std::max (0.0, t - 0.15); }),
                               4.0);
            },
            1.2);
    }

    Hits studioHat (const char* drum)
    {
        return real (acoustic, drum, 1.0, [] (Audio hit) { return withoutLows (std::move (hit), 350.0); });
    }

    // The lo-fi kit: the real kit tuned down and played back by an old sampler, at twelve bits and 26 kHz; its lower drums
    // duller.
    constexpr double lofiTuning = -3.0;

    Audio sampled (Audio sound, double cutoffHz)
    {
        return dusty (peakingAt (std::move (sound), -1.0), { .heldRate = 26040.0, .bits = 12, .cutoffHz = cutoffHz, .drive = 1.6 });
    }

    Hits lofi (const char* drum, double semitones = lofiTuning, double cutoffHz = 7500.0)
    {
        return real (acoustic, drum, semitones, [=] (Audio hit) { return sampled (std::move (hit), cutoffHz); });
    }

    // Its snares, without the lows that tuning them down brings under the kick.
    Hits lofiSnare (const char* drum, double semitones)
    {
        return real (acoustic, drum, semitones, [] (Audio hit) { return sampled (withoutLows (std::move (hit), 140.0), 7500.0); });
    }

    constexpr double lofiLows = 5000.0; // the cutoff of its kick and toms

    // The synthwave kit (docs/presets.md): the 80s' digital drum machines as synthwave plays them. Its hits as the LinnDrum
    // and the Oberheim DMX played theirs, 8-bit mu-law samples at 28 kHz, a little clipped; the gated rooms of the 80s on its
    // snares, claps and toms; Simmons SDS-V toms and second snare; and the 909's and the 707's 6-bit hats and cymbals.
    Audio linnGrit (Audio sound)
    {
        drums::makeDusty (sound, rate, { .heldRate = 28000.0, .bits = 8, .cutoffHz = 12000.0, .drive = 1.0, .muLaw = true });
        return sound;
    }

    Audio gated (const Audio& drum, const drums::GatedReverbShape& shape)
    {
        return drums::addGatedReverb (drum, rate, shape);
    }

    // Its toms, as the SDS-V's: each settles at its pitch from an octave above (the high ones from three quarters of one),
    // the low ones bending slower and ringing longer, with a little noise darkening as it fades and a click; in a gated room
    // 12 dB under the hit, under 6 kHz, held 280 ms. The place is 0 for the lowest tom and 1 for the highest.
    Audio synthwaveTom (double hz, double place)
    {
        const auto tom = drums::makeSimmons (rate, { .startHz = hz * std::pow (2.0, (12.0 - 3.0 * place) / 12.0),
                                                     .endHz = hz,
                                                     .bendSeconds = 0.18 - 0.07 * place,
                                                     .toneSeconds = 0.16 - 0.07 * place,
                                                     .noise = 0.15,
                                                     .noiseFromHz = 4000.0,
                                                     .noiseToHz = 600.0,
                                                     .sweepSeconds = 0.15,
                                                     .noiseSeconds = 0.08,
                                                     .click = 0.4,
                                                     .length = 1.2 - 0.5 * place,
                                                     .drive = 1.2,
                                                     .seed = (int) hz });
        return gated (tom, { .gateSeconds = 0.28, .level = 0.25, .highCut = 6000.0, .seed = (int) hz + 1 });
    }

    // Its hats and cymbals, as the 909's and the 707's: their metal (the 808's six squares through its bands) held at one
    // level, sampled at six bits and 25 kHz, and the envelope put on after, as their VCAs did, so that the grit fades with
    // the sound. Each layer at its level.
    struct MetalLayer
    {
        HatShape shape;
        float level = 1.0f;
    };

    Audio sampledMetal (std::initializer_list<MetalLayer> layers, double attackSeconds, double decaySeconds, double length)
    {
        Audio sound (1, (int) (length * rate));
        sound.clear();

        for (const auto& layer : layers)
        {
            auto held = layer.shape;
            held.decaySeconds = 1000.0; // the envelope comes after
            held.length = length;
            sound.addFrom (0, 0, makeHat (rate, held), 0, 0, sound.getNumSamples(), layer.level);
        }

        // At full scale, as their ROMs held them, so that the six bits span the sound.
        if (const auto peak = sound.getMagnitude (0, sound.getNumSamples()); peak > 0.0f)
            sound.applyGain (0.95f / peak);

        drums::makeDusty (sound, rate, { .heldRate = 25000.0, .bits = 6, .cutoffHz = 11000.0, .drive = 0.5 });

        for (int i = 0; i < sound.getNumSamples(); ++i)
        {
            const auto t = i / rate;
            const auto envelope = (attackSeconds > 0.0 ? std::min (1.0, t / attackSeconds) : 1.0) * std::exp (-t / decaySeconds);
            sound.setSample (0, i, sound.getSample (0, i) * (float) envelope);
        }

        return sound;
    }

    // The dark synthwave kit (docs/presets.md): natural drums, clean and full band, each fitted to a measured drum of the
    // kind dark synthwave plays. Its snares, clap, perc and toms ring in rooms that aren't gated (DrumSynthesis.h's
    // addRoom()), dry and in the middle as they are hit, then wide and darkening as they fall.
    Audio inRoom (const Audio& drum, const drums::RoomShape& shape)
    {
        return drums::addRoom (drum, rate, shape);
    }

    // Its toms, synth toms as the 80s' drum pads made them, one rule fitted to three measured ones: a triangle falling
    // all the way through the hit from its pitch (140.7 Hz for the lowest to 297.6 Hz for the highest), the high ones
    // further and faster; held at its level (0.517 s for the lowest, less the higher) and saturated, under bright noise
    // whose low-pass closes as it fades; in a room that spreads it wide. The place is 0 for the lowest tom and 1 for the
    // highest.
    Audio darkTom (double place)
    {
        const auto hz = 140.7 * std::pow (297.6 / 140.7, place);
        const auto hold = 0.517 - 0.3993 * place;
        const auto seed = 50 + (int) std::lround (10.0 * place);
        const auto tom = drums::makeSimmons (rate, { .startHz = hz,
                                                     .endHz = hz * (0.4926 - 0.25 * place * place),
                                                     .bendSeconds = 0.4573 - 0.1132 * place,
                                                     .toneSeconds = 0.1137,
                                                     .noise = 0.3098,
                                                     .noiseFromHz = 12050.0 + 5795.0 * place,
                                                     .noiseToHz = 11840.0,
                                                     .sweepSeconds = 0.1713,
                                                     .noiseSeconds = 0.256,
                                                     .click = 0.3197,
                                                     .length = hold + 0.5,
                                                     .drive = 2.64,
                                                     .seed = seed,
                                                     .holdSeconds = hold });
        return inRoom (tom, { .preDelaySeconds = 0.01064,
                              .onsetSeconds = 0.02486,
                              .decaySeconds = 0.5754,
                              .highDecay = 0.5408,
                              .dampingHz = 2269.0,
                              .level = 1.489,
                              .lowCut = 115.7,
                              .highCut = 8829.0,
                              .seed = seed + 10 });
    }

    //==============================================================================
    struct Entry
    {
        std::string_view id {};       // the name projects and presets keep it by
        std::string_view name {};     // the name menus show
        Audio (*make)() = nullptr;    // as it is hit, the one way it is made
        Hits (*makeHits)() = nullptr; // or, for one measured at several strengths, each of its hits, from soft to hard
        float peak = -6.0f;           // decibels: where a hard hit peaks
    };

    // Each kit in the pads' order: General MIDI's drums from note 36, a kick, up to 51, a ride.
    // not user text in the block below: the IDs projects keep, and the measured drums' names in their files
    constexpr Entry entries[] = {
        // The default kit, which a new sampler plays, balanced as a kit since no preset is there to do it.
        { "Kick", words::kick, nullptr, [] { return studioKick(); }, -4.0f },
        { "Rim", words::rim, nullptr, [] { return real (acoustic, "Side Stick"); }, -2.5f },
        { "Snare", words::snare, nullptr, []
          { return real (acoustic, "Snare", -1.0, [] (Audio hit) { return driven (shaped (std::move (hit), 2.0, 0.0), 4.0); }); }, -4.0f },
        { "Clap", words::clap,
          []
          {
              return layered (
                  { { drums::make909Clap (rate), 1.0f }, { peakingAt (realHit (acoustic, "Snare", hardest, 4.0), 0.0), 0.35f } });
          },
          nullptr, -2.0f },
        { "Snare 2", words::snare2, nullptr,
          [] { return real (acoustic, "Rimshot", 0.0, [] (Audio hit) { return driven (std::move (hit), 3.0); }); }, -3.5f },
        { "Low Tom", words::lowTom, nullptr, [] { return studioTom ("Low Tom", -5.0); }, -9.5f },
        { "Closed Hat", words::closedHat, nullptr, [] { return studioHat ("Closed Hat"); }, -8.5f },
        { "Floor Tom", words::floorTom, nullptr, [] { return studioTom ("Low Tom", -2.0); }, -10.0f },
        { "Pedal Hat", words::pedalHat, nullptr, [] { return studioHat ("Pedal Hat"); }, -8.0f },
        { "Mid Tom", words::midTom, nullptr, [] { return studioTom ("Low Tom", 1.0); }, -10.0f },
        { "Open Hat", words::openHat, nullptr, [] { return studioHat ("Open Hat"); }, -14.5f },
        { "Mid Tom 2", words::midTom2, nullptr, [] { return studioTom ("High Tom", -4.0); }, -8.0f },
        { "High Tom", words::highTom, nullptr, [] { return studioTom ("High Tom", -1.0); }, -7.0f },
        { "Crash", words::crash, nullptr, [] { return real (acoustic, "Crash"); }, -17.0f },
        { "High Tom 2", words::highTom2, nullptr, [] { return studioTom ("High Tom", 2.0); }, -7.5f },
        { "Ride", words::ride, nullptr, [] { return real (acoustic, "Ride"); }, -5.5f },

        // A real kit, a jazz drummer's (MeasuredHits.h), as its microphones heard it, each drum at one to four strengths; its toms
        // are two, tuned to six.
        { "Acoustic Kick", words::acousticKick, nullptr, [] { return real (acoustic, "Kick"); } },
        { "Acoustic Side Stick", words::acousticSideStick, nullptr, [] { return real (acoustic, "Side Stick"); } },
        { "Acoustic Snare", words::acousticSnare, nullptr, [] { return real (acoustic, "Snare"); } },
        { "Acoustic Flam", words::acousticFlam, nullptr, [] { return real (acoustic, "Flam"); } },
        { "Acoustic Rimshot", words::acousticRimshot, nullptr, [] { return real (acoustic, "Rimshot"); } },
        { "Acoustic Low Tom", words::acousticLowTom, nullptr, [] { return real (acoustic, "Low Tom", -3.0); } },
        { "Acoustic Closed Hat", words::acousticClosedHat, nullptr, [] { return real (acoustic, "Closed Hat"); } },
        { "Acoustic Floor Tom", words::acousticFloorTom, nullptr, [] { return real (acoustic, "Low Tom"); } },
        { "Acoustic Pedal Hat", words::acousticPedalHat, nullptr, [] { return real (acoustic, "Pedal Hat"); } },
        { "Acoustic Mid Tom", words::acousticMidTom, nullptr, [] { return real (acoustic, "Low Tom", 3.0); } },
        { "Acoustic Open Hat", words::acousticOpenHat, nullptr, [] { return real (acoustic, "Open Hat"); } },
        { "Acoustic Mid Tom 2", words::acousticMidTom2, nullptr, [] { return real (acoustic, "High Tom", -3.0); } },
        { "Acoustic High Tom", words::acousticHighTom, nullptr, [] { return real (acoustic, "High Tom"); } },
        { "Acoustic Crash", words::acousticCrash, nullptr, [] { return real (acoustic, "Crash"); } },
        { "Acoustic High Tom 2", words::acousticHighTom2, nullptr, [] { return real (acoustic, "High Tom", 3.0); } },
        { "Acoustic Ride", words::acousticRide, nullptr, [] { return real (acoustic, "Ride"); } },

        // The 808's sixteen voices (DrumMachines.h), General MIDI's drums where it has them, its own where it hasn't: its
        // claves for the second snare, its maracas for the pedal hat, its three congas between its three toms, its cymbal
        // for the crash and its cowbell for the ride.
        { "808 Kick", words::kick808, [] { return drums::make808Kick (rate); } },
        { "808 Rim", words::rim808, [] { return drums::make808Rim (rate); } },
        { "808 Snare", words::snare808, [] { return drums::make808Snare (rate); } },
        { "808 Clap", words::clap808, [] { return drums::make808Clap (rate); } },
        { "808 Claves", words::claves808, [] { return drums::make808Claves (rate); } },
        { "808 Low Tom", words::lowTom808, [] { return drums::make808Tom (rate, 90.0, 0.2); } },
        { "808 Closed Hat", words::closedHat808, [] { return drums::make808ClosedHat (rate); } },
        { "808 Mid Tom", words::midTom808, [] { return drums::make808Tom (rate, 135.0, 0.13); } },
        { "808 Maracas", words::maracas808, [] { return drums::make808Maracas (rate); } },
        { "808 High Tom", words::highTom808, [] { return drums::make808Tom (rate, 185.0, 0.1); } },
        { "808 Open Hat", words::openHat808, [] { return drums::make808OpenHat (rate); } },
        { "808 Low Conga", words::lowConga808, [] { return drums::make808Conga (rate, 185.0, 0.18); } },
        { "808 Mid Conga", words::midConga808, [] { return drums::make808Conga (rate, 280.0, 0.1); } },
        { "808 Cymbal", words::cymbal808, [] { return drums::make808Cymbal (rate); } },
        { "808 High Conga", words::highConga808, [] { return drums::make808Conga (rate, 400.0, 0.08); } },
        { "808 Cowbell", words::cowbell808, [] { return drums::make808Cowbell (rate); } },

        // House: the 909's drums layered as records layer them, the kick over a sub, the clap over a snare, the hats over real
        // ones; and real percussion where a rock kit has its toms.
        { "House Kick", words::houseKick,
          []
          {
              return driven (layered ({ { peakingAt (drums::make909Kick (rate), 0.0), 1.0f },
                                        { makeKick (rate, 150.0, 50.0, 0.02, 0.2, 0.42, 0.0, 1.0), 0.35f } }),
                             4.0);
          } },
        { "House Rim", words::houseRim, nullptr, [] { return real (acoustic, "Side Stick", 4.0); } },
        { "House Snare", words::houseSnare,
          []
          {
              return layered ({ { peakingAt (drums::make909Snare (rate), 0.0), 1.0f },
                                { peakingAt (realHit (acoustic, "Snare", 2, 2.0), 0.0), 0.45f } });
          } },
        { "House Clap", words::houseClap,
          []
          {
              return layered ({ { peakingAt (drums::make909Clap (rate), 0.0), 1.0f },
                                { peakingAt (withoutLows (realHit (acoustic, "Snare", hardest, 5.0), 700.0), 0.0), 0.28f } });
          } },
        { "House Snare 2", words::houseSnare2, [] { return drums::make909Snare (rate, 0.7, 0.85, 215.0); } },
        { "House Low Conga", words::houseLowConga, nullptr, [] { return real (percussion, "Conga"); } },
        { "House Closed Hat", words::houseClosedHat,
          []
          {
              return layered ({ { peakingAt (drums::make909ClosedHat (rate), 0.0), 1.0f },
                                { peakingAt (realHit (acoustic, "Closed Hat", 1, 5.0), 0.0), 0.35f } });
          } },
        { "House High Conga", words::houseHighConga, nullptr, [] { return real (percussion, "High Conga"); } },
        { "House Shaker", words::houseShaker, nullptr, [] { return real (percussion, "Shaker", 2.0); } },
        { "House Low Bongo", words::houseLowBongo, nullptr, [] { return real (percussion, "Low Bongo"); } },
        { "House Open Hat", words::houseOpenHat,
          []
          {
              return layered ({ { peakingAt (drums::make909OpenHat (rate), 0.0), 1.0f },
                                { peakingAt (withoutLows (realHit (acoustic, "Open Hat", hardest, 4.0), 2000.0), 0.0), 0.25f } });
          } },
        { "House High Bongo", words::houseHighBongo, nullptr, [] { return real (percussion, "High Bongo"); } },
        { "House Tambourine", words::houseTambourine, nullptr, [] { return real (percussion, "Tambourine", -2.0); } },
        { "House Crash", words::houseCrash,
          []
          {
              return layered ({ { peakingAt (drums::make909Crash (rate), 0.0), 1.0f },
                                { peakingAt (realHit (acoustic, "Crash", hardest), 0.0), 0.5f } });
          } },
        { "House Cowbell", words::houseCowbell, nullptr, [] { return real (percussion, "Cowbell"); } },
        { "House Ride", words::houseRide, [] { return drums::make909Ride (rate); } },

        // Lo-fi: the real kit, tuned down and played back by an old sampler.
        { "Lo-Fi Kick", words::loFiKick, nullptr,
          []
          {
              return real (acoustic, "Kick", lofiTuning,
                           [] (Audio hit)
                           {
                               return sampled (layered ({ { peakingAt (std::move (hit), 0.0), 1.0f },
                                                          { makeKick (rate, 105.0, 50.0, 0.03, 0.14, 0.45, 0.0, 1.0), 0.5f } }),
                                               lofiLows);
                           });
          } },
        { "Lo-Fi Rim", words::loFiRim, nullptr, [] { return lofi ("Side Stick"); } },
        { "Lo-Fi Snare", words::loFiSnare, nullptr, [] { return lofiSnare ("Snare", lofiTuning); } },
        { "Lo-Fi Clap", words::loFiClap,
          []
          {
              return sampled (
                  layered (
                      { { peakingAt (
                              makeClap (
                                  rate,
                                  { .centreHz = 950.0, .q = 1.1, .lowCut = 400.0, .spread = 1.1, .tailSeconds = 0.14, .length = 0.55 }),
                              0.0),
                          1.0f },
                        { peakingAt (realHit (acoustic, "Rimshot", 1, lofiTuning), 0.0), 0.4f } }),
                  7500.0);
          } },
        { "Lo-Fi Snare 2", words::loFiSnare2, nullptr, [] { return lofiSnare ("Rimshot", lofiTuning - 1.0); } },
        { "Lo-Fi Low Tom", words::loFiLowTom, nullptr, [] { return lofi ("Low Tom", -5.0, lofiLows); } },
        { "Lo-Fi Closed Hat", words::loFiClosedHat, nullptr, [] { return lofi ("Closed Hat"); } },
        { "Lo-Fi Floor Tom", words::loFiFloorTom, nullptr, [] { return lofi ("Low Tom", -2.0, lofiLows); } },
        { "Lo-Fi Pedal Hat", words::loFiPedalHat, nullptr, [] { return lofi ("Pedal Hat"); } },
        { "Lo-Fi Mid Tom", words::loFiMidTom, nullptr, [] { return lofi ("Low Tom", 1.0, lofiLows); } },
        { "Lo-Fi Open Hat", words::loFiOpenHat, nullptr, [] { return lofi ("Open Hat"); } },
        { "Lo-Fi Mid Tom 2", words::loFiMidTom2, nullptr, [] { return lofi ("High Tom", -4.0, lofiLows); } },
        { "Lo-Fi High Tom", words::loFiHighTom, nullptr, [] { return lofi ("High Tom", -1.0, lofiLows); } },
        { "Lo-Fi Crash", words::loFiCrash, nullptr, [] { return lofi ("Crash"); } },
        { "Lo-Fi Shaker", words::loFiShaker, nullptr,
          [] { return real (percussion, "Shaker", -2.0, [] (Audio hit) { return sampled (std::move (hit), 7500.0); }); } },
        { "Lo-Fi Ride", words::loFiRide, nullptr, [] { return lofi ("Ride"); } },

        // The 909's (DrumMachines.h): its analog kick, snare, toms, rim shot and clap, and its sampled hats, crash and ride;
        // a snappier second snare, a shorter open hat for the pedal hat, and each tom tuned low and high, as its Tune knobs
        // tune them.
        { "909 Kick", words::kick909, [] { return drums::make909Kick (rate); } },
        { "909 Rim", words::rim909, [] { return drums::make909Rim (rate); } },
        { "909 Snare", words::snare909, [] { return drums::make909Snare (rate); } },
        { "909 Clap", words::clap909, [] { return drums::make909Clap (rate); } },
        { "909 Snare 2", words::snare2909, [] { return drums::make909Snare (rate, 0.85, 0.95, 205.0); } },
        { "909 Low Tom", words::lowTom909, [] { return drums::make909Tom (rate, 82.0, 0.42); } },
        { "909 Closed Hat", words::closedHat909, [] { return drums::make909ClosedHat (rate); } },
        { "909 Low Tom 2", words::lowTom2909, [] { return drums::make909Tom (rate, 96.0, 0.4); } },
        { "909 Pedal Hat", words::pedalHat909, [] { return drums::make909OpenHat (rate, 0.12); } },
        { "909 Mid Tom", words::midTom909, [] { return drums::make909Tom (rate, 120.0, 0.36); } },
        { "909 Open Hat", words::openHat909, [] { return drums::make909OpenHat (rate, 0.6); } },
        { "909 Mid Tom 2", words::midTom2909, [] { return drums::make909Tom (rate, 138.0, 0.34); } },
        { "909 High Tom", words::highTom909, [] { return drums::make909Tom (rate, 165.0, 0.3); } },
        { "909 Crash", words::crash909, [] { return drums::make909Crash (rate); } },
        { "909 High Tom 2", words::highTom2909, [] { return drums::make909Tom (rate, 190.0, 0.28); } },
        { "909 Ride", words::ride909, [] { return drums::make909Ride (rate); } },

        // Trap: a short kick over a long 808 (G1), a crisp snare and a layered clap on the backbeat, tight hats for rolls, a
        // snap, a rim, 808-style toms, a saturated cowbell as phonk plays it, and a shaker, tambourine and crash.
        { "Trap Kick", words::trapKick, [] { return drums::makePunchKick (rate); } },
        { "Trap Rim", words::trapRim, [] { return makeKick (rate, 1900.0, 1700.0, 0.001, 0.008, 0.06, 0.8, 3.0); } },
        { "Trap Snare", words::trapSnare, [] { return drums::makeCrispSnare (rate); } },
        { "Trap Clap", words::trapClap, [] { return drums::makeLayeredClap (rate); } },
        { "Trap Snap", words::trapSnap, [] { return drums::makeSnap (rate); } },
        { "Trap 808", words::trap808, [] { return drums::makeLongBass808 (rate); } },
        { "Trap Closed Hat", words::trapClosedHat, [] { return drums::makeTightHat (rate, 0.05); } },
        { "Trap Low Tom", words::trapLowTom, [] { return drums::make808Tom (rate, 100.0, 0.45); } },
        { "Trap Roll Hat", words::trapRollHat, [] { return drums::makeTightHat (rate, 0.025); } },
        { "Trap High Tom", words::trapHighTom, [] { return drums::make808Tom (rate, 150.0, 0.35); } },
        { "Trap Open Hat", words::trapOpenHat, [] { return drums::makeTightHat (rate, 0.4); } },
        { "Trap Cowbell", words::trapCowbell, [] { return drums::make808Cowbell (rate, 2.5); } },
        { "Trap Shaker", words::trapShaker, nullptr, [] { return real (percussion, "Shaker", 3.0); } },
        { "Trap Crash", words::trapCrash, [] { return drums::make808Cymbal (rate, 1.2, 0.75); } },
        { "Trap Perc", words::trapPerc, nullptr, [] { return real (percussion, "High Woodblock", 2.0); } },
        { "Trap Tambourine", words::trapTambourine, nullptr, [] { return real (percussion, "Tambourine", 3.0); } },

        // A rhythm box, as the CR-78: its fourteen voices and its open hat, a second snare, General MIDI's drums where it has
        // them and its own percussion between them (DrumMachines.h).
        { "Rhythm Box Kick", words::rhythmBoxKick, [] { return drums::makeBoxKick (rate); } },
        { "Rhythm Box Rim", words::rhythmBoxRim, [] { return drums::makeBoxRim (rate); } },
        { "Rhythm Box Snare", words::rhythmBoxSnare, [] { return drums::makeBoxSnare (rate); } },
        { "Rhythm Box Claves", words::rhythmBoxClaves, [] { return drums::makeBoxClaves (rate); } },
        { "Rhythm Box Guiro", words::rhythmBoxGuiro, [] { return drums::makeBoxGuiro (rate); } },
        { "Rhythm Box Conga", words::rhythmBoxConga, [] { return drums::makeBoxDrum (rate, 175.0, 0.25); } },
        { "Rhythm Box Closed Hat", words::rhythmBoxClosedHat, [] { return drums::makeBoxHat (rate, 0.06); } },
        { "Rhythm Box Low Bongo", words::rhythmBoxLowBongo, [] { return drums::makeBoxDrum (rate, 290.0, 0.14); } },
        { "Rhythm Box Metal", words::rhythmBoxMetal, [] { return drums::makeBoxMetal (rate); } },
        { "Rhythm Box High Bongo", words::rhythmBoxHighBongo, [] { return drums::makeBoxDrum (rate, 410.0, 0.1); } },
        { "Rhythm Box Open Hat", words::rhythmBoxOpenHat, [] { return drums::makeBoxHat (rate, 0.45); } },
        { "Rhythm Box Tambourine", words::rhythmBoxTambourine, [] { return drums::makeBoxTambourine (rate); } },
        { "Rhythm Box Maracas", words::rhythmBoxMaracas, [] { return drums::makeBoxMaracas (rate); } },
        { "Rhythm Box Cymbal", words::rhythmBoxCymbal, [] { return drums::makeBoxCymbal (rate); } },
        { "Rhythm Box Cowbell", words::rhythmBoxCowbell, [] { return drums::makeBoxCowbell (rate); } },
        { "Rhythm Box Snare 2", words::rhythmBoxSnare2,
          []
          {
              return makeSnare (rate, { .lowHz = 215.0,
                                        .highHz = 390.0,
                                        .lowSeconds = 0.03,
                                        .highSeconds = 0.02,
                                        .snaresSeconds = 0.06,
                                        .snaresLevel = 0.9,
                                        .snaresLowCut = 2500.0,
                                        .snaresHighCut = 8000.0,
                                        .length = 0.25,
                                        .drive = 1.4,
                                        .seed = 78 });
          } },

        // Real hand percussion (MeasuredHits.h): congas, open and muted, bongos, timbales, agogo bells, woodblocks and claves, and
        // what is shaken and struck: shaker, cabasa, tambourine and triangle.
        { "Percussion Conga", words::percussionConga, nullptr, [] { return real (percussion, "Conga"); } },
        { "Percussion Muted Conga", words::percussionMutedConga, nullptr, [] { return real (percussion, "Muted Conga"); } },
        { "Percussion High Conga", words::percussionHighConga, nullptr, [] { return real (percussion, "High Conga"); } },
        { "Percussion Low Bongo", words::percussionLowBongo, nullptr, [] { return real (percussion, "Low Bongo"); } },
        { "Percussion High Bongo", words::percussionHighBongo, nullptr, [] { return real (percussion, "High Bongo"); } },
        { "Percussion Low Timbale", words::percussionLowTimbale, nullptr, [] { return real (percussion, "Low Timbale"); } },
        { "Percussion Shaker", words::percussionShaker, nullptr, [] { return real (percussion, "Shaker"); } },
        { "Percussion High Timbale", words::percussionHighTimbale, nullptr, [] { return real (percussion, "High Timbale"); } },
        { "Percussion Cabasa", words::percussionCabasa, nullptr, [] { return real (percussion, "Cabasa"); } },
        { "Percussion Low Agogo", words::percussionLowAgogo, nullptr, [] { return real (percussion, "Low Agogo"); } },
        { "Percussion Tambourine", words::percussionTambourine, nullptr, [] { return real (percussion, "Tambourine"); } },
        { "Percussion High Agogo", words::percussionHighAgogo, nullptr, [] { return real (percussion, "High Agogo"); } },
        { "Percussion Claves", words::percussionClaves, nullptr, [] { return real (percussion, "Claves"); } },
        { "Percussion Low Woodblock", words::percussionLowWoodblock, nullptr, [] { return real (percussion, "Low Woodblock"); } },
        { "Percussion Triangle", words::percussionTriangle, nullptr, [] { return real (percussion, "Triangle"); } },
        { "Percussion High Woodblock", words::percussionHighWoodblock, nullptr, [] { return real (percussion, "High Woodblock"); } },

        // Synthwave: the 80s' digital drum machines as synthwave plays them (docs/presets.md, after what its producers and its
        // sample packs say defines it): a LinnDrum's or DMX's punchy kick over a sub, snare, clap and rim, 8-bit; the gated
        // rooms of the 80s on the snares, the clap and the toms; the Simmons SDS-V's second snare and toms; and the 909's and
        // the 707's 6-bit hats and cymbals, the open hat choked by the closed and the pedal.
        { "Synthwave Kick", words::synthwaveKick,
          []
          {
              // A sine falling from 190 to 52 Hz (the sub under the punch), a wooden knock falling from 400 to 200 Hz 12 dB
              // under it and a click above 3 kHz, clipped a little; then a gated room 24 dB under it, under 5 kHz, for a tenth
              // of a second.
              auto kick = makeKick (rate, { .startHz = 190.0,
                                            .endHz = 52.0,
                                            .pitchSeconds = 0.025,
                                            .decaySeconds = 0.055,
                                            .click = 0.6,
                                            .clickHz = 4000.0,
                                            .clickSeconds = 0.0007,
                                            .length = 0.45,
                                            .drive = 1.4,
                                            .seed = 91 });
              const auto knock = makeKick (rate, { .startHz = 400.0,
                                                   .endHz = 200.0,
                                                   .pitchSeconds = 0.006,
                                                   .decaySeconds = 0.012,
                                                   .click = 0.0,
                                                   .length = 0.1,
                                                   .drive = 1.0 });
              kick.addFrom (0, 0, knock, 0, 0, knock.getNumSamples(), 0.25f);
              return gated (linnGrit (kick), { .gateSeconds = 0.1, .closeSeconds = 0.03, .level = 0.06, .highCut = 5000.0, .seed = 92 });
          } },
        { "Synthwave Rim", words::synthwaveRim,
          []
          {
              // A rim shot's two partials, 480 Hz and 1.6 kHz, with a click.
              return linnGrit (makeSnare (rate, { .lowHz = 480.0,
                                                  .highHz = 1600.0,
                                                  .lowSeconds = 0.012,
                                                  .highSeconds = 0.008,
                                                  .snaresSeconds = 0.003,
                                                  .snaresLevel = 0.3,
                                                  .snaresLowCut = 2000.0,
                                                  .snaresHighCut = 9000.0,
                                                  .length = 0.12,
                                                  .drive = 1.2,
                                                  .seed = 93,
                                                  .lowLevel = 0.6,
                                                  .highLevel = 0.5 }));
          } },
        { "Synthwave Snare", words::synthwaveSnare,
          []
          {
              // A LinnDrum's snare, its shell at 175 and 320 Hz under its snares' noise from 1.5 to 9 kHz; in the gated room
              // the 80s gave it, 6 dB under the hit, held a quarter of a second and then shut.
              const auto snare = makeSnare (rate, { .lowHz = 175.0,
                                                    .highHz = 320.0,
                                                    .lowSeconds = 0.04,
                                                    .highSeconds = 0.025,
                                                    .snaresSeconds = 0.05,
                                                    .snaresLevel = 0.7,
                                                    .snaresLowCut = 1500.0,
                                                    .snaresHighCut = 9000.0,
                                                    .length = 0.35,
                                                    .drive = 1.3,
                                                    .seed = 94 });
              return gated (linnGrit (snare), { .gateSeconds = 0.25, .level = 0.5, .seed = 95 });
          } },
        { "Synthwave Clap", words::synthwaveClap,
          []
          {
              // The 808's clap, its four bursts 9 ms apart through a band at 1.1 kHz; in a gated room 9 dB under it, held 150 ms.
              const auto clap = makeClap (
                  rate, { .centreHz = 1100.0, .q = 1.5, .lowCut = 400.0, .spread = 0.857, .tailSeconds = 0.05, .length = 0.3, .seed = 96 });
              return gated (linnGrit (clap), { .gateSeconds = 0.15, .level = 0.355, .seed = 97 });
          } },
        { "Synthwave Snare 2", words::synthwaveSnare2,
          []
          {
              // The SDS-V's snare: a triangle at 210 Hz bending down seven semitones in about 50 ms under mostly noise, whose
              // low-pass falls from 10 kHz to 2.5 kHz, and a click; in a gated room 8 dB under it, held 200 ms.
              const auto snare = drums::makeSimmons (rate, { .startHz = 210.0,
                                                             .endHz = 210.0 * std::pow (2.0, -7.0 / 12.0),
                                                             .bendSeconds = 0.017,
                                                             .toneSeconds = 0.06,
                                                             .noise = 0.7,
                                                             .noiseFromHz = 10000.0,
                                                             .noiseToHz = 2500.0,
                                                             .sweepSeconds = 0.05,
                                                             .noiseSeconds = 0.07,
                                                             .click = 0.5,
                                                             .length = 0.4,
                                                             .drive = 1.3,
                                                             .seed = 98 });
              return gated (snare, { .gateSeconds = 0.2, .level = 0.4, .seed = 99 });
          } },
        { "Synthwave Low Tom", words::synthwaveLowTom, [] { return synthwaveTom (70.0, 0.0); } },
        { "Synthwave Closed Hat", words::synthwaveClosedHat,
          [] { return sampledMetal ({ { { .noise = 0.2, .centreHz = 7100.0, .lowCut = 8000.0, .seed = 100 } } }, 0.0, 0.015, 0.2); } },
        { "Synthwave Floor Tom", words::synthwaveFloorTom, [] { return synthwaveTom (85.0, 0.2); } },
        { "Synthwave Pedal Hat", words::synthwavePedalHat,
          [] { return sampledMetal ({ { { .noise = 0.2, .centreHz = 7100.0, .lowCut = 8000.0, .seed = 101 } } }, 0.003, 0.03, 0.3); } },
        { "Synthwave Mid Tom", words::synthwaveMidTom, [] { return synthwaveTom (100.0, 0.4); } },
        { "Synthwave Open Hat", words::synthwaveOpenHat,
          [] { return sampledMetal ({ { { .noise = 0.2, .centreHz = 7100.0, .lowCut = 8000.0, .seed = 102 } } }, 0.0, 0.1, 0.65); } },
        { "Synthwave Mid Tom 2", words::synthwaveMidTom2, [] { return synthwaveTom (120.0, 0.6); } },
        { "Synthwave High Tom", words::synthwaveHighTom, [] { return synthwaveTom (145.0, 0.8); } },
        { "Synthwave Crash", words::synthwaveCrash,
          []
          {
              // The 808's metal through both its cymbal's bands, 7.1 and 3.44 kHz, with noise, ringing nearly two seconds.
              return sampledMetal ({ { { .noise = 0.5, .centreHz = 7100.0, .lowCut = 5000.0, .seed = 103 }, 1.0f },
                                     { { .noise = 0.5, .centreHz = 3440.0, .lowCut = 2500.0, .seed = 104 }, 0.8f } },
                                   0.0, 0.4, 2.2);
          } },
        { "Synthwave High Tom 2", words::synthwaveHighTom2, [] { return synthwaveTom (175.0, 1.0); } },
        { "Synthwave Ride", words::synthwaveRide,
          []
          {
              // Its 3.44 kHz band forward, with less noise, ringing a second and a half.
              return sampledMetal ({ { { .noise = 0.15, .centreHz = 3440.0, .lowCut = 2800.0, .seed = 105 }, 1.0f },
                                     { { .noise = 0.15, .centreHz = 7100.0, .lowCut = 6000.0, .seed = 106 }, 0.5f } },
                                   0.0, 0.33, 1.8);
          } },

        // Dark synthwave: the natural, dark drums of darksynth and outrun as they are played now (docs/presets.md), each
        // fitted to a measured drum of that kind and made clean and full band. A short, boomed kick; a low snare, a clap
        // of five strikes and a struck-metal perc, each in a wide room left to ring; a flat, bright open hat, cut; synth
        // toms, a crash and a ride.
        { "Dark Synthwave Kick", words::darkSynthwaveKick,
          []
          {
              // A sine falling from 410 Hz in its first milliseconds to 80 Hz, swelling in over 9 ms and held 50 ms, then
              // cut; its body through a bell at 64 Hz and a shelf under 45 Hz of its own, the boom an engineer's equalizer
              // gives a kick, which rings on at about 65 Hz once the body is cut; and a broad knock around 800 Hz, partly
              // struck, partly noise. No room.
              return makeKick (rate, { .chirpHz = 408.2,
                                       .chirpSeconds = 0.008165,
                                       .startHz = 113.8,
                                       .endHz = 78.56,
                                       .pitchSeconds = 0.01051,
                                       .attackSeconds = 0.008913,
                                       .holdSeconds = 0.04873,
                                       .decaySeconds = 0.006267,
                                       .boostHz = 64.44,
                                       .boostQ = 1.53,
                                       .boostDecibels = 15.16,
                                       .shelfHz = 45.45,
                                       .shelfDecibels = 16.65,
                                       .click = 4.757,
                                       .clickHz = 796.6,
                                       .clickSeconds = 0.007664,
                                       .clickQ = 3.09,
                                       .clickKnock = 0.1313,
                                       .noise = 0.7088,
                                       .noiseHz = 2155.0,
                                       .noiseSeconds = 0.001247,
                                       .length = 0.2,
                                       .drive = 0.428,
                                       .seed = 5 });
          } },
        { "Dark Synthwave Perc", words::darkSynthwavePerc,
          []
          {
              // Struck metal: a cluster of partials around 1 kHz and 1.7 kHz and a denser one from 3 to 6 kHz, held for the
              // strike's 20 ms under its noise, then let go, a few of them ringing on; in a small room that answers after
              // 22 ms.
              return inRoom (drums::makeStruck (rate, { .partials = { { .hz = 598.0, .tau = 0.003443, .level = 0.3524, .hold = 0.01957 },
                                                                      { .hz = 960.0, .tau = 0.003443, .level = 0.7591, .hold = 0.01957 },
                                                                      { .hz = 990.0, .tau = 0.003443, .level = 0.764, .hold = 0.01957 },
                                                                      { .hz = 1045.0, .tau = 0.003443, .level = 0.4641, .hold = 0.01957 },
                                                                      { .hz = 1071.0, .tau = 0.003443, .level = 1.0, .hold = 0.01957 },
                                                                      { .hz = 1236.0, .tau = 0.003443, .level = 0.3233, .hold = 0.01957 },
                                                                      { .hz = 1293.0, .tau = 0.003443, .level = 0.2748, .hold = 0.01957 },
                                                                      { .hz = 1427.0, .tau = 0.003443, .level = 0.291, .hold = 0.01957 },
                                                                      { .hz = 1693.0, .tau = 0.003443, .level = 0.9164, .hold = 0.01957 },
                                                                      { .hz = 1760.0, .tau = 0.003443, .level = 0.9646, .hold = 0.01957 },
                                                                      { .hz = 3183.0, .tau = 0.00559, .level = 0.3494, .hold = 0.01566 },
                                                                      { .hz = 3567.0, .tau = 0.00559, .level = 0.3494, .hold = 0.01566 },
                                                                      { .hz = 3953.0, .tau = 0.00559, .level = 0.4368, .hold = 0.01566 },
                                                                      { .hz = 4475.0, .tau = 0.00559, .level = 0.546, .hold = 0.01566 },
                                                                      { .hz = 5086.0, .tau = 0.00559, .level = 0.415, .hold = 0.01566 },
                                                                      { .hz = 6093.0, .tau = 0.00559, .level = 0.3931, .hold = 0.01566 },
                                                                      { .hz = 598.0, .tau = 0.02381, .level = 0.03994 },
                                                                      { .hz = 990.0, .tau = 0.02381, .level = 0.08987 },
                                                                      { .hz = 1071.0, .tau = 0.02381, .level = 0.09985 },
                                                                      { .hz = 1693.0, .tau = 0.02381, .level = 0.05991 },
                                                                      { .hz = 1760.0, .tau = 0.02381, .level = 0.06989 } },
                                                        .click = 2.481,
                                                        .clickHz = 3193.0,
                                                        .clickQ = 1.327,
                                                        .clickHighCut = 8257.0,
                                                        .clickHoldSeconds = 0.01221,
                                                        .clickSeconds = 0.008901,
                                                        .length = 0.25,
                                                        .drive = 0.6164,
                                                        .seed = 31 }),
                             { .preDelaySeconds = 0.02193,
                               .onsetSeconds = 0.01069,
                               .decaySeconds = 0.2539,
                               .highDecay = 0.4808,
                               .dampingHz = 3830.0,
                               .level = 0.4513,
                               .lowCut = 177.9,
                               .highCut = 8977.0,
                               .width = 1.0,
                               .seed = 32 });
          } },
        { "Dark Synthwave Snare", words::darkSynthwaveSnare,
          []
          {
              // A low shell, 148 and 170 Hz, beating, with its further modes from 124 to 295 Hz, under snares from 3.9 to
              // 9.4 kHz; in a dark room that takes most of a second to fall, its top sooner.
              return inRoom (makeSnare (rate, { .lowHz = 147.7,
                                                .highHz = 169.2,
                                                .lowSeconds = 0.04048,
                                                .highSeconds = 0.0246,
                                                .snaresSeconds = 0.07189,
                                                .snaresLevel = 0.5167,
                                                .snaresLowCut = 3890.0,
                                                .snaresHighCut = 9440.0,
                                                .length = 0.5,
                                                .drive = 1.211,
                                                .seed = 7,
                                                .lowLevel = 0.7959,
                                                .highLevel = 0.3261,
                                                .modes = { { .hz = 205.0, .tau = 0.1966, .level = 0.0302 },
                                                           { .hz = 221.5, .tau = 0.02009, .level = 0.2157 },
                                                           { .hz = 237.8, .tau = 0.02009, .level = 0.1664 },
                                                           { .hz = 256.2, .tau = 0.02009, .level = 0.2646 },
                                                           { .hz = 295.2, .tau = 0.02009, .level = 0.1064 },
                                                           { .hz = 123.5, .tau = 0.1966, .level = 0.009919 } } }),
                             { .preDelaySeconds = 0.008361,
                               .onsetSeconds = 0.03066,
                               .decaySeconds = 0.7679,
                               .highDecay = 0.5499,
                               .dampingHz = 5605.0,
                               .level = 0.8868,
                               .lowCut = 249.3,
                               .highCut = 2733.0,
                               .width = 1.0,
                               .seed = 11 });
          } },
        { "Dark Synthwave Clap", words::darkSynthwaveClap,
          []
          {
              // Five strikes through a narrow band at 1.19 kHz, a little wide, with a breath of air above them (30 dB
              // under); in a room that answers after 24 ms, nearly as loud as they are.
              return inRoom (layered ({ { makeClap (rate, { .centreHz = 1189.0,
                                                            .q = 4.799,
                                                            .lowCut = 703.2,
                                                            .spread = 1.03,
                                                            .tailSeconds = 0.01902,
                                                            .length = 0.3,
                                                            .seed = 22,
                                                            .tailLevel = 0.6144,
                                                            .strikes = 5,
                                                            .width = 0.3003 }),
                                          1.0f },
                                        { makeClap (rate, { .centreHz = 5758.0,
                                                            .q = 0.6749,
                                                            .lowCut = 2092.0,
                                                            .spread = 1.03,
                                                            .tailSeconds = 0.01902,
                                                            .length = 0.3,
                                                            .seed = 122,
                                                            .tailLevel = 0.6144,
                                                            .strikes = 5,
                                                            .width = 0.3003 }),
                                          0.0301f } }),
                             { .preDelaySeconds = 0.02386,
                               .onsetSeconds = 0.02746,
                               .decaySeconds = 0.9233,
                               .highDecay = 0.685,
                               .dampingHz = 2715.0,
                               .level = 0.5103,
                               .lowCut = 892.9,
                               .highCut = 8125.0,
                               .width = 1.0,
                               .seed = 23 });
          } },
        { "Dark Synthwave Snare 2", words::darkSynthwaveSnare2,
          []
          {
              // The snare a little higher, in a smaller room: a tighter backbeat (made in the kit's character: no measured
              // second snare).
              return inRoom (makeSnare (rate, { .lowHz = 165.0,
                                                .highHz = 190.0,
                                                .lowSeconds = 0.04048,
                                                .highSeconds = 0.0246,
                                                .snaresSeconds = 0.07189,
                                                .snaresLevel = 0.5167,
                                                .snaresLowCut = 3890.0,
                                                .snaresHighCut = 9440.0,
                                                .length = 0.5,
                                                .drive = 1.211,
                                                .seed = 8,
                                                .lowLevel = 0.7959,
                                                .highLevel = 0.3261,
                                                .modes = { { .hz = 230.0, .tau = 0.1966, .level = 0.0302 },
                                                           { .hz = 248.0, .tau = 0.02009, .level = 0.2157 },
                                                           { .hz = 266.0, .tau = 0.02009, .level = 0.1664 },
                                                           { .hz = 287.0, .tau = 0.02009, .level = 0.2646 },
                                                           { .hz = 331.0, .tau = 0.02009, .level = 0.1064 },
                                                           { .hz = 138.0, .tau = 0.1966, .level = 0.009919 } } }),
                             { .preDelaySeconds = 0.008361,
                               .onsetSeconds = 0.03066,
                               .decaySeconds = 0.35,
                               .highDecay = 0.5499,
                               .dampingHz = 5605.0,
                               .level = 0.67,
                               .lowCut = 249.3,
                               .highCut = 2733.0,
                               .width = 1.0,
                               .seed = 12 });
          } },
        { "Dark Synthwave Low Tom", words::darkSynthwaveLowTom, [] { return darkTom (0.0); } },
        { "Dark Synthwave Closed Hat", words::darkSynthwaveClosedHat,
          []
          {
              // The open hat's metal, full band above 3 kHz, falling for 90 ms and then shut; a brighter tick over its start.
              return layered ({ { makeHat (rate, { .decaySeconds = 0.05291,
                                                   .length = 0.25,
                                                   .noise = 0.2135,
                                                   .centreHz = 9394.0,
                                                   .lowCut = 3104.0,
                                                   .pitch = 0.973,
                                                   .seed = 43,
                                                   .lowCutQ = 0.5,
                                                   .holdSeconds = 0.08655,
                                                   .fadeSeconds = 0.1028 }),
                                  1.0f },
                                { makeHat (rate, { .decaySeconds = 0.04263,
                                                   .length = 0.25,
                                                   .noise = 0.2135,
                                                   .centreHz = 11980.0,
                                                   .lowCut = 9379.0,
                                                   .pitch = 0.973,
                                                   .seed = 44,
                                                   .lowCutQ = 0.5 }),
                                  0.8622f } });
          } },
        { "Dark Synthwave Floor Tom", words::darkSynthwaveFloorTom, [] { return darkTom (0.2); } },
        { "Dark Synthwave Pedal Hat", words::darkSynthwavePedalHat,
          []
          {
              // The closed hat coming in over 3 ms and shut sooner, as a pedal closes it.
              return layered ({ { makeHat (rate, { .decaySeconds = 0.025,
                                                   .length = 0.2,
                                                   .noise = 0.2135,
                                                   .centreHz = 9394.0,
                                                   .lowCut = 3104.0,
                                                   .pitch = 0.973,
                                                   .seed = 47,
                                                   .lowCutQ = 0.5,
                                                   .holdSeconds = 0.04,
                                                   .fadeSeconds = 0.06,
                                                   .attackSeconds = 0.003 }),
                                  1.0f },
                                { makeHat (rate, { .decaySeconds = 0.04263,
                                                   .length = 0.2,
                                                   .noise = 0.2135,
                                                   .centreHz = 11980.0,
                                                   .lowCut = 9379.0,
                                                   .pitch = 0.973,
                                                   .seed = 48,
                                                   .lowCutQ = 0.5,
                                                   .attackSeconds = 0.003 }),
                                  0.43f } });
          } },
        { "Dark Synthwave Mid Tom", words::darkSynthwaveMidTom, [] { return darkTom (0.4); } },
        { "Dark Synthwave Open Hat", words::darkSynthwaveOpenHat,
          []
          {
              // The 808's metal a little low, with noise, full band above a gentle low cut near 5.7 kHz, held almost flat
              // for 270 ms and then cut in 50, as a sampled hat stops; a brighter tick over its start.
              return layered ({ { makeHat (rate, { .decaySeconds = 0.5839,
                                                   .length = 0.45,
                                                   .noise = 0.1967,
                                                   .centreHz = 7970.0,
                                                   .lowCut = 5661.0,
                                                   .pitch = 0.8042,
                                                   .seed = 41,
                                                   .lowCutQ = 0.5,
                                                   .holdSeconds = 0.2716,
                                                   .fadeSeconds = 0.05102 }),
                                  1.0f },
                                { makeHat (rate, { .decaySeconds = 0.04605,
                                                   .length = 0.45,
                                                   .noise = 0.1967,
                                                   .centreHz = 13180.0,
                                                   .lowCut = 9709.0,
                                                   .pitch = 0.8042,
                                                   .seed = 42,
                                                   .lowCutQ = 0.5 }),
                                  1.437f } });
          } },
        { "Dark Synthwave Mid Tom 2", words::darkSynthwaveMidTom2, [] { return darkTom (0.6); } },
        { "Dark Synthwave High Tom", words::darkSynthwaveHighTom, [] { return darkTom (0.8); } },
        { "Dark Synthwave Crash", words::darkSynthwaveCrash,
          []
          {
              // The metal a third up and noise, from 1.5 kHz up, ringing for a second and a half, brighter as it is struck.
              return layered ({ { makeHat (rate, { .decaySeconds = 0.254,
                                                   .length = 1.6,
                                                   .noise = 0.2641,
                                                   .centreHz = 8419.0,
                                                   .lowCut = 1488.0,
                                                   .pitch = 1.262,
                                                   .seed = 45,
                                                   .lowCutQ = 0.6824 }),
                                  1.0f },
                                { makeHat (rate, { .decaySeconds = 0.03298,
                                                   .length = 1.6,
                                                   .noise = 0.2641,
                                                   .centreHz = 10490.0,
                                                   .lowCut = 8036.0,
                                                   .pitch = 1.262,
                                                   .seed = 46,
                                                   .lowCutQ = 0.5 }),
                                  0.5897f } });
          } },
        { "Dark Synthwave High Tom 2", words::darkSynthwaveHighTom2, [] { return darkTom (1.0); } },
        { "Dark Synthwave Ride", words::darkSynthwaveRide,
          []
          {
              // The metal a third up with little noise, ringing two seconds, and a ping as it is struck (made in the kit's
              // character: no measured ride).
              return layered ({ { makeHat (rate, { .decaySeconds = 0.6,
                                                   .length = 2.0,
                                                   .noise = 0.15,
                                                   .centreHz = 6000.0,
                                                   .lowCut = 3000.0,
                                                   .pitch = 1.25,
                                                   .seed = 49,
                                                   .lowCutQ = 0.5 }),
                                  1.0f },
                                { makeHat (rate, { .decaySeconds = 0.03,
                                                   .length = 2.0,
                                                   .noise = 0.15,
                                                   .centreHz = 9000.0,
                                                   .lowCut = 6000.0,
                                                   .pitch = 1.25,
                                                   .seed = 50,
                                                   .lowCutQ = 0.5 }),
                                  0.4f } });
          } },
    };

    constexpr auto numDrums = std::size (entries);

    constexpr auto names = []
    {
        std::array<std::string_view, numDrums> made {};

        for (size_t i = 0; i < numDrums; ++i)
            made[i] = entries[i].name;

        return made;
    }();

    constexpr auto ids = []
    {
        std::array<std::string_view, numDrums> made {};

        for (size_t i = 0; i < numDrums; ++i)
            made[i] = entries[i].id;

        return made;
    }();

    namespace kits = words::kits;
    constexpr std::string_view kitNames[] = { kits::defaultKit, kits::acoustic,  kits::kit808,       kits::house,
                                              kits::loFi,       kits::kit909,    kits::trap,         kits::rhythmBox,
                                              kits::percussion, kits::synthwave, kits::darkSynthwave };
    static_assert (std::size (kitNames) * 16 == numDrums, "a name for each kit of sixteen");

    // A kit's sound fades out over its last part, so that it stops without a click however loud it still is.
    void fadeOut (Audio& sound)
    {
        const auto length = sound.getNumSamples();
        const auto fade = std::max (1, (int) (fadeShare * length));

        for (int i = 0; i < fade; ++i)
        {
            const auto gain = (float) (0.5 * (1.0 + std::cos (juce::MathConstants<double>::pi * (i + 1) / fade)));

            for (int channel = 0; channel < sound.getNumChannels(); ++channel)
                sound.setSample (channel, length - fade + i, sound.getSample (channel, length - fade + i) * gain);
        }
    }

    // The loudest 10 ms of a hit, as its RMS.
    double getLoudness (const Audio& hit)
    {
        std::vector<double> power ((size_t) hit.getNumSamples() + 1, 0.0); // of all up to each sample

        for (int i = 0; i < hit.getNumSamples(); ++i)
        {
            auto here = 0.0;

            for (int channel = 0; channel < hit.getNumChannels(); ++channel)
                here += juce::square ((double) hit.getSample (channel, i)) / hit.getNumChannels();

            power[(size_t) i + 1] = power[(size_t) i] + here;
        }

        const auto window = std::min (power.size() - 1, (size_t) (0.01 * rate));
        auto loudest = 0.0;

        for (size_t end = window; end < power.size(); ++end)
            loudest = std::max (loudest, power[end] - power[end - window]);

        return std::sqrt (loudest / (double) std::max<size_t> (1, window));
    }

    std::shared_ptr<const DrumSampler::Sound> make (size_t index)
    {
        auto sound = std::make_shared<DrumSampler::Sound>();
        sound->sampleRate = rate;
        const auto& entry = entries[index];

        // One measured dies away as the drum did; one synthesized ends in a fade.
        if (entry.makeHits != nullptr)
        {
            sound->softer = entry.makeHits();
            sound->audio = std::move (sound->softer.back());
            sound->softer.pop_back();
        }
        else
        {
            sound->audio = entry.make();
            fadeOut (sound->audio);
        }

        if (const auto peak = getPeak (sound->audio); peak > 0.0f)
            sound->audio.applyGain (dsp::decibelsToGain (entry.peak) / peak);

        // The softer hits as loud as the hard one: how much quieter a softer one plays is the pad's Velocity to say.
        const auto loudness = getLoudness (sound->audio);

        for (auto& softer : sound->softer)
            if (const auto own = getLoudness (softer); own > 0.0)
                softer.applyGain ((float) (loudness / own));

        return sound;
    }
} // namespace

std::span<const std::string_view> getFactoryDrumNames()
{
    return names;
}

std::span<const std::string_view> getFactoryDrumIDs()
{
    return ids;
}

std::span<const std::string_view> getFactoryKitNames()
{
    return kitNames;
}

int findFactoryDrum (std::string_view id)
{
    const auto found = std::find (ids.begin(), ids.end(), id);
    return found != ids.end() ? (int) (found - ids.begin()) : -1;
}

int getFactoryKitOf (int sound)
{
    const auto kit = sound / DrumSampler::kitPads;
    return sound >= 0 && sound < (int) numDrums && kit < (int) std::size (kitNames) ? kit : -1;
}

int getFirstSoundOfKit (int kit)
{
    const auto first = kit * DrumSampler::kitPads;
    return kit >= 0 && kit < (int) std::size (kitNames) && first < (int) numDrums ? first : -1;
}

std::string_view getFactoryKitWords (int kit)
{
    const auto first = getFirstSoundOfKit (kit);

    if (first < 0)
        return {};

    // The leading words all sixteen share: the first's name, less its last word until each of the others starts with it.
    const auto startsWithWords = [] (std::string_view name, std::string_view shared)
    { return name.starts_with (shared) && (name.size() == shared.size() || name[shared.size()] == ' '); };
    auto shared = names[(size_t) first];

    for (int each = 1; each < DrumSampler::kitPads; ++each)
        while (! shared.empty() && ! startsWithWords (names[(size_t) (first + each)], shared))
            shared = shared.substr (0, shared.find_last_of (' ') != std::string_view::npos ? shared.find_last_of (' ') : 0);

    return shared;
}

std::string_view getNameWithinKit (std::string_view name, std::string_view kitWords)
{
    if (kitWords.empty() || name.size() <= kitWords.size() + 1 || ! name.starts_with (kitWords) || name[kitWords.size()] != ' ')
        return name;

    return name.substr (kitWords.size() + 1);
}

namespace
{
    // Each one made once, while something holds it; the default kit's for good, as every new sampler plays it.
    struct Made
    {
        std::mutex lock;
        std::array<std::weak_ptr<const DrumSampler::Sound>, numDrums> sounds;
        std::array<std::shared_ptr<const DrumSampler::Sound>, DrumSampler::kitPads> defaultKit;

        std::shared_ptr<const DrumSampler::Sound> find (size_t index)
        {
            const std::scoped_lock scope (lock);
            return sounds[index].lock();
        }

        // The one just made, or one that another thread made meanwhile.
        std::shared_ptr<const DrumSampler::Sound> keep (size_t index, std::shared_ptr<const DrumSampler::Sound> sound)
        {
            const std::scoped_lock scope (lock);

            if (auto held = sounds[index].lock())
                return held;

            sounds[index] = sound;

            if (index < defaultKit.size())
                defaultKit[index] = sound;

            return sound;
        }
    };

    Made& getMade()
    {
        static Made made;
        return made;
    }
} // namespace

std::shared_ptr<const DrumSampler::Sound> getFactoryDrum (int index)
{
    const auto at = juce::isPositiveAndBelow (index, (int) numDrums) ? (size_t) index : 0;
    auto sound = getMade().find (at);
    return sound != nullptr ? sound : getMade().keep (at, make (at));
}

std::vector<std::shared_ptr<const DrumSampler::Sound>> getFactoryDrums (std::span<const int> indices)
{
    std::vector<std::shared_ptr<const DrumSampler::Sound>> sounds (indices.size());
    std::atomic<size_t> next { 0 };

    const auto work = [&]
    {
        for (auto i = next.fetch_add (1); i < indices.size(); i = next.fetch_add (1))
            sounds[i] = getFactoryDrum (indices[i]);
    };

    // On a few threads where there are some to make. A helper that couldn't start leaves its share to the others.
    const auto unmade =
        std::count_if (indices.begin(), indices.end(), [] (int index)
                       { return ! juce::isPositiveAndBelow (index, (int) numDrums) || getMade().find ((size_t) index) == nullptr; });
    std::vector<std::future<void>> helpers;

    for (auto i = std::min<std::ptrdiff_t> (unmade, std::min (8u, std::thread::hardware_concurrency())); i > 1; --i)
    {
        try
        {
            helpers.push_back (std::async (std::launch::async, work));
        }
        catch (const std::system_error&)
        {
            break;
        }
    }

    work();

    for (auto& helper : helpers)
        helper.get();

    return sounds;
}
} // namespace phazite::devices
