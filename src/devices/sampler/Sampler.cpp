// SPDX-License-Identifier: AGPL-3.0-or-later
#include "Sampler.h"
#include "FactorySamples.h"
#include "devices/core/Clock.h"
#include "devices/core/ParameterTable.h"
#include "devices/core/Values.h"
#include "devices/dsp/Math.h"
#include "devices/dsp/NoteValues.h"

#include <PhaziteText/devices-sampler.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <iterator>
#include <tuple>

namespace phazite::devices
{
namespace
{
    namespace words = ::phazite::text::devices::sampler;

    constexpr std::string_view modes[] = { words::modes::classic, words::modes::oneShot, words::modes::slice, words::modes::instrument };
    constexpr std::string_view modeIDs[] = { "Classic", "One-Shot", "Slice", "Instrument" }; // the names saved in projects
    constexpr std::string_view sliceMethods[] = { words::sliceMethods::transients, words::sliceMethods::beats, words::sliceMethods::equal,
                                                  words::sliceMethods::manual };
    constexpr std::string_view sliceMethodIDs[] = { "Transients", "Beats", "Equal", "Manual" }; // the names saved in projects
    constexpr std::string_view playbacks[] = { words::playbacks::trigger, words::playbacks::gate };
    constexpr std::string_view playbackIDs[] = { "Trigger", "Gate" }; // the names saved in projects
    constexpr std::string_view lfoShapes[] = { words::lfoShapes::sine,    words::lfoShapes::triangle, words::lfoShapes::sawUp,
                                               words::lfoShapes::sawDown, words::lfoShapes::square,   words::lfoShapes::random };
    constexpr std::string_view lfoShapeIDs[] = {
        "Sine", "Triangle", "Saw Up", "Saw Down", "Square", "Random"
    }; // the names saved in projects
    constexpr std::string_view lfoTargets[] = { words::lfoTargets::pitch, words::lfoTargets::cutoff, words::lfoTargets::level };
    constexpr std::string_view lfoTargetIDs[] = { "Pitch", "Cutoff", "Level" }; // the names saved in projects
    constexpr std::string_view voiceModes[] = { words::voiceModes::poly, words::voiceModes::mono };
    constexpr std::string_view voiceModeIDs[] = { "Poly", "Mono" }; // the names saved in projects

    // The note the default sound (an 808, FactorySamples.h) plays at its own pitch: C2.
    constexpr float defaultRoot = 36.0f;

    // A time, from minimum to most, with midpoint halfway along its knob.
    constexpr ParameterInfo makeTime (std::string_view id, std::string_view name, float minimum, float defaultValue, float most = 10000.0f,
                                      float midpoint = 300.0f)
    {
        return { .id = id,
                 .name = name,
                 .minimum = minimum,
                 .maximum = most,
                 .defaultValue = defaultValue,
                 .unit = Unit::milliseconds,
                 .midpoint = midpoint };
    }

    constexpr ParameterInfo makeChoice (std::string_view id, std::string_view name, std::span<const std::string_view> choices,
                                        std::span<const std::string_view> choiceIDs, float defaultValue)
    {
        return { .id = id,
                 .name = name,
                 .minimum = 0.0f,
                 .maximum = (float) choices.size() - 1.0f,
                 .defaultValue = defaultValue,
                 .unit = Unit::choice,
                 .choices = choices,
                 .choiceIDs = choiceIDs };
    }

    constexpr ParameterInfo makePercent (std::string_view id, std::string_view name, float defaultValue, float maximum = 1.0f)
    {
        return { .id = id, .name = name, .maximum = maximum, .defaultValue = defaultValue, .unit = Unit::percent };
    }

    constexpr ParameterInfo makeToggle (std::string_view id, std::string_view name, float defaultValue)
    {
        return { .id = id, .name = name, .maximum = 1.0f, .defaultValue = defaultValue, .unit = Unit::toggle };
    }

    // How an envelope's stage bends (dsp::Adsr::setCurves()): from -100 % (fast at first) through 0 (straight) to 100 % (slow at
    // first), an analog envelope's curve at first.
    constexpr ParameterInfo makeCurve (std::string_view id, std::string_view name, float defaultValue)
    {
        return { .id = id, .name = name, .minimum = -1.0f, .maximum = 1.0f, .defaultValue = defaultValue, .unit = Unit::percent };
    }

    // Each at its place in Sampler::Parameter. The IDs are saved in projects. The filter's envelope takes the
    // synths' values (the Synth's Envelope 2, the FM synth's filter envelope) and the LFO the FM synth's, so each is heard at
    // once as it is switched on.
    constexpr auto parameters = makeParameterTable<Sampler::numParameters> ({
        { Sampler::mode, makeChoice ("mode", words::parameters::mode, modes, modeIDs, 0.0f) },
        { Sampler::root,
          { .id = "root",
            .name = words::parameters::root,
            .minimum = 0.0f,
            .maximum = 127.0f,
            .defaultValue = defaultRoot,
            .unit = Unit::note,
            .step = 1.0f } },
        { Sampler::transpose,
          { .id = "transpose",
            .name = words::parameters::transpose,
            .minimum = -48.0f,
            .maximum = 48.0f,
            .defaultValue = 0.0f,
            .unit = Unit::semitones,
            .step = 1.0f } },
        { Sampler::fine,
          { .id = "fine",
            .name = words::parameters::fine,
            .minimum = -50.0f,
            .maximum = 50.0f,
            .defaultValue = 0.0f,
            .unit = Unit::cents } },
        { Sampler::start, makePercent ("start", words::parameters::start, 0.0f) },
        { Sampler::startRandom,
          makePercent ("startRandom", words::parameters::startRandom, 0.0f) }, // every note from the start marker, until turned up
        { Sampler::end, makePercent ("end", words::parameters::end, 1.0f) },
        { Sampler::reverse, makeToggle ("reverse", words::parameters::reverse, 0.0f) },
        { Sampler::loopOn, makeToggle ("loopOn", words::parameters::loopOn, 0.0f) },
        { Sampler::loopStart, makePercent ("loopStart", words::parameters::loopStart,
                                           2.0f / 3.0f) }, // the last third, a held note's sustain, until a file says
        { Sampler::loopEnd, makePercent ("loopEnd", words::parameters::loopEnd, 1.0f) },
        { Sampler::loopCrossfade, makePercent ("loopCrossfade", words::parameters::loopCrossfade, 0.1f, 0.5f) },
        { Sampler::playback, makeChoice ("playback", words::parameters::playback, playbacks, playbackIDs, 0.0f) },
        { Sampler::fadeIn, makeTime ("fadeIn", words::parameters::fadeIn, 0.0f, 0.0f, 1000.0f, 50.0f) },
        { Sampler::fadeOut, makeTime ("fadeOut", words::parameters::fadeOut, 0.0f, 10.0f, 1000.0f, 50.0f) },
        { Sampler::sliceBy, makeChoice ("sliceBy", words::parameters::sliceBy, sliceMethods, sliceMethodIDs, 0.0f) },
        { Sampler::sensitivity, makePercent ("sensitivity", words::parameters::sensitivity, 0.5f) },
        { Sampler::sliceDivision, asScale (makeChoice ("sliceDivision", words::parameters::sliceDivision, dsp::noteValueNames,
                                                       dsp::noteValueIDs, 2.0f)) }, // a sixteenth note
        { Sampler::sliceCount,
          { .id = "sliceCount",
            .name = words::parameters::sliceCount,
            .minimum = 2.0f,
            .maximum = (float) Sampler::maxSlices,
            .defaultValue = 8.0f,
            .unit = Unit::none,
            .midpoint = 16.0f,
            .step = 1.0f } },
        { Sampler::playThrough, makeToggle ("playThrough", words::parameters::playThrough, 0.0f) },
        { Sampler::choke, makeToggle ("choke", words::parameters::choke, 1.0f) },
        { Sampler::attack, makeTime ("attack", words::parameters::attack, 0.5f, 1.0f) }, // never instant, so that a note doesn't click
        { Sampler::decay, makeTime ("decay", words::parameters::decay, 0.0f, 300.0f) },
        { Sampler::sustain,
          makePercent ("sustain", words::parameters::sustain, 1.0f) }, // the sound as it is, for as long as the note is held
        { Sampler::release, makeTime ("release", words::parameters::release, 0.5f, 50.0f) },
        { Sampler::attackCurve, makeCurve ("attackCurve", words::parameters::attackCurve, dsp::Adsr::analogAttackCurve) },
        { Sampler::decayCurve, makeCurve ("decayCurve", words::parameters::decayCurve, dsp::Adsr::analogSettleCurve) },
        { Sampler::releaseCurve, makeCurve ("releaseCurve", words::parameters::releaseCurve, dsp::Adsr::analogSettleCurve) },
        { Sampler::keyTime, makePercent ("keyTime", words::parameters::keyTime, 0.0f) },   // the times as set on every key, until turned up
        { Sampler::filterOn, makeToggle ("filterOn", words::parameters::filterOn, 0.0f) }, // the sound as it is, until switched on
        { Sampler::filterType, makeChoice ("filterType", words::parameters::filterType, dsp::filterModeNames, dsp::filterModeIDs, 0.0f) },
        { Sampler::cutoff,
          { .id = "cutoff",
            .name = words::parameters::cutoff,
            .minimum = 20.0f,
            .maximum = 20000.0f,
            .defaultValue = 3000.0f,
            .unit = Unit::hertz,
            .scale = Scale::logarithmic } },
        { Sampler::resonance, makePercent ("resonance", words::parameters::resonance, 0.15f) },
        { Sampler::filterSlope,
          asScale (makeChoice ("filterSlope", words::parameters::filterSlope, dsp::filterSlopeNames, dsp::filterSlopeIDs, 0.0f)) },
        { Sampler::keyTracking, makePercent ("keyTracking", words::parameters::keyTracking, 0.5f) },
        { Sampler::filterVelocity, makePercent ("filterVelocity", words::parameters::filterVelocity, 0.0f) },
        { Sampler::filterEnvelope,
          { .id = "filterEnvelope",
            .name = words::parameters::filterEnvelope,
            .minimum = -48.0f,
            .maximum = 48.0f,
            .defaultValue = 24.0f,
            .unit = Unit::semitones } },
        { Sampler::filterEnvelopeOn, makeToggle ("filterEnvelopeOn", words::parameters::filterEnvelopeOn, 0.0f) },
        { Sampler::filterAttack, makeTime ("filterAttack", words::parameters::filterAttack, 0.0f, 1.0f) },
        { Sampler::filterDecay, makeTime ("filterDecay", words::parameters::filterDecay, 0.0f, 400.0f) },
        { Sampler::filterSustain, makePercent ("filterSustain", words::parameters::filterSustain, 0.2f) },
        { Sampler::filterRelease, makeTime ("filterRelease", words::parameters::filterRelease, 0.0f, 300.0f) },
        { Sampler::filterAttackCurve, makeCurve ("filterAttackCurve", words::parameters::filterAttackCurve, dsp::Adsr::analogAttackCurve) },
        { Sampler::filterDecayCurve, makeCurve ("filterDecayCurve", words::parameters::filterDecayCurve, dsp::Adsr::analogSettleCurve) },
        { Sampler::filterReleaseCurve,
          makeCurve ("filterReleaseCurve", words::parameters::filterReleaseCurve, dsp::Adsr::analogSettleCurve) },
        { Sampler::lfoOn, makeToggle ("lfoOn", words::parameters::lfoOn, 0.0f) },
        { Sampler::lfoShape, makeChoice ("lfoShape", words::parameters::lfoShape, lfoShapes, lfoShapeIDs, 0.0f) },
        { Sampler::lfoTarget, makeChoice ("lfoTarget", words::parameters::lfoTarget, lfoTargets, lfoTargetIDs, 0.0f) },
        { Sampler::lfoRate,
          { .id = "lfoRate",
            .name = words::parameters::lfoRate,
            .minimum = 0.05f,
            .maximum = 20.0f,
            .defaultValue = 5.0f,
            .unit = Unit::hertz,
            .scale = Scale::logarithmic } },
        { Sampler::lfoDepth, makePercent ("lfoDepth", words::parameters::lfoDepth, 0.25f) }, // heard at once, as the LFO is switched on
        { Sampler::voiceMode, makeChoice ("voiceMode", words::parameters::voiceMode, voiceModes, voiceModeIDs, 0.0f) },
        { Sampler::glide,
          { .id = "glide",
            .name = words::parameters::glide,
            .minimum = 0.0f,
            .maximum = 2000.0f,
            .defaultValue = 0.0f,
            .unit = Unit::milliseconds,
            .midpoint = 200.0f } },
        { Sampler::bendRange,
          { .id = "bendRange",
            .name = words::parameters::bendRange,
            .minimum = 0.0f,
            .maximum = 24.0f,
            .defaultValue = 2.0f,
            .unit = Unit::semitones } },
        { Sampler::velocity, makePercent ("velocity", words::parameters::velocity, 0.6f) },
        { Sampler::level,
          { .id = "level",
            .name = words::parameters::level,
            .minimum = -36.0f,
            .maximum = 6.0f,
            .defaultValue = -6.0f,
            .unit = Unit::decibels } },
    });

    constexpr int sustainPedal = 64; // the MIDI controller
    constexpr double lowestCutoff = 20.0;
    constexpr std::uint32_t chanceSeed = 0x5eed1e5u;
    constexpr float instrumentKeyCentre = 60.0f; // where Key Tracking leaves the cutoff as set, in Instrument mode: middle C
    constexpr int mostStartedAtOnce = Sampler::maxInstrumentVoices;      // regions one key's going down or coming up starts
    constexpr float silentDecibels = -120.0f;                            // a region's volume this low or lower is silence
    constexpr float shortestTimeScale = 0.125f, longestTimeScale = 8.0f; // what Key Time makes of the times, as the FM synth's
    constexpr std::uint32_t startSeed = 0x57a127u;
    constexpr int mostCandidates = 4 * Sampler::maxSlices; // slices found, before those put by hand join them

    // What the markers mark out, in a sound's samples: from the start to the end (the other way round when they cross), at
    // least samplesApart long where the sound is.
    std::pair<int, int> getRegion (int frames, float startValue, float endValue) noexcept
    {
        auto from = (int) std::lround (std::clamp (std::min (startValue, endValue), 0.0f, 1.0f) * (float) frames);
        auto to = (int) std::lround (std::clamp (std::max (startValue, endValue), 0.0f, 1.0f) * (float) frames);
        from = std::clamp (from, 0, std::max (0, frames - 1));
        to = std::clamp (std::max (to, from + Sampler::samplesApart), from + 1, frames);
        return { from, std::max (to, from + 1) };
    }

    // A pan's gains, left and right, as the mixer's: constant power, the middle at its level.
    std::pair<float, float> getPanGains (float pan) noexcept
    {
        const auto angle = ((double) std::clamp (pan, -1.0f, 1.0f) + 1.0) * juce::MathConstants<double>::pi / 4.0;
        return { (float) (juce::MathConstants<double>::sqrt2 * std::cos (angle)),
                 (float) (juce::MathConstants<double>::sqrt2 * std::sin (angle)) };
    }

    // How a velocity's amount turns a note down: not at all at 0, along the square of the velocity at 1.
    float getVelocityGain (float amount, float velocity) noexcept
    {
        return 1.0f - amount + amount * velocity * velocity;
    }

    // Whether a region plays for a key's going down (or its release): its velocities, its round robin's place, its chance
    // and the pedal.
    bool plays (const Sampler::Instrument::Region& region, int velocity, std::uint32_t place, float chance, bool pedalDown) noexcept
    {
        using Pedal = Sampler::Instrument::Pedal;

        if (velocity < region.lowVelocity || velocity > region.highVelocity)
            return false;

        if (region.sequenceLength > 1 && (int) (place % (std::uint32_t) region.sequenceLength) + 1 != region.sequencePosition)
            return false;

        if (chance < region.lowChance || (chance >= region.highChance && region.highChance < 1.0f))
            return false;

        return region.pedal == Pedal::any || (region.pedal == Pedal::down) == pedalDown;
    }

    // What a voice reads round its loop's seam reaches no further than its source keeps at hand.
    static_assert (dsp::PolyphaseReader::mostTaps / 2 <= SampleSource::loopReach);
} // namespace

const std::shared_ptr<const Sampler::Instrument> Sampler::noInstrument = Sampler::Instrument::make ({}, {});

const DeviceInfo Sampler::info { .typeID = typeID,
                                 .presetFolder = "Sampler",
                                 .name = words::name,
                                 .kind = DeviceKind::instrument,
                                 .family = DeviceFamily::instrument,
                                 .parameters = parameters };

Sampler::Slices Sampler::getSlices (const Sound& sound, const ManualSlices* manual, std::span<const float> values, double tempo,
                                    double barLength) noexcept
{
    Slices slices;
    const auto frames = sound.audio.getNumSamples();

    if (frames <= 0)
        return slices;

    const auto region = getRegion (frames, values[start], values[end]);
    const auto from = region.first, to = region.second;

    // The slices it finds, in order, less those taken away by hand.
    std::array<int, mostCandidates> found {};
    auto numFound = 0;

    const auto takenAway = [manual, frames] (int at)
    {
        if (manual != nullptr)
            for (const auto position : manual->removed)
                if (std::abs ((int) std::lround (position * (float) frames) - at) < samplesApart)
                    return true;

        return false;
    };

    const auto find = [&] (int at)
    {
        if (numFound < mostCandidates && at > from && at < to && ! takenAway (at))
            found[(size_t) numFound++] = at;
    };

    switch (choice<SliceBy> (values, sliceBy, (int) std::size (sliceMethods)))
    {
        case SliceBy::transients:
            for (const auto& onset : sound.onsets)
                if (onset.slicesFrom <= values[sensitivity])
                    find (onset.sample);

            break;

        case SliceBy::beats:
        {
            // At the sound's own tempo, where it says how many beats it lasts; else at the song's.
            const auto perBeat = sound.beats > 0.0 ? (double) frames / sound.beats : sound.sampleRate * 60.0 / std::max (1.0, tempo);
            const auto length = dsp::getNoteLength (values[sliceDivision]).inBeats (barLength) * perBeat;

            if (length >= samplesApart)
                for (auto at = (double) from + length; at < (double) to && numFound < mostCandidates; at += length)
                    find ((int) std::lround (at));

            break;
        }

        case SliceBy::equal:
        {
            const auto parts = std::clamp ((int) std::lround (values[sliceCount]), 1, maxSlices);

            for (int part = 1; part < parts; ++part)
                find (from + (int) ((juce::int64) (to - from) * part / parts));

            break;
        }

        case SliceBy::manual:
            break;
    }

    // With those put in by hand, in order: the first at the start, each at least samplesApart after the one before and
    // before the end.
    auto count = 0;

    const auto add = [&slices, &count, to] (int at, bool byHand)
    {
        if (count >= maxSlices || at > to - samplesApart)
            return;

        if (count > 0 && at < slices.bounds[(size_t) count - 1] + samplesApart)
        {
            slices.byHand[(size_t) count - 1] = slices.byHand[(size_t) count - 1] || byHand;
            return;
        }

        slices.bounds[(size_t) count] = at;
        slices.byHand[(size_t) count] = byHand;
        ++count;
    };

    add (from, false);
    auto next = 0;
    const auto numAdded = manual != nullptr ? manual->added.size() : 0;
    size_t nextAdded = 0;

    while (next < numFound || nextAdded < numAdded)
    {
        const auto added =
            nextAdded < numAdded ? (int) std::lround (std::clamp (manual->added[nextAdded], 0.0f, 1.0f) * (float) frames) : to;

        if (next < numFound && found[(size_t) next] <= added)
        {
            add (found[(size_t) next++], false);
            continue;
        }

        ++nextAdded;

        if (added > from)
            add (added, true);
    }

    slices.count = count;
    slices.bounds[(size_t) count] = to;
    return slices;
}

Sampler::Sampler()
    : playingSound (getFactorySample (0))
{
    currentSound = playingSound.get(); // no audio thread yet
}

Sampler::~Sampler()
{
    // A sampler that goes while its notes play (its track removed, every device made anew) ends their reading: a recording
    // read from disk would read ahead of them for as long as it lives otherwise (SampleSource.h). No block plays it any more,
    // and what they read (its instruments) goes after this.
    for (auto& voice : voices)
        endReading (voice);
}

void Sampler::setSound (std::shared_ptr<const Sound> newSound)
{
    releaseUnused();

    if (newSound == nullptr)
        newSound = getFactorySample (0);

    if (newSound == playingSound)
        return;

    // The one given before, if the audio thread never took it, goes at once: so that however many are given while the
    // sampler plays nothing (a muted track's), at most the one it took last and the newest wait. If it took it, its voices fade
    // out from the next block on, and a block under way may have begun new ones on it: the second clear block from now has
    // none (clearBlocks).
    if (pendingSound.exchange (newSound.get()) == nullptr)
        retired.retire (std::move (playingSound), clearBlocks.load(), 2);

    playingSound = std::move (newSound);
}

void Sampler::setManualSlices (std::shared_ptr<const ManualSlices> slices)
{
    releaseUnused();

    if (slices == playingSlices)
        return;

    // As a sound is given (setSound()); none as a stand-in, so that what is pending is never nothing.
    if (pendingSlices.exchange (slices != nullptr ? slices.get() : &noSlices) == nullptr)
        retired.retire (std::move (playingSlices), clearBlocks.load(), 2);

    playingSlices = std::move (slices);
}

void Sampler::setInstrument (std::shared_ptr<const Instrument> instrument)
{
    releaseUnused();

    if (instrument == playingInstrument)
        return;

    // The first to a prepared sampler: the memory of the voices it plays past 16, handed over first, so that the block that
    // takes the instrument has it.
    if (instrument != nullptr && prepared && extraRings.empty())
    {
        makeRings();
        pendingRings.store (extraRings.data());
    }

    // As a sound is given (setSound()); none as a stand-in, so that what is pending is never nothing.
    if (pendingInstrument.exchange (instrument != nullptr ? instrument.get() : noInstrument.get()) == nullptr)
        retired.retire (std::move (playingInstrument), clearBlocks.load(), 2);

    playingInstrument = std::move (instrument);
}

void Sampler::makeRings()
{
    // Of just that room: what it held at another rate goes first.
    if (extraRings.capacity() != numExtraRings * ringSize)
    {
        extraRings.clear();
        extraRings.shrink_to_fit();
    }

    extraRings.assign (numExtraRings * ringSize, 0.0f);
}

void Sampler::attachRings (float* rings) noexcept
{
    // Each in its place in the piece, in the voices' order: they sound nothing until a note takes them, which none could.
    size_t next = 0;

    for (size_t slot = 0; slot < voices.size(); ++slot)
    {
        if (hasOwnComb (slot))
            continue;

        for (auto& filter : voices[slot].filters)
            filter.useCombStorage ({ rings + ringSize * next++, ringSize }, longestCombDelay);
    }

    jassert (next == numExtraRings);
    ringsAttached = true;
}

std::size_t Sampler::getFilterMemory() const noexcept
{
    std::size_t bytes = extraRings.capacity() * sizeof (float);

    for (const auto& voice : voices)
        for (const auto& filter : voice.filters)
            bytes += filter.getOwnBytes();

    return bytes;
}

void Sampler::endReading (Voice& voice) noexcept
{
    if (voice.source != nullptr)
        voice.source->endReading();

    voice.source = nullptr;
    voice.region = nullptr;
    voice.instrument = nullptr;
}

void Sampler::audition (int note, float strength)
{
    const auto scope = auditionFifo.write (1);

    if (scope.blockSize1 > 0)
        auditions[(size_t) scope.startIndex1] = { note, std::max (strength, 0.001f), Clock::getMillisecondCounter() };
}

void Sampler::stopAudition (int note)
{
    const auto scope = auditionFifo.write (1);

    if (scope.blockSize1 > 0)
        auditions[(size_t) scope.startIndex1] = { note, 0.0f, Clock::getMillisecondCounter() };
}

bool Sampler::isWaitingToPlay() const noexcept
{
    return auditionFifo.getNumReady() > 0;
}

void Sampler::prepare (double newSampleRate, int)
{
    sampleRate = newSampleRate;
    longestCombDelay = dsp::getLongestCombDelay (lowestCutoff, sampleRate);
    ringSize = (size_t) dsp::MultimodeFilter::getCombStorageSize (longestCombDelay);

    // The first 16 voices' and places' combs of their own; the others' in the instrument's memory, at this rate, while one is
    // held, and none otherwise (nothing plays meanwhile).
    for (size_t slot = 0; slot < voices.size(); ++slot)
    {
        auto& voice = voices[slot];
        voice.amp.prepare (sampleRate);
        voice.filterEnvelope.prepare (sampleRate);

        for (auto& filter : voice.filters)
            filter.prepare (hasOwnComb (slot) ? longestCombDelay : 0);
    }

    pendingRings.store (nullptr);
    ringsAttached = false;

    if (playingInstrument != nullptr)
    {
        makeRings();
        attachRings (extraRings.data());
    }
    else
    {
        extraRings.clear();
        extraRings.shrink_to_fit();
    }

    prepared = true;
    lfo.prepare (sampleRate);
    reset();
}

void Sampler::reset()
{
    for (auto& voice : voices)
    {
        voice.amp.reset();
        voice.filterEnvelope.reset();
        voice.note = -1;
        voice.held = voice.sustained = voice.oneShot = voice.fades = false;
        voice.sound = nullptr;
        endReading (voice);
        voice.slice = -1;
        voice.filterEnvelopeLevel = 0.0f;
        voice.fade = 1.0f;
        voice.fadeStep = 0.0f;

        for (auto& filter : voice.filters)
            filter.reset();

        voice.filterIsSet = false;
    }

    lfo.reset();
    grid.reset();
    stepLfo.fill (0.0f);
    playingTail.store (0.0f, std::memory_order_relaxed);
    startPlaces.setSeed (startSeed);
    heldKeys.clear();
    voices.restartCount();
    lastNote = -1.0f;
    bend = 0.0f;
    pedalDown = false;
    shownMode = -1;

    keyDown.fill (false);
    releaseWaits.fill (false);
    pedalAtKeyUp.fill (false);
    keyVelocity.fill (0.0f);
    keyChance.fill (0.0f);
    keyVelocityNumber.fill (1);
    keyDownAt.fill (0);
    keyPlace.fill (0);
    sequenceCounts.fill (0);
    chances.setSeed (chanceSeed);
    samplesPlayed = 0;
}

double Sampler::getTailSeconds() const
{
    // As its values say; or, while it plays a sound to its end that lasts longer (a one-shot transposed down plays longer,
    // and its silences with it: its runner would let it sleep in one, and lose what comes after), as long as that lasts.
    return (double) std::max (tailSeconds.load (std::memory_order_relaxed), playingTail.load (std::memory_order_relaxed));
}

void Sampler::releaseVoice (Voice& voice)
{
    voice.held = voice.sustained = false;

    // A region's loop while held goes round no more: it plays on past the loop's end.
    if (voice.loopsWhileHeld)
        voice.loops = false;

    if (voice.oneShot)
        return; // it plays to its end

    voice.amp.noteOff();
    voice.filterEnvelope.noteOff();
}

void Sampler::letGoOf (int note)
{
    // A key played again while its key or the pedal still holds its voice lets the voice go as its key coming up would (a
    // one-shot plays on to its end): it rings out while the new note takes a voice of its own, and the key's first note-off
    // lets go of that, so that a key never holds two voices (Synth::letGoOf()).
    for (size_t i = 0; i < voicesInUse; ++i)
        if (auto& voice = voices[i]; voice.note == note && (voice.held || voice.sustained))
            releaseVoice (voice);
}

void Sampler::stealVoice (Voice& voice)
{
    // What it played fades out from a copy of it, over a few milliseconds, in one of the places the mode uses, while it
    // starts the new note from silence (VoicePool.h). A key played again as it rings out takes a voice too, as the synths'
    // do: its tail rings on untouched, and the new note plays the sound from its start.
    auto& fading = voices.take (voice, (float) (1.0 / (stealFadeSeconds * sampleRate)), mayStart);
    fading.note = -1;
    fading.held = fading.sustained = false;
    voice.amp.reset();
    voice.filterEnvelope.reset();

    // A region's copy reads it on, as the voice's own reading: the voice holds none.
    voice.source = nullptr;
    voice.region = nullptr;
    voice.instrument = nullptr;
}

void Sampler::clearVoice (Voice& voice)
{
    // A voice stopped outside a block's playing (a release of no time, let go of as all notes went off or the mode
    // changed) still holds what it read until the block ends: it ends its reading before it plays anything else.
    if (voice.amp.isActive())
        stealVoice (voice);
    else if (voice.source != nullptr || voice.region != nullptr)
        endReading (voice);
}

void Sampler::placeVoice (Voice& voice, const Sound& playing, int from, int to, std::span<const float> values, bool loops) const noexcept
{
    // Counted the way it plays: reversed, from the end back, so that what it plays always runs from regionStart up.
    const auto frames = playing.audio.getNumSamples();
    voice.sound = &playing;
    voice.reversed = isOn (values, reverse);
    voice.regionStart = voice.reversed ? (double) (frames - to) : (double) from;
    voice.regionEnd = voice.reversed ? (double) (frames - from) : (double) to;
    voice.position = voice.startAt = voice.regionStart;
    voice.fadeIn = (voice.reversed ? to < frames : from > 0) ? declickSamples : 0;
    voice.loops = voice.loopsWhileHeld = false;
    voice.fadeLength = 0.0;
    jassert (voice.region == nullptr && voice.source == nullptr);

    if (! loops)
        return;

    auto loopFrom = std::clamp ((int) std::lround (values[loopStart] * (float) frames), from, to);
    auto loopTo = std::clamp ((int) std::lround (values[loopEnd] * (float) frames), from, to);

    if (loopTo < loopFrom)
        std::swap (loopFrom, loopTo);

    if (loopTo - loopFrom < samplesApart)
        return;

    voice.loops = true;
    voice.loopStartAt = voice.reversed ? (double) (frames - loopTo) : (double) loopFrom;
    voice.loopEndAt = voice.reversed ? (double) (frames - loopFrom) : (double) loopTo;

    // Its seam crossfades with what comes before the loop's start, as long as there is some.
    const auto length = voice.loopEndAt - voice.loopStartAt;
    voice.fadeLength = std::min ({ (double) values[loopCrossfade] * length, 0.5 * length, voice.loopStartAt });
}

void Sampler::moveStart (Voice& voice, std::span<const float> values) noexcept
{
    // Start Random: the note starts as far into what it plays as the next of the places says, at full anywhere in it, and
    // in its loop where that is past the loop's end; with a few samples' fade in, as any start in the middle of the sound.
    const auto amount = values[startRandom];

    if (amount <= 0.0f)
        return;

    auto at = voice.regionStart + (double) (amount * startPlaces.nextUnipolar()) * (voice.regionEnd - voice.regionStart);

    if (voice.loops && at >= voice.loopEndAt)
        at = voice.loopStartAt + std::fmod (at - voice.loopStartAt, voice.loopEndAt - voice.loopStartAt);

    voice.position = voice.startAt = at;
    voice.fadeIn = declickSamples;
}

void Sampler::setEnvelopes (Voice& voice, std::span<const float> values) noexcept
{
    voice.filterEnvelope.setParameters (values[filterAttack] * 0.001f, values[filterDecay] * 0.001f, values[filterSustain],
                                        values[filterRelease] * 0.001f);
    voice.filterEnvelope.setCurves (values[filterAttackCurve], values[filterDecayCurve], values[filterReleaseCurve]);

    // A region's own envelope shapes its voice, its attack straight and its decay and release as an analog envelope's.
    if (voice.region != nullptr)
    {
        const auto& region = *voice.region;
        voice.amp.setParameters (region.attack, region.decay, region.sustain, region.release);
        voice.amp.setDelayAndHold (region.delay, region.hold);
        voice.amp.setCurves (0.0f, dsp::Adsr::analogSettleCurve, dsp::Adsr::analogSettleCurve);
        return;
    }

    voice.amp.setDelayAndHold (0.0f, 0.0f);

    // A voice its fades shape lets go as a gated note does, over the fade out; the amp envelope shapes the others, its
    // times as the note's key makes them (Key Time). The curves are the amp's knobs' for both, set here so that a voice a
    // region played last takes them as its next note starts, in the block that took it.
    if (voice.fades)
    {
        voice.amp.setParameters (0.0f, 0.0f, 1.0f, std::max (0.0005f, values[fadeOut] * 0.001f));
    }
    else
    {
        const auto scale = voice.timeScale * 0.001f;
        voice.amp.setParameters (values[attack] * scale, values[decay] * scale, values[sustain], values[release] * scale);
    }

    voice.amp.setCurves (values[attackCurve], values[decayCurve], values[releaseCurve]);
}

void Sampler::startVoice (Voice& voice, float velocityValue, std::span<const float> values)
{
    for (auto& filter : voice.filters)
        filter.reset();

    const auto sensitivityValue = values[velocity];
    voice.filterIsSet = false;
    voice.filterEnvelopeLevel = 0.0f;
    voice.velocity = velocityValue;
    voice.velocityGain = 1.0f - sensitivityValue + sensitivityValue * velocityValue * velocityValue;
    voice.age = 0;
    voices.stamp (voice);
    voice.stepPending = true;

    // At its full level, whatever fade the voice was in when its last note ended (one cut as playback stopped can end its
    // release first): left fading, the new note would fade out at once.
    voice.fade = 1.0f;
    voice.fadeStep = 0.0f;

    setEnvelopes (voice, values);
    voice.amp.noteOn();
    voice.filterEnvelope.noteOn();
}

void Sampler::startNote (int note, float velocityValue, std::span<const float> values, bool portamento)
{
    const auto playMode = choice<Mode> (values, mode);

    if (playMode == Mode::instrument)
    {
        startRegions (note, velocityValue, values, portamento);
        return;
    }

    const auto* playing = currentSound;

    if (playing == nullptr || playing->audio.getNumSamples() == 0)
        return;

    if (playMode == Mode::slice)
    {
        startSlice (note, velocityValue, values);
        return;
    }

    const auto glidesIn = portamento && lastNote >= 0.0f;
    const auto from = glidesIn || (values[glide] > 0.0f && lastNote >= 0.0f) ? lastNote : (float) note;
    lastNote = (float) note;

    // A portamento note slides in evenly over Glide's time, or a short one while Glide is off.
    const auto seconds = values[glide] > 0.0f ? (double) values[glide] * 0.001 : portamentoSeconds;
    const auto slideFrom = [&] (float pitch)
    { return glidesIn ? std::abs ((float) note - pitch) / (float) std::max (1.0, seconds * sampleRate) : 0.0f; };

    const auto region = getRegion (playing->audio.getNumSamples(), values[start], values[end]);
    const auto loops = playMode == Mode::classic && isOn (values, loopOn);
    const auto oneShot = playMode == Mode::oneShot;

    // Key Time: the amp envelope's times halve with each octave above the root, at full, and double below it, as far as the
    // FM synth's go; a note keeps what it started with.
    const auto keyTimeValue = values[keyTime];
    const auto timeScale = keyTimeValue > 0.0f ? std::clamp (std::exp2 (-keyTimeValue * ((float) note - values[root]) / 12.0f),
                                                             shortestTimeScale, longestTimeScale)
                                               : 1.0f;

    const auto begin = [&] (Voice& voice, float pitchFrom)
    {
        placeVoice (voice, *playing, region.first, region.second, values, loops);
        moveStart (voice, values);
        voice.timeScale = timeScale;
        voice.fades = oneShot;
        voice.oneShot = oneShot && choice<int> (values, playback) == 0;
        voice.slice = -1;
        voice.pitch = pitchFrom;
        startVoice (voice, velocityValue, values);
    };

    if (choice<int> (values, voiceMode) == 1)
    {
        // Mono: the key goes on top of those held; with one held already, the voice glides to it, playing on, as an 808
        // played as a bass line glides.
        heldKeys.press (note);

        auto& voice = voices[0];
        const auto legato = voice.amp.isActive() && voice.held && voice.fadeStep <= 0.0f && ! oneShot && voice.sound == playing;

        if (! legato)
        {
            clearVoice (voice);
            begin (voice, from);
        }

        voice.note = note;
        voice.target = (float) note;
        voice.held = true;
        voice.sustained = false;
        voice.slidePerSample = slideFrom (voice.pitch);
        return;
    }

    letGoOf (note);
    auto& voice = voices.find (maxVoices);
    clearVoice (voice);
    begin (voice, from);
    voice.note = note;
    voice.held = true;
    voice.sustained = false;
    voice.target = (float) note;
    voice.slidePerSample = slideFrom (from);
}

void Sampler::startSlice (int note, float velocityValue, std::span<const float> values)
{
    const auto* playing = currentSound;
    const auto slices = getSlices (*playing, currentSlices, values, songTempo, songBarLength);
    const auto index = note - firstSliceNote;

    if (! juce::isPositiveAndBelow (index, slices.count))
        return;

    // With choke, a slice cuts off the one playing, as a chopped break's slices do, its own too; without, it plays on under
    // the next, as a key played again rings on.
    if (isOn (values, choke))
        for (size_t i = 0; i < (size_t) maxVoices; ++i)
            if (auto& other = voices[i]; other.amp.isActive() && other.slice >= 0)
                stealVoice (other);

    letGoOf (note);
    auto& voice = voices.find (maxVoices);
    clearVoice (voice);

    const auto through = isOn (values, playThrough);
    placeVoice (voice, *playing, slices.bounds[(size_t) index],
                through ? slices.bounds[(size_t) slices.count] : slices.bounds[(size_t) index + 1], values, false);
    voice.fades = true;
    voice.timeScale = 1.0f;
    voice.oneShot = choice<int> (values, playback) == 0;
    voice.slice = index;
    voice.note = note;
    voice.held = true;
    voice.sustained = false;
    voice.pitch = voice.target = (float) note;
    voice.slidePerSample = 0.0f;
    startVoice (voice, velocityValue, values);
}

void Sampler::stopNote (int note, std::span<const float> values)
{
    if (choice<Mode> (values, mode) == Mode::instrument)
    {
        stopRegions (note, values);
        return;
    }

    const auto legatoMode = choice<int> (values, voiceMode) == 1 && choice<Mode> (values, mode) == Mode::classic;

    if (legatoMode)
    {
        heldKeys.release (note);
        auto& voice = voices[0];

        if (voice.note != note || ! voice.held)
            return;

        // Back to the key held before, if one still is.
        if (! heldKeys.isEmpty())
        {
            voice.note = heldKeys.getNewest();
            voice.target = (float) voice.note;
            voice.slidePerSample = 0.0f;
            lastNote = voice.target;
            return;
        }
    }

    // The voice its key holds, one at most (letGoOf()): what rings out of the key already rings on, its release not begun
    // again.
    for (size_t n = 0; n < getNumInUse(); ++n)
    {
        if (auto& voice = getInUse (n); voice.note == note && voice.held)
        {
            if (pedalDown && ! voice.oneShot)
            {
                voice.held = false;
                voice.sustained = true;
            }
            else
            {
                releaseVoice (voice);
            }
        }
    }
}

void Sampler::startRegions (int note, float velocityValue, std::span<const float> values, bool portamento)
{
    if (! juce::isPositiveAndBelow (note, numKeys))
        return;

    const auto key = (size_t) note;
    const auto mono = choice<int> (values, voiceMode) == 1;

    // A glide from the note before, as Classic's notes glide.
    const auto glidesIn = portamento && lastNote >= 0.0f;
    const auto from = glidesIn || (values[glide] > 0.0f && lastNote >= 0.0f) ? lastNote : (float) note;
    const auto seconds = values[glide] > 0.0f ? (double) values[glide] * 0.001 : portamentoSeconds;
    const auto slideFrom = [&] (float pitch)
    { return glidesIn ? std::abs ((float) note - pitch) / (float) std::max (1.0, seconds * sampleRate) : 0.0f; };
    lastNote = (float) note;

    // What the key's going down draws and is, which its release sounds play by too: its round robin's place, a step on each
    // time, and its chance.
    keyDown[key] = true;
    releaseWaits[key] = false; // struck again under the pedal: its dampers never fell
    keyVelocity[key] = velocityValue;
    keyVelocityNumber[key] = std::clamp ((int) std::lround (velocityValue * 127.0f), 1, 127);
    keyDownAt[key] = samplesPlayed;
    keyPlace[key] = sequenceCounts[key]++;
    keyChance[key] = chances.nextUnipolar();

    if (mono)
    {
        // Mono: the key goes on top of those held; with one held already, its voices glide to it, playing on, as Classic's
        // voice does. Otherwise what rings out of the key before fades out, and the key's regions start.
        heldKeys.press (note);
        auto legato = false;

        for (auto& voice : getVoicesInUse())
        {
            if (voice.amp.isActive() && voice.region != nullptr && voice.held && voice.fadeStep <= 0.0f)
            {
                voice.note = note;
                voice.target = (float) note;
                voice.slidePerSample = slideFrom (voice.pitch);
                legato = true;
            }
        }

        if (legato)
            return;

        const auto stealStep = (float) (1.0 / (stealFadeSeconds * sampleRate));

        for (auto& voice : getVoicesInUse())
            if (voice.amp.isActive() && voice.region != nullptr && voice.region->trigger == Instrument::Trigger::keyDown)
                voice.fadeStep = std::max (voice.fadeStep, stealStep);
    }
    else
    {
        letGoOf (note);
    }

    const auto* instrument = currentInstrument;

    if (instrument == nullptr)
        return;

    // The regions it plays, those of a group whose regions others cut off cut first, so that none of them cuts another.
    std::array<std::uint16_t, mostStartedAtOnce> starting {};
    size_t count = 0;
    const auto regions = instrument->getRegions();

    for (const auto index : instrument->getRegionsOn (note, Instrument::Trigger::keyDown))
        if (count < starting.size() && plays (regions[index], keyVelocityNumber[key], keyPlace[key], keyChance[key], pedalDown))
            starting[count++] = index;

    cutGroups (*instrument, std::span (starting).first (count));

    for (size_t i = 0; i < count; ++i)
        startRegion (*instrument, regions[starting[i]], note, velocityValue, from, slideFrom (from), 1.0f, values);
}

void Sampler::stopRegions (int note, std::span<const float> values)
{
    if (! juce::isPositiveAndBelow (note, numKeys))
        return;

    // A key that isn't down (let go of as all notes went off or the mode changed, or up twice) has nothing to let go of,
    // and no release sound.
    const auto key = (size_t) note;

    if (! keyDown[key])
        return;

    keyDown[key] = false;

    // Mono: back to the key held before, if one still is, the voices playing on.
    if (choice<int> (values, voiceMode) == 1)
    {
        heldKeys.release (note);

        if (! heldKeys.isEmpty())
        {
            auto moved = false;

            for (auto& voice : getVoicesInUse())
            {
                if (voice.amp.isActive() && voice.region != nullptr && voice.held && voice.note == note)
                {
                    voice.note = heldKeys.getNewest();
                    voice.target = (float) voice.note;
                    voice.slidePerSample = 0.0f;
                    moved = true;
                }
            }

            if (moved)
                lastNote = (float) heldKeys.getNewest();
        }
    }

    // The key's voices let go, or the pedal holds them; a region played once through plays on to its end.
    for (auto& voice : getVoicesInUse())
    {
        if (voice.note == note && voice.held)
        {
            if (pedalDown && ! voice.oneShot)
            {
                voice.held = false;
                voice.sustained = true;
            }
            else
            {
                releaseVoice (voice);
            }
        }
    }

    // Its release sounds, or under the pedal once it comes up, as a piano's dampers fall only then; which play by where the
    // pedal is now, as the key comes up.
    pedalAtKeyUp[key] = pedalDown;

    if (pedalDown)
        releaseWaits[key] = true;
    else
        startReleaseSounds (note, values);
}

void Sampler::startWaitingReleases (std::span<const float> values)
{
    for (int note = 0; note < numKeys; ++note)
    {
        if (releaseWaits[(size_t) note])
        {
            releaseWaits[(size_t) note] = false;

            if (! keyDown[(size_t) note])
                startReleaseSounds (note, values);
        }
    }
}

void Sampler::startReleaseSounds (int note, std::span<const float> values)
{
    const auto* instrument = currentInstrument;

    if (instrument == nullptr || choice<Mode> (values, mode) != Mode::instrument)
        return;

    // Each as loud as the time its key was held leaves it: so many decibels down a second; one at -120 dB or under, silent,
    // isn't started.
    const auto key = (size_t) note;
    const auto heldSeconds = (float) ((double) (samplesPlayed - keyDownAt[key]) / sampleRate);
    std::array<std::uint16_t, mostStartedAtOnce> starting {};
    size_t count = 0;
    const auto regions = instrument->getRegions();

    for (const auto index : instrument->getRegionsOn (note, Instrument::Trigger::keyUp))
    {
        const auto& region = regions[index];

        if (count < starting.size() && region.volume - region.decayPerSecond * heldSeconds > silentDecibels
            && plays (region, keyVelocityNumber[key], keyPlace[key], keyChance[key], pedalAtKeyUp[key]))
            starting[count++] = index;
    }

    cutGroups (*instrument, std::span (starting).first (count));

    for (size_t i = 0; i < count; ++i)
    {
        const auto& region = regions[starting[i]];
        const auto heldGain = dsp::decibelsToGain (-region.decayPerSecond * heldSeconds);
        startRegion (*instrument, region, note, keyVelocity[key], (float) note, 0.0f, heldGain, values);
    }
}

void Sampler::cutGroups (const Instrument& instrument, std::span<const std::uint16_t> starting)
{
    // A region of a group cuts off the voices of the regions that group cuts, over a few milliseconds.
    const auto cutStep = (float) (1.0 / (stealFadeSeconds * sampleRate));

    for (const auto index : starting)
    {
        const auto group = instrument.getRegions()[index].group;

        if (group == 0)
            continue;

        for (auto& voice : getVoicesInUse())
            if (voice.amp.isActive() && voice.region != nullptr && voice.region->offBy == group)
                voice.fadeStep = std::max (voice.fadeStep, cutStep);
    }
}

void Sampler::startRegion (const Instrument& instrument, const Instrument::Region& region, int note, float velocityValue, float pitchFrom,
                           float slidePerSample, float heldGain, std::span<const float> values)
{
    // Among the voices this block may start: all 64 once the instrument's memory is there, which comes with it.
    auto& voice = voices.find (mayStart);
    clearVoice (voice);

    auto* source = instrument.getSources()[(size_t) region.source].get();
    const auto releaseSound = region.trigger == Instrument::Trigger::keyUp;
    voice.sound = nullptr;
    voice.instrument = &instrument;
    voice.region = &region;
    voice.source = source;
    voice.sourceRate = source->getSampleRate();
    voice.stereo = source->getNumChannels() > 1;

    // What it plays, from its start to its end, round its loop (none for a release sound, which plays out once).
    voice.reversed = false;
    voice.regionFrom = region.start;
    voice.regionTo = region.end;
    voice.regionStart = (double) region.start;
    voice.regionEnd = (double) region.end;
    voice.position = voice.startAt = voice.regionStart;
    voice.fadeIn = region.start > 0 ? declickSamples : 0;
    voice.loops = region.loop != Instrument::Loop::none && ! releaseSound;
    voice.loopsWhileHeld = voice.loops && region.loop == Instrument::Loop::whileHeld;
    voice.loopFrom = region.loopStart;
    voice.loopTo = region.loopEnd;
    voice.loopStartAt = (double) region.loopStart;
    voice.loopEndAt = (double) region.loopEnd;
    voice.fadeLength = 0.0;
    voice.wrapped = voice.starved = false;
    voice.lastLeft = voice.lastRight = 0.0f;
    voice.runStart = voice.runEnd = {};

    voice.oneShot = region.oneShot || releaseSound;
    voice.fades = false;
    voice.timeScale = 1.0f;
    voice.slice = -1;
    voice.note = note;
    voice.held = ! releaseSound;
    voice.sustained = false;
    voice.pitch = pitchFrom;
    voice.target = (float) note;
    voice.slidePerSample = slidePerSample;

    // Its own level and velocity, and where it sits.
    voice.regionGain = heldGain * dsp::decibelsToGain (region.volume) * getVelocityGain (region.velocityAmount, velocityValue);
    std::tie (voice.panLeft, voice.panRight) = getPanGains (region.pan);

    startVoice (voice, velocityValue, values);
    source->beginReading (region.start);
}

void Sampler::slideTo (int note, float seconds)
{
    // Every voice that sounds, to the slide note's pitch, evenly over its length; a note after it glides from there.
    for (auto& voice : getVoicesInUse())
    {
        if (voice.amp.isActive() && (voice.held || voice.sustained) && voice.fadeStep <= 0.0f && voice.slice < 0)
        {
            voice.target = (float) note;
            voice.slidePerSample = std::abs (voice.target - voice.pitch) / (float) std::max (1.0, (double) seconds * sampleRate);
        }
    }

    lastNote = (float) note;
}

void Sampler::handle (const NoteEvent& event, std::span<const float> values)
{
    switch (event.type)
    {
        case NoteEvent::Type::noteOn:
        case NoteEvent::Type::portamentoOn:
            startNote (event.number, event.value, values, event.type == NoteEvent::Type::portamentoOn);
            break;

        case NoteEvent::Type::slide:
            slideTo (event.number, event.value);
            break;

        case NoteEvent::Type::noteOff:
            stopNote (event.number, values);
            break;

        case NoteEvent::Type::pitchBend:
            bend = event.value;
            break;

        case NoteEvent::Type::aftertouch: // it doesn't play by pressure, and has no programs
        case NoteEvent::Type::channelPressure:
        case NoteEvent::Type::programChange:
            break;

        case NoteEvent::Type::controller:
            if (event.number == sustainPedal)
            {
                pedalDown = event.value >= 0.5f;

                if (! pedalDown)
                {
                    for (size_t n = 0; n < getNumInUse(); ++n)
                        if (auto& voice = getInUse (n); voice.sustained)
                            releaseVoice (voice);

                    startWaitingReleases (values);
                }
            }

            break;

        case NoteEvent::Type::allNotesOff:
        {
            heldKeys.clear();
            pedalDown = false;
            keyDown.fill (false);
            releaseWaits.fill (false); // playback stopped or jumped: no release sounds

            // Playback stopped or jumped: every note lets go. Those that had only just begun when it stopped fade out at
            // once too, one-shots with them, so that nothing the song began just before Stop sounds after it.
            const auto stopStep = (float) (1.0 / (stopFadeSeconds * sampleRate));

            for (size_t n = 0; n < getNumInUse(); ++n)
            {
                if (auto& voice = getInUse (n); voice.amp.isActive())
                {
                    releaseVoice (voice);

                    if (! songPlaying && voice.age < justBegunSeconds * sampleRate)
                        voice.fadeStep = std::max (voice.fadeStep, stopStep);
                }
            }

            break;
        }
    }
}

double Sampler::getFilterMagnitude (std::span<const float> values, double cutoffHertz, double frequency, double rate)
{
    // As render() sets its voices' filters up.
    const dsp::FilterSettings settings { .mode = dsp::toFilterMode (values[filterType]),
                                         .frequency = cutoffHertz,
                                         .resonance = values[resonance],
                                         .steep = dsp::isSteep (values[filterSlope]),
                                         .q = dsp::getResonanceQ (values[resonance]) };
    return dsp::getMagnitude (dsp::makeMultimode (settings, rate), frequency, rate);
}

void Sampler::makeOctaves (Sound& sound)
{
    const auto* above = &sound.audio;

    // A seamless sound's octaves are seamless too: each halved with as much of its other end before its start and after its
    // end as the halving reaches, an even number of samples, so that every second sample is still one of its own.
    constexpr int around = 2 * dsp::SincReader::zeroCrossings;
    jassert (! sound.seamless || sound.audio.getNumSamples() % (1 << numOctaves) == 0);
    std::vector<float> wrapped, halved;

    for (auto& octave : sound.octaves)
    {
        const auto length = above->getNumSamples();
        octave.setSize (above->getNumChannels(), (length + 1) / 2);

        for (int channel = 0; channel < above->getNumChannels(); ++channel)
        {
            const auto* samples = above->getReadPointer (channel);

            if (! sound.seamless || length < around)
            {
                dsp::SincReader::halve (samples, length, octave.getWritePointer (channel));
                continue;
            }

            wrapped.assign ((size_t) (length + 2 * around), 0.0f);
            std::copy (samples + length - around, samples + length, wrapped.begin());
            std::copy (samples, samples + length, wrapped.begin() + around);
            std::copy (samples, samples + around, wrapped.begin() + around + length);
            halved.assign ((wrapped.size() + 1) / 2, 0.0f);
            dsp::SincReader::halve (wrapped.data(), (int) wrapped.size(), halved.data());
            std::copy_n (halved.begin() + around / 2, octave.getNumSamples(), octave.getWritePointer (channel));
        }

        above = &octave;
    }
}

void Sampler::readAt (const Voice& voice, double position, float& left, float& right) const noexcept
{
    const auto frames = voice.sound->audio.getNumSamples();
    auto at = voice.reversed ? (double) (frames - 1) - position : position;

    // Pitched up an octave or more, from the octave of the sound under its pitch, read with less than twice its step: the
    // same sound, with as little as ever folded back, for at most twice the samples of a sound read at its own rate.
    const auto* audio = &voice.sound->audio;
    auto step = voice.step;

    for (const auto& octave : voice.sound->octaves)
    {
        if (step < 2.0 || octave.getNumSamples() == 0)
            break;

        audio = &octave;
        step *= 0.5;
        at *= 0.5;
    }

    const auto length = audio->getNumSamples();
    const auto* first = audio->getReadPointer (0);
    const auto stereo = audio->getNumChannels() > 1;
    const auto* second = audio->getReadPointer (stereo ? 1 : 0);

    // At its own rate and untuned, its samples as they are; otherwise read between them by a windowed sinc.
    if (juce::exactlyEqual (step, 1.0) && juce::exactlyEqual (at, std::floor (at)))
    {
        const auto index = (int) at;

        if (index < 0 || index >= length)
        {
            left = right = 0.0f;
            return;
        }

        left = first[index];
        right = second[index];
        return;
    }

    if (! stereo)
        left = right = reader.read (first, length, at, step);
    else
        reader.read (first, second, length, at, step, left, right);

    if (! voice.sound->seamless)
        return;

    // A seamless sound read near an end reads on round into its other end: what the reader left out as past the end is a
    // whole length back, and what it left out as before the start a whole length on.
    const auto reach = (double) dsp::SincReader::zeroCrossings * std::max (1.0, step) + 1.0;

    const auto readRound = [&] (double from)
    {
        auto moreLeft = 0.0f, moreRight = 0.0f;
        reader.read (first, second, length, from, step, moreLeft, moreRight);
        left += moreLeft;
        right += moreRight;
    };

    if (at > (double) length - reach)
        readRound (at - (double) length);

    if (at < reach)
        readRound (at + (double) length);
}

bool Sampler::gatherTaps (Voice& voice, std::int64_t first, int numTaps) noexcept
{
    // The taps a read weighs, each where the voice reads it: round its loop past the loop's end while it loops, and its loop's
    // end before the loop's start once it went round; silence outside what its region plays, which it never asks its source
    // for (SampleSource.h). Taken from the runs its source gives, none asked past the region's end (or its loop's while it
    // loops), each kept for what follows in the block.
    const auto loopLength = voice.loopTo - voice.loopFrom;
    const auto numChannels = voice.stereo ? 2 : 1;

    for (int channel = 0; channel < numChannels; ++channel)
    {
        auto& gathered = tapsGathered[(size_t) channel];
        auto& run = voice.runs[(size_t) channel];
        auto& runFrom = voice.runStart[(size_t) channel];
        auto& runTo = voice.runEnd[(size_t) channel];

        for (int k = 0; k < numTaps; ++k)
        {
            auto at = first + k;

            if (loopLength > 0 && ((voice.loops && at >= voice.loopTo) || (voice.wrapped && at < voice.loopFrom)))
                at = voice.loopFrom + ((at - voice.loopFrom) % loopLength + loopLength) % loopLength;

            if (at < voice.regionFrom || at >= voice.regionTo)
            {
                gathered[(size_t) k] = 0.0f;
                continue;
            }

            if (at < runFrom || at >= runTo)
            {
                const auto upTo = voice.loops && at < voice.loopTo ? voice.loopTo : voice.regionTo;
                auto count = (int) std::min<std::int64_t> (upTo - at, 1 << 30);
                const auto* samples = voice.source->getSamples (channel, at, count);

                if (samples == nullptr)
                    return false;

                run = samples;
                runFrom = at;
                runTo = at + count;
            }

            gathered[(size_t) k] = run[at - runFrom];
        }
    }

    return true;
}

bool Sampler::readRegion (Voice& voice, double position, float& left, float& right) noexcept
{
    const auto numTaps = dsp::PolyphaseReader::getTaps (voice.reading.stretch);
    const auto whole = std::floor (position);
    const auto first = (std::int64_t) whole - dsp::PolyphaseReader::getTapsBefore (voice.reading.stretch);
    const auto fraction = (float) (position - whole);
    const auto numChannels = voice.stereo ? 2 : 1;

    // Where what it reads is the recording as it is, within what its region plays: past what precedes its loop once it went
    // round, and short of its loop's end while it loops. There, read from the runs it has, or from new ones asked for from
    // where it reads on, as far as that goes.
    const auto lowest = voice.wrapped ? voice.loopFrom : voice.regionFrom;
    const auto highest = voice.loops ? voice.loopTo : voice.regionTo;
    const auto inRuns = [&]
    {
        for (int channel = 0; channel < numChannels; ++channel)
            if (first < voice.runStart[(size_t) channel] || first + numTaps > voice.runEnd[(size_t) channel])
                return false;

        return true;
    };

    if (first >= lowest && first + numTaps <= highest)
    {
        if (! inRuns())
        {
            for (int channel = 0; channel < numChannels; ++channel)
            {
                auto count = (int) std::min<std::int64_t> (highest - first, 1 << 30);
                const auto* samples = voice.source->getSamples (channel, first, count);

                if (samples == nullptr)
                    return false;

                voice.runs[(size_t) channel] = samples;
                voice.runStart[(size_t) channel] = first;
                voice.runEnd[(size_t) channel] = first + count;
            }
        }

        if (inRuns())
        {
            const auto* firstChannel = voice.runs[0] + (first - voice.runStart[0]);
            const auto* secondChannel = voice.stereo ? voice.runs[1] + (first - voice.runStart[1]) : firstChannel;
            regionReader.read (firstChannel, secondChannel, fraction, voice.reading, left, right);
            return true;
        }
    }

    if (! gatherTaps (voice, first, numTaps))
        return false;

    regionReader.read (tapsGathered[0].data(), voice.stereo ? tapsGathered[1].data() : tapsGathered[0].data(), fraction, voice.reading,
                       left, right);
    return true;
}

void Sampler::playRegion (Voice& voice, float* left, float* right, int length, int at, float outputGain, float levelDepth, bool filtered)
{
    // As render() plays a voice of a sound, from a region of its recording: round its loop while it loops, to its end
    // otherwise, through its envelope, its level, the voice's fades and the filter, to where it sits.
    const auto loopLength = voice.loopEndAt - voice.loopStartAt;
    const auto stereo = voice.stereo;
    const auto missedStep = (float) (1.0 / (missedFadeSeconds * sampleRate));

    for (int i = 0; i < length; ++i)
    {
        if (voice.loops)
        {
            if (voice.position >= voice.loopEndAt)
            {
                voice.position -= loopLength;

                if (voice.position >= voice.loopEndAt)
                    voice.position = voice.loopStartAt + std::fmod (voice.position - voice.loopStartAt, loopLength);

                voice.wrapped = true;
                voice.fadeIn = 0;
            }
        }
        else if (voice.position >= voice.regionEnd)
        {
            voice.amp.reset();
            voice.filterEnvelope.reset();
            voice.fade = 1.0f;
            voice.fadeStep = 0.0f;
            break;
        }

        // What it reads, or where its source hadn't it at hand, the last it read, held as it fades out over a few
        // milliseconds and ends: counted, and never read again.
        auto soundLeft = voice.lastLeft, soundRight = voice.lastRight;

        if (! voice.starved)
        {
            if (readRegion (voice, voice.position, soundLeft, soundRight))
            {
                voice.lastLeft = soundLeft;
                voice.lastRight = soundRight;
            }
            else
            {
                voice.starved = true;
                voice.fadeStep = std::max (voice.fadeStep, missedStep);
                missedReads.fetch_add (1, std::memory_order_relaxed);
                soundLeft = voice.lastLeft;
                soundRight = voice.lastRight;
            }
        }

        voice.filterEnvelopeLevel = voice.filterEnvelope.next();
        auto gain = voice.amp.next() * voice.velocityGain * voice.regionGain * outputGain * voice.fade;

        // At a start or an end in the middle of the recording, a few samples' fade, so that it doesn't click.
        const auto played = (voice.position - voice.startAt) / voice.step;
        const auto remaining = (voice.regionEnd - voice.position) / voice.step;

        if (voice.fadeIn > 0 && played < (double) voice.fadeIn)
            gain *= (float) (played / voice.fadeIn);

        if (! voice.loops && remaining < (double) declickSamples)
            gain *= (float) std::max (0.0, remaining / declickSamples);

        if (voice.fadeStep > 0.0f && (voice.fade -= voice.fadeStep) <= 0.0f)
        {
            voice.fade = 0.0f;
            voice.fadeStep = 0.0f;
            voice.amp.reset();
            voice.filterEnvelope.reset();
        }

        if (levelDepth > 0.0f)
            gain *= 1.0f - levelDepth * 0.5f * (1.0f + stepLfo[(size_t) (at + i)]);

        if (filtered)
        {
            soundLeft = voice.filters[0].process (soundLeft);
            soundRight = stereo ? voice.filters[1].process (soundRight) : soundLeft;
        }

        if (right != nullptr)
        {
            left[i] += soundLeft * gain * voice.panLeft;
            right[i] += soundRight * gain * voice.panRight;
        }
        else
        {
            left[i] += soundLeft * gain;
        }

        voice.position += voice.step;
    }
}

void Sampler::render (float* left, float* right, int numSamples, std::span<const float> values, bool playing, std::int64_t songSample)
{
    const auto filterMode = dsp::toFilterMode (values[filterType]);
    const auto steep = dsp::isSteep (values[filterSlope]);
    const auto q = dsp::getResonanceQ (values[resonance]);
    const auto outputGain = dsp::decibelsToGain (values[level]);
    const auto lfoAim = choice<LfoTarget> (values, lfoTarget);
    const auto depth = isOn (values, lfoOn) ? values[lfoDepth] : 0.0f;
    const auto envelopeAmount = isOn (values, filterEnvelopeOn) ? values[filterEnvelope] : 0.0f;
    const auto filtered = isOn (values, filterOn);
    const auto velocityRange = values[filterVelocity] * dsp::filterVelocityRange; // as every synth's Filter Velocity
    const auto lfoWave = choice<dsp::LfoShape> (values, lfoShape);
    const auto glideSamples = (double) values[glide] * 0.001 * sampleRate;
    const auto bent = bend * values[bendRange];
    const auto offset = values[transpose] + values[fine] * 0.01f;
    const auto rootNote = values[root];
    const auto nyquistLimit = 0.45 * sampleRate;
    const auto fadeInSamples = (double) values[fadeIn] * 0.001 * sampleRate;
    const auto fadeOutSamples = (double) values[fadeOut] * 0.001 * sampleRate;

    grid.startBlock (playing, songSample);

    for (int begin = 0; begin < numSamples;)
    {
        // Control steps on the song's own grid while it plays (dsp/ControlGrid.h), so that what plays doesn't depend on how
        // the samples come: a step a block's end or an event cuts short goes on in the next stretch with the values it began
        // with, its glide moving as far as the step takes it. The LFO's values for the step come as it begins.
        const auto stretch = grid.next (numSamples - begin);
        const auto length = stretch.length, at = stretch.at, untilNextStep = stretch.untilNextStep;

        if (stretch.newStep)
            for (int i = 0; i < untilNextStep; ++i)
                stepLfo[(size_t) i] = lfo.next (lfoWave);

        const auto glideStep = glideSamples <= 1.0 ? 1.0f : (float) (1.0 - std::exp (-untilNextStep / glideSamples));
        const auto pitchMove = lfoAim == LfoTarget::pitch ? depth * stepLfo[(size_t) at] : 0.0f;
        const auto cutoffMove = lfoAim == LfoTarget::cutoff ? depth * 24.0f * stepLfo[(size_t) at] : 0.0f;

        for (size_t n = 0; n < getNumInUse(); ++n)
        {
            auto& voice = getInUse (n);

            if (! voice.amp.isActive() || (voice.sound == nullptr && voice.region == nullptr))
                continue;

            // Pitch: a slide moves evenly until it gets there, a glide part of the way each step. A slice plays at its own
            // pitch; a note against the root key; a region's against its own, as far as its key tracking takes it, and tuned.
            // Once a step, and as the voice (re)starts.
            if (stretch.newStep || voice.stepPending)
            {
                voice.stepPending = false;

                if (voice.slidePerSample > 0.0f)
                {
                    const auto stepSize = voice.slidePerSample * (float) untilNextStep;
                    const auto gap = voice.target - voice.pitch;
                    voice.pitch = std::abs (gap) <= stepSize ? voice.target : voice.pitch + std::copysign (stepSize, gap);
                    voice.slidePerSample = std::abs (gap) <= stepSize ? 0.0f : voice.slidePerSample;
                }
                else
                {
                    voice.pitch += (voice.target - voice.pitch) * glideStep;
                }

                // The filter's key tracking counts from the root key, or in Instrument mode, whose regions have roots of
                // their own, from middle C.
                const auto keyed =
                    voice.region != nullptr ? voice.pitch - instrumentKeyCentre : (voice.slice < 0 ? voice.pitch - rootNote : 0.0f);

                if (voice.region != nullptr)
                {
                    const auto& region = *voice.region;
                    const auto regionKeyed =
                        (double) (voice.pitch - (float) region.rootKey) * (double) region.keyTracking * 0.01 + (double) region.tune * 0.01;
                    const auto semitones = regionKeyed + (double) (offset + bent + pitchMove);
                    voice.step = voice.sourceRate / sampleRate * std::exp2 (semitones / 12.0);
                    voice.reading = dsp::PolyphaseReader::choose (voice.step, sampleRate);
                }
                else
                {
                    const auto semitones = (double) (keyed + offset + bent + pitchMove);
                    voice.step = voice.sound->sampleRate / sampleRate * std::exp2 (semitones / 12.0);
                }

                if (filtered)
                {
                    auto moves = envelopeAmount * voice.filterEnvelopeLevel + values[keyTracking] * keyed + cutoffMove;

                    if (velocityRange > 0.0f)
                        moves += velocityRange * (voice.velocity - 1.0f);

                    const auto frequency = std::clamp ((double) values[cutoff] * std::pow (2.0, moves / 12.0), lowestCutoff, nyquistLimit);
                    const dsp::FilterSettings settings { .mode = filterMode,
                                                         .frequency = frequency,
                                                         .resonance = values[resonance],
                                                         .steep = steep,
                                                         .q = q };

                    if (! voice.filterIsSet || ! dsp::areSame (settings, voice.filterSettings))
                    {
                        const auto coefficients = dsp::makeMultimode (settings, sampleRate);

                        // Glided to over the step, and after a step of one sample (the grid cut it short), over the next one too.
                        for (auto& filter : voice.filters)
                            filter.set (coefficients, untilNextStep > 1 ? untilNextStep : untilNextStep + controlStep);

                        voice.filterSettings = settings;
                        voice.filterIsSet = true;
                    }
                }
            }

            voice.age = std::min (voice.age + length, 1 << 30);

            if (voice.region != nullptr)
            {
                playRegion (voice, left + begin, right != nullptr ? right + begin : nullptr, length, at, outputGain,
                            lfoAim == LfoTarget::level ? depth : 0.0f, filtered);

                // Done, it reads its source no more.
                if (! voice.amp.isActive())
                {
                    voice.note = -1;
                    endReading (voice);
                }

                continue;
            }

            const auto stereo = voice.sound->audio.getNumChannels() > 1;
            const auto loopLength = voice.loopEndAt - voice.loopStartAt;

            for (int i = 0; i < length; ++i)
            {
                if (voice.loops)
                {
                    // Round the loop, it plays on: the few samples' fade in at its start was for its first time only, as
                    // the start may be where the loop starts.
                    // A step longer than the loop (a short loop far up the keys, a sound at a far higher rate than the
                    // engine's) takes it round more than once: all its rounds at once, never one at a time, so that a
                    // sample's work doesn't grow with what a sound file says its rate is.
                    if (voice.position >= voice.loopEndAt)
                    {
                        voice.position -= loopLength;

                        if (voice.position >= voice.loopEndAt)
                            voice.position = voice.loopStartAt + std::fmod (voice.position - voice.loopStartAt, loopLength);

                        voice.fadeIn = 0;
                    }
                }
                else if (voice.position >= voice.regionEnd)
                {
                    // Its end: it is done.
                    voice.amp.reset();
                    voice.filterEnvelope.reset();
                    voice.fade = 1.0f;
                    voice.fadeStep = 0.0f;
                    break;
                }

                auto soundLeft = 0.0f, soundRight = 0.0f;
                readAt (voice, voice.position, soundLeft, soundRight);

                // Near the loop's seam, what comes before its start fades in as its end fades out, at equal power.
                if (voice.loops && voice.fadeLength > 0.0 && voice.position >= voice.loopEndAt - voice.fadeLength)
                {
                    const auto t = (float) ((voice.position - (voice.loopEndAt - voice.fadeLength)) / voice.fadeLength);
                    auto earlierLeft = 0.0f, earlierRight = 0.0f;
                    readAt (voice, voice.position - loopLength, earlierLeft, earlierRight);
                    const auto out = std::cos (t * juce::MathConstants<float>::halfPi),
                               in = std::sin (t * juce::MathConstants<float>::halfPi);
                    soundLeft = soundLeft * out + earlierLeft * in;
                    soundRight = soundRight * out + earlierRight * in;
                }

                voice.filterEnvelopeLevel = voice.filterEnvelope.next();
                auto gain = voice.amp.next() * voice.velocityGain * outputGain * voice.fade;

                // Its fades (One-Shot, a slice), or at a start or an end in the middle of the sound a few samples' fade, so
                // that it doesn't click: each in the samples it plays.
                const auto played = (voice.position - voice.startAt) / voice.step;
                const auto remaining = (voice.regionEnd - voice.position) / voice.step;
                const auto fadingIn = voice.fades ? std::max (fadeInSamples, (double) voice.fadeIn) : (double) voice.fadeIn;
                const auto fadingOut = voice.fades ? std::max (fadeOutSamples, (double) declickSamples) : (double) declickSamples;

                if (fadingIn > 0.0 && played < fadingIn)
                    gain *= (float) (played / fadingIn);

                if (! voice.loops && remaining < fadingOut)
                    gain *= (float) std::max (0.0, remaining / fadingOut);

                // A voice taken for another note, its sound swapped, or cut as playback stopped, fades out; faded, it is free,
                // and silent for the rest of the block (a note begun on it starts at its full level).
                if (voice.fadeStep > 0.0f && (voice.fade -= voice.fadeStep) <= 0.0f)
                {
                    voice.fade = 0.0f;
                    voice.fadeStep = 0.0f;
                    voice.amp.reset();
                    voice.filterEnvelope.reset();
                }

                if (lfoAim == LfoTarget::level)
                    gain *= 1.0f - depth * 0.5f * (1.0f + stepLfo[(size_t) (at + i)]);

                if (filtered)
                {
                    soundLeft = voice.filters[0].process (soundLeft);
                    soundRight = stereo ? voice.filters[1].process (soundRight) : soundLeft;
                }

                left[begin + i] += soundLeft * gain;

                if (right != nullptr)
                    right[begin + i] += soundRight * gain;

                voice.position += voice.step;
            }

            if (! voice.amp.isActive())
            {
                voice.note = -1;
                voice.sound = nullptr;
            }
        }

        begin += length;
    }

    samplesPlayed += numSamples;
}

Played Sampler::process (const ProcessContext& block)
{
    const juce::ScopedNoDenormals noDenormals;
    const auto& values = block.parameters;

    if (block.numChannels == 0)
        return { .tailSeconds = getTailSeconds() };

    songPlaying = block.isPlaying;
    songTempo = block.tempo > 0.0 ? block.tempo : 120.0;
    songBarLength = block.barLength > 0.0 ? block.barLength : 4.0;
    // What was given since the last block, if anything was: the sound and the slices it plays from now.
    if (const auto* given = pendingSound.exchange (nullptr); given != nullptr)
        currentSound = given;

    if (const auto* given = pendingSlices.exchange (nullptr); given != nullptr)
        currentSlices = given != &noSlices ? given : nullptr;

    // The instrument before the memory of its voices past 16: the memory was given first, so a block that takes the
    // instrument takes the memory with it, or had it already.
    if (const auto* given = pendingInstrument.exchange (nullptr); given != nullptr)
        currentInstrument = given != noInstrument.get() ? given : nullptr;

    if (auto* rings = pendingRings.exchange (nullptr); rings != nullptr)
        attachRings (rings);

    const auto* playing = currentSound;
    const auto* instrumentNow = currentInstrument;
    const auto playMode = choice<Mode> (values, mode);

    // The voices a note may take in this block, and those it goes through: those, and past them those still sounding (a
    // switch from Instrument mode lets them ring out).
    mayStart = (size_t) (playMode == Mode::instrument && ringsAttached ? maxInstrumentVoices : maxVoices);
    voicesInUse = placesInUse = mayStart;

    if (mayStart > (size_t) maxVoices)
    {
        pastSixteen = true;
    }
    else if (pastSixteen)
    {
        for (auto slot = (size_t) maxVoices; slot < (size_t) maxInstrumentVoices; ++slot)
        {
            if (voices[slot].amp.isActive())
                voicesInUse = slot + 1;

            if (voices[(size_t) maxInstrumentVoices + slot].amp.isActive())
                placesInUse = slot + 1;
        }

        pastSixteen = voicesInUse > mayStart || placesInUse > mayStart;
    }

    // Whether a voice plays what was given last: the sound, or for a voice of a region the instrument.
    const auto playsGiven = [&] (const Voice& voice)
    { return voice.region != nullptr ? voice.instrument == instrumentNow : voice.sound == playing; };

    // A voice of a sound or an instrument swapped out fades out, as a voice taken for another note does, however short the
    // blocks: what it plays outlives it (clearBlocks).
    const auto swapStep = (float) (1.0 / (stealFadeSeconds * sampleRate));

    for (size_t n = 0; n < getNumInUse(); ++n)
        if (auto& voice = getInUse (n); voice.amp.isActive() && ! playsGiven (voice))
            voice.fadeStep = std::max (voice.fadeStep, swapStep);

    // What a source hands over holds until the block ends: each voice's runs are asked for again in this one, and a voice
    // that loops tells its source where it goes round.
    for (size_t n = 0; n < getNumInUse(); ++n)
    {
        auto& voice = getInUse (n);

        if (voice.source == nullptr)
            continue;

        voice.runStart = voice.runEnd = {};

        if (voice.loops)
            voice.source->expect (voice.loopFrom, voice.loopTo);
    }

    // A switch of mode, or between poly and mono, lets go of every note, so that none is left hanging.
    const auto modeKey = choice<int> (values, mode) * 2 + choice<int> (values, voiceMode);

    if (modeKey != shownMode)
    {
        if (shownMode >= 0)
        {
            for (size_t n = 0; n < getNumInUse(); ++n)
            {
                if (auto& voice = getInUse (n); voice.amp.isActive())
                {
                    voice.oneShot = false;
                    releaseVoice (voice);
                }
            }
        }

        heldKeys.clear();
        keyDown.fill (false);
        releaseWaits.fill (false);
        shownMode = modeKey;
    }

    // The envelopes of the voices that sound follow the knobs (setEnvelopes()); one that doesn't sound takes them as its note
    // starts (startVoice()), so a block visits none of the others, of 128 in Instrument mode.
    voicesSet = 0;

    for (size_t n = 0; n < getNumInUse(); ++n)
    {
        if (auto& voice = getInUse (n); voice.amp.isActive())
        {
            setEnvelopes (voice, values);
            ++voicesSet;
        }
    }

    lfo.setRate (values[lfoRate]);

    // How long it rings on after its notes end: its release (the lowest notes', at its longest, where Key Time stretches it),
    // or a sound played to its end, at most an octave down.
    const auto playsToEnd = playMode != Mode::classic && choice<int> (values, playback) == 0;
    const auto soundSeconds = playing != nullptr ? playing->audio.getNumSamples() / std::max (1.0, playing->sampleRate) : 0.0;
    const auto letGo = playMode == Mode::classic ? values[release] * (values[keyTime] > 0.0f ? longestTimeScale : 1.0f) : values[fadeOut];
    // In Instrument mode, its regions' longest release: what plays to its end is the voices' own tail (playingTail).
    if (playMode == Mode::instrument)
        tailSeconds.store (instrumentNow != nullptr ? instrumentNow->getLongestRelease() : 0.0f, std::memory_order_relaxed);
    else
        tailSeconds.store ((float) std::max ((double) letGo * 0.001, playsToEnd ? std::min (60.0, 2.0 * soundSeconds) : 0.0),
                           std::memory_order_relaxed);

    // Notes the editor played and let go of, unless one waited too long for a block, as while the sampler was off.
    const auto now = Clock::getMillisecondCounter();
    const auto playAudition = [this, now, &values] (const Audition& waiting)
    {
        if ((int) (now - waiting.playedAt) > longestAuditionWait && waiting.velocity > 0.0f)
            return;

        handle ({ waiting.velocity > 0.0f ? NoteEvent::Type::noteOn : NoteEvent::Type::noteOff, 0, waiting.note, waiting.velocity },
                values);
    };
    const auto scope = auditionFifo.read (auditionFifo.getNumReady());

    for (int i = 0; i < scope.blockSize1; ++i)
        playAudition (auditions[(size_t) (scope.startIndex1 + i)]);

    for (int i = 0; i < scope.blockSize2; ++i)
        playAudition (auditions[(size_t) (scope.startIndex2 + i)]);

    auto* left = block.channels[0];
    auto* right = block.numChannels > 1 ? block.channels[1] : nullptr;
    size_t next = 0;

    // A stretch at a time, between the events.
    for (int done = 0; done < block.numSamples;)
    {
        while (next < block.events.size() && block.events[next].sample <= done)
            handle (block.events[next++], values);

        const auto until = next < block.events.size() ? std::min (block.numSamples, block.events[next].sample) : block.numSamples;
        render (left + done, right != nullptr ? right + done : nullptr, until - done, values, block.isPlaying,
                block.songSample + (block.isPlaying ? done : 0));
        done = until;
    }

    // Events at the block's end, for the next one.
    while (next < block.events.size())
        handle (block.events[next++], values);

    // Whether no voice plays any sound but the one given last as the block began: what was swapped out before it began can go
    // once it ends (clearBlocks). A voice begun in it on a sound given since plays on, and keeps the block from counting.
    // Those past the ones it went through sound nothing, and read nothing.
    auto clear = true;

    for (size_t n = 0; n < getNumInUse(); ++n)
    {
        if (auto& voice = getInUse (n); ! voice.amp.isActive())
        {
            voice.sound = nullptr;

            if (voice.source != nullptr || voice.region != nullptr)
                endReading (voice);
        }
        else if (! playsGiven (voice))
        {
            clear = false;
        }
    }

    const auto playingNotes = getVoicesInUse();
    activeVoices.store (
        (int) std::count_if (playingNotes.begin(), playingNotes.end(), [] (const Voice& each) { return each.amp.isActive(); }),
        std::memory_order_relaxed);

    // Each voice that plays to its sound's end, from its start to its end at its step now (one that loops is held, or lets
    // go over its release, which tailSeconds covers). Its runner sleeps once it has been silent for as long as this, and its
    // silence began after the note did (its runner counts it again from each note): never while a voice still has some of
    // its sound to play, at whatever step it gets there.
    auto longest = 0.0;

    for (size_t n = 0; n < getNumInUse(); ++n)
        if (const auto& voice = getInUse (n); voice.amp.isActive() && (voice.sound != nullptr || voice.region != nullptr) && ! voice.loops)
            longest =
                std::max (longest, (double) voice.age + std::max (0.0, voice.regionEnd - voice.position) / std::max (voice.step, 1.0e-6));

    playingTail.store ((float) (longest / sampleRate), std::memory_order_relaxed);

    // For the editor: where each voice is, the newest voice, the LFO and the tempo.
    const Voice* newest = nullptr;

    for (size_t i = 0; i < voicesInUse; ++i)
    {
        const auto& voice = voices[i];

        // A region's voice shows no place in the sound (it plays none of it), but is the newest as any other.
        if (voice.amp.isActive() && voice.region != nullptr && (newest == nullptr || voice.started > newest->started))
            newest = &voice;

        if (i >= (size_t) maxVoices)
            continue;

        if (! voice.amp.isActive() || voice.sound == nullptr)
        {
            shown.positions[i].set (-1.0f);
            continue;
        }

        const auto frames = std::max (1, voice.sound->audio.getNumSamples());
        const auto real = voice.reversed ? (double) frames - voice.position : voice.position;
        shown.positions[i].set ((float) std::clamp (real / frames, 0.0, 1.0));

        if (newest == nullptr || voice.started > newest->started)
            newest = &voice;
    }

    shown.amp.set (newest != nullptr ? newest->amp.getLevel() : 0.0f);
    shown.filterEnvelope.set (newest != nullptr ? newest->filterEnvelopeLevel : 0.0f);
    shown.cutoff.set (newest != nullptr && newest->filterIsSet && isOn (values, filterOn) ? (float) newest->filterSettings.frequency
                                                                                          : 0.0f);
    shown.slice.set (newest != nullptr ? (float) newest->slice : -1.0f);
    shown.lfoPhase.set (lfo.getPhase());
    shown.tempo.set ((float) songTempo);
    shown.barLength.set ((float) songBarLength);

    if (clear)
        clearBlocks.fetch_add (1);

    return { .tailSeconds = getTailSeconds() };
}
} // namespace phazite::devices
