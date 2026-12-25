// SPDX-License-Identifier: AGPL-3.0-or-later
#include "DrumSampler.h"
#include "FactoryDrums.h"
#include "devices/core/Clock.h"
#include "devices/core/ParameterTable.h"
#include "devices/core/ParameterTexts.h"
#include "devices/core/Values.h"
#include "devices/dsp/Math.h"

#include <PhaziteText/devices-drumsampler.h>
#include <PhaziteText/devices-sampler.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <iterator>
#include <limits>
#include <numeric>

namespace phazite::devices
{
namespace
{
    namespace words = ::phazite::text::devices::drumsampler;

    using Field = DrumSampler::Field;
    using FilterType = DrumSampler::FilterType;
    constexpr int numPads = DrumSampler::numPads;
    constexpr int fieldsPerPad = DrumSampler::fieldsPerPad;

    constexpr std::string_view chokeGroups[] = { words::chokeGroups::off, "1", "2", "3", "4", "5", "6", "7", "8" };
    constexpr std::string_view chokeGroupIDs[] = { "Off", "1", "2", "3", "4", "5", "6", "7", "8" }; // the names saved in projects
    // The sampler's words for the same choice (devices/sampler/Sampler.h: Playback).
    namespace playbacks = ::phazite::text::devices::sampler::playbacks;
    constexpr std::string_view modes[] = { playbacks::trigger, playbacks::gate };
    constexpr std::string_view modeIDs[] = { "Trigger", "Gate" }; // the names saved in projects
    constexpr std::string_view filterTypes[] = { words::filterTypes::lowPass, words::filterTypes::highPass, words::filterTypes::bandPass };
    constexpr std::string_view filterTypeIDs[] = { "Low Pass", "High Pass", "Band Pass" }; // the names saved in projects
    constexpr std::string_view layerModes[] = { words::layerModes::stack, words::layerModes::velocity, words::layerModes::roundRobin,
                                                words::layerModes::random };
    constexpr std::string_view layerModeIDs[] = { "Stack", "Velocity", "Round Robin", "Random" }; // the names saved in projects

    // Each field's ID and name, after its pad's note: saved in projects ("pad36Level") and shown ("Pad 36 Level").
    constexpr std::string_view fieldIDs[] = { "Level",       "Pan",         "Tune",     "Fine",      "Start",       "Reverse",
                                              "Attack",      "Hold",        "Decay",    "Mode",      "Sweep",       "SweepTime",
                                              "FilterOn",    "Filter",      "Cutoff",   "Resonance", "Velocity",    "VelocityToCutoff",
                                              "Choke",       "Mute",        "Solo",     "LayerMode", "Layer1Level", "Layer2Level",
                                              "Layer3Level", "Layer4Level", "CutItself" };
    constexpr std::string_view fieldNames[] = { words::fields::level,       words::fields::pan,         words::fields::tune,
                                                words::fields::fine,        words::fields::start,       words::fields::reverse,
                                                words::fields::attack,      words::fields::hold,        words::fields::decay,
                                                words::fields::mode,        words::fields::sweep,       words::fields::sweepTime,
                                                words::fields::filterOn,    words::fields::filter,      words::fields::cutoff,
                                                words::fields::resonance,   words::fields::velocity,    words::fields::velocityToCutoff,
                                                words::fields::choke,       words::fields::mute,        words::fields::solo,
                                                words::fields::layerMode,   words::fields::layer1Level, words::fields::layer2Level,
                                                words::fields::layer3Level, words::fields::layer4Level, words::fields::cutItself };
    static_assert (std::size (fieldIDs) == fieldsPerPad && std::size (fieldNames) == fieldsPerPad);

    constexpr auto ids = makePartTexts<numPads> ("pad", 0, "", fieldIDs);
    constexpr auto names = makePartNames<numPads> (words::padField_text, 0, fieldNames);

    constexpr double fadeSeconds = 0.01;       // how long a cut or choked sound takes to stop
    constexpr double stealFadeSeconds = 0.005; // how long a sound takes to stop when its voice is taken for another hit
    constexpr double justBegunSeconds = 0.1;   // a hit this young when playback stops is cut
    constexpr float silent = 0.001f;           // -60 dB: where a decay ends
    constexpr int kitChokeGroup = 1;           // the hats, which stop each other

    constexpr bool isHat (int pad)
    {
        return pad == 42 || pad == 44 || pad == 46; // closed, pedal and open, on their General MIDI notes
    }

    consteval auto makeParameters()
    {
        ParameterTable<DrumSampler::numParameters> made;

        for (int pad = 0; pad < numPads; ++pad)
        {
            const auto set = [&made, pad] (Field field, ParameterInfo parameter)
            {
                const auto index = DrumSampler::getParameterIndex (pad, field);
                parameter.id = ids[(size_t) index].view();
                parameter.name = names[(size_t) index].view();
                made.set (index, parameter);
            };

            set (Field::level, { .minimum = -48.0f, .maximum = 12.0f, .defaultValue = 0.0f, .unit = Unit::decibels });
            set (Field::pan, { .minimum = -1.0f, .maximum = 1.0f, .unit = Unit::pan });
            set (Field::tune, { .minimum = -24.0f, .maximum = 24.0f, .defaultValue = 0.0f, .unit = Unit::semitones });
            set (Field::fine, { .minimum = -50.0f, .maximum = 50.0f, .defaultValue = 0.0f, .unit = Unit::cents });
            set (Field::start, { .minimum = 0.0f, .maximum = 0.95f, .defaultValue = 0.0f, .unit = Unit::percent });
            set (Field::reverse, { .maximum = 1.0f, .unit = Unit::toggle });
            set (Field::attack,
                 { .minimum = 0.0f, .maximum = 200.0f, .defaultValue = 0.0f, .unit = Unit::milliseconds, .midpoint = 20.0f });
            set (Field::hold, { .minimum = 0.0f,
                                .maximum = DrumSampler::wholeSound,
                                .defaultValue = DrumSampler::wholeSound,
                                .unit = Unit::milliseconds,
                                .midpoint = 300.0f });
            set (Field::decay,
                 { .minimum = 1.0f, .maximum = 5000.0f, .defaultValue = 200.0f, .unit = Unit::milliseconds, .midpoint = 200.0f });
            set (Field::mode, { .maximum = 1.0f, .unit = Unit::choice, .choices = modes, .choiceIDs = modeIDs });
            set (Field::sweep, { .minimum = -48.0f, .maximum = 48.0f, .defaultValue = 0.0f, .unit = Unit::semitones });
            set (Field::sweepTime,
                 { .minimum = 1.0f, .maximum = 2000.0f, .defaultValue = 50.0f, .unit = Unit::milliseconds, .midpoint = 100.0f });
            set (Field::filterOn, { .maximum = 1.0f, .unit = Unit::toggle });
            set (Field::filter, { .maximum = 2.0f, .unit = Unit::choice, .choices = filterTypes, .choiceIDs = filterTypeIDs });
            set (Field::cutoff,
                 { .minimum = 20.0f, .maximum = 20000.0f, .defaultValue = 1000.0f, .unit = Unit::hertz, .scale = Scale::logarithmic });
            set (Field::resonance, { .maximum = 1.0f, .defaultValue = 0.0f, .unit = Unit::percent });
            set (Field::velocity, { .maximum = 1.0f, .defaultValue = 1.0f, .unit = Unit::percent });
            set (Field::velocityToCutoff, { .minimum = 0.0f, .maximum = 48.0f, .defaultValue = 0.0f, .unit = Unit::semitones });
            set (Field::choke, { .maximum = 8.0f,
                                 .defaultValue = isHat (pad) ? (float) kitChokeGroup : 0.0f,
                                 .unit = Unit::choice,
                                 .choices = chokeGroups,
                                 .choiceIDs = chokeGroupIDs });
            set (Field::mute, { .maximum = 1.0f, .unit = Unit::toggle });
            set (Field::solo, { .maximum = 1.0f, .unit = Unit::toggle });
            set (Field::layerMode, { .maximum = 3.0f, .unit = Unit::choice, .choices = layerModes, .choiceIDs = layerModeIDs });

            for (int layer = 0; layer < DrumSampler::numLayers; ++layer)
                set ((Field) (Field::layer1Level + layer),
                     { .minimum = -48.0f, .maximum = 12.0f, .defaultValue = 0.0f, .unit = Unit::decibels });

            set (Field::cutItself, { .maximum = 1.0f, .unit = Unit::toggle });
        }

        made.set (DrumSampler::outputParameter, { .id = "output",
                                                  .name = words::parameters::output,
                                                  .minimum = -24.0f,
                                                  .maximum = 6.0f,
                                                  .defaultValue = 0.0f,
                                                  .unit = Unit::decibels });
        return made.make();
    }

    constexpr auto parameters = makeParameters();

    // "pad", a pad's note (without a 0 before it), then a field's ID; or the output's.
    int findByID (std::string_view id)
    {
        if (id == parameters[DrumSampler::outputParameter].id)
            return DrumSampler::outputParameter;

        if (! id.starts_with ("pad") || id.size() < 4 || id[3] < '0' || id[3] > '9'
            || (id[3] == '0' && id.size() > 4 && id[4] >= '0' && id[4] <= '9'))
            return -1;

        auto pad = 0;
        size_t at = 3;

        for (; at < id.size() && at < 6 && id[at] >= '0' && id[at] <= '9'; ++at)
            pad = pad * 10 + (id[at] - '0');

        if (pad >= numPads)
            return -1;

        const auto field = id.substr (at);

        for (int each = 0; each < fieldsPerPad; ++each)
            if (fieldIDs[each] == field)
                return DrumSampler::getParameterIndex (pad, (Field) each);

        return -1;
    }

    bool isSoloing (std::span<const float> values)
    {
        for (int pad = 0; pad < numPads; ++pad)
            if (isOn (values, DrumSampler::getParameterIndex (pad, Field::solo)))
                return true;

        return false;
    }

    bool isSilenced (std::span<const float> values, int pad, bool soloing)
    {
        return isOn (values, DrumSampler::getParameterIndex (pad, Field::mute))
               || (soloing && ! isOn (values, DrumSampler::getParameterIndex (pad, Field::solo)));
    }
} // namespace

const DeviceInfo DrumSampler::info { .typeID = typeID,
                                     .presetFolder = "Drum Sampler",
                                     .name = words::name,
                                     .kind = DeviceKind::instrument,
                                     .family = DeviceFamily::instrument,
                                     .parameters = parameters,
                                     .findByID = findByID };

const DrumSampler::Sound DrumSampler::noSound {};

DrumSampler::DrumSampler()
{
    std::array<int, (size_t) kitPads> kit;
    std::iota (kit.begin(), kit.end(), 0);
    auto sounds = getFactoryDrums (kit);

    for (size_t i = 0; i < kit.size(); ++i)
    {
        const auto pad = (size_t) kitFirstNote + i;
        playing[pad][0] = std::move (sounds[i]);
        current[pad][0] = playing[pad][0].get(); // no audio thread yet
    }

    for (auto& playhead : playheads)
        playhead.set (-1.0f);

    findLongestSound();
}

DrumSampler::~DrumSampler() = default;

std::shared_ptr<const DrumSampler::Sound> DrumSampler::getDefaultSound (int pad)
{
    return pad >= kitFirstNote && pad < kitFirstNote + kitPads ? getFactoryDrum (pad - kitFirstNote) : nullptr;
}

void DrumSampler::setSound (int pad, int layer, std::shared_ptr<const Sound> sound)
{
    if (! juce::isPositiveAndBelow (pad, numPads) || ! juce::isPositiveAndBelow (layer, numLayers))
        return;

    releaseUnused();
    auto& played = playing[(size_t) pad][(size_t) layer];
    given[(size_t) pad][(size_t) layer] = sound != nullptr;

    if (sound == nullptr && layer == 0)
        sound = getDefaultSound (pad);

    if (sound == played)
        return;

    // The one given before, if the audio thread never took it, goes at once: so that however many are given while the
    // sampler plays nothing (a muted track's), at most the one it took last and the newest wait for each layer. If it took
    // it, its hits fade out from the next block on, and a block under way may have begun new ones on it: the second clear
    // block from now has none (clearBlocks). No sound is given as a stand-in, so that what is pending is never nothing. A
    // block takes what is pending only once anyPending says so: so that one begun after the count is read takes the new
    // sound, both are set before it is (Retiring.h).
    const auto* waiting = pending[(size_t) pad][(size_t) layer].exchange (sound != nullptr ? sound.get() : &noSound);
    anyPending.store (true);

    if (waiting == nullptr)
        retired.retire (std::move (played), clearBlocks.load(), 2);

    played = std::move (sound);
    findLongestSound();
}

bool DrumSampler::hasOwnSound (int pad, int layer) const noexcept
{
    return juce::isPositiveAndBelow (pad, numPads) && juce::isPositiveAndBelow (layer, numLayers) && given[(size_t) pad][(size_t) layer];
}

void DrumSampler::audition (int pad, float hitVelocity)
{
    const auto scope = auditionFifo.write (1);

    if (scope.blockSize1 > 0)
        auditions[(size_t) scope.startIndex1] = { pad, hitVelocity, Clock::getMillisecondCounter() };
}

bool DrumSampler::isWaitingToPlay() const noexcept
{
    return auditionFifo.getNumReady() > 0;
}

void DrumSampler::prepare (double newSampleRate, int)
{
    sampleRate = newSampleRate;
    reset();
}

void DrumSampler::reset()
{
    for (auto& voice : voices)
        voice = Voice {};

    playingTail.store (0.0, std::memory_order_relaxed);
}

double DrumSampler::getTailSeconds() const
{
    // Its longest sound as given; or, while it plays hits that last longer (a sound tuned down plays longer, and its silences
    // with it: its runner would let it sleep in one, and lose what comes after), as long as those last.
    return std::max (longestSound.load (std::memory_order_relaxed), playingTail.load (std::memory_order_relaxed));
}

void DrumSampler::measurePlayingTail() noexcept
{
    // Each hit from its start to its sound's end at its slowest step from here: a Sweep from below speeds up to its pitch,
    // one from above slows down to it. Its runner sleeps once it has been silent for as long as this, and its silence began
    // after the hit did (its runner counts it again from each note): never while a hit still has some of its sound to play.
    auto longest = 0.0;

    for (const auto& voice : voices)
    {
        if (voice.pad < 0)
            continue;

        const auto slowest = voice.step * (voice.pitchOffset < 0.0 ? std::exp2 (voice.pitchOffset / 12.0) : 1.0);
        const auto left = std::max (0.0, (double) voice.audio->getNumSamples() - voice.position);
        longest = std::max (longest, (double) voice.played + left / std::max (slowest, 1.0e-6));
    }

    playingTail.store (longest / sampleRate, std::memory_order_relaxed);
}

void DrumSampler::findLongestSound()
{
    // The longest sound a pad plays, as given: what a hit rings for at the most. Worked out here, on the message thread,
    // which owns the sounds, rather than read where the audio thread asks for it.
    auto longest = 0.0;

    for (const auto& layers : playing)
        for (const auto& sound : layers)
        {
            if (sound == nullptr)
                continue;

            longest = std::max (longest, sound->audio.getNumSamples() / sound->sampleRate);

            for (const auto& softer : sound->softer)
                longest = std::max (longest, softer.getNumSamples() / sound->sampleRate);
        }

    longestSound.store (longest, std::memory_order_relaxed);
}

void DrumSampler::hit (int pad, float hitVelocity, std::span<const float> values)
{
    // Its layers that have a sound, in their order.
    std::array<int, numLayers> layers {};
    std::array<const Sound*, numLayers> layerSounds {};
    auto found = 0;

    for (int layer = 0; layer < numLayers; ++layer)
    {
        if (const auto* sound = current[(size_t) pad][(size_t) layer]; sound != nullptr && sound->audio.getNumSamples() > 0)
        {
            layers[(size_t) found] = layer;
            layerSounds[(size_t) found++] = sound;
        }
    }

    if (found == 0 || isSilenced (values, pad, isSoloing (values)))
        return;

    // Its choke group stops the others in it; and a pad that cuts itself stops its own earlier hits, as an 808 pad's should
    // (each of a drum machine's voices is one circuit, which a new hit starts again), where a ride's or a crash's ring on.
    const auto group = choice<int> (values, getParameterIndex (pad, Field::choke));
    const auto cutsItself = isOn (values, getParameterIndex (pad, Field::cutItself));

    for (auto& voice : voices)
        if (voice.pad >= 0
            && (voice.pad == pad ? cutsItself : group > 0 && choice<int> (values, getParameterIndex (voice.pad, Field::choke)) == group))
            voice.fadeStep = std::max (voice.fadeStep, (float) (1.0 / (fadeSeconds * sampleRate)));

    // Its layers share the hit as its mode says: all at once, or one of them.
    hitVelocity = std::clamp (hitVelocity, 0.0f, 1.0f);
    auto chosen = 0;

    switch (choice<LayerMode> (values, getParameterIndex (pad, Field::layerMode), (int) LayerMode::random + 1))
    {
        case LayerMode::stack:
            for (int each = 0; each < found; ++each)
                startVoice (pad, layers[(size_t) each], *layerSounds[(size_t) each], hitVelocity, values);

            padMeters[(size_t) pad].raise (hitVelocity);
            return;

        case LayerMode::velocity:
            chosen = std::min (found - 1, (int) (hitVelocity * (float) found));
            break;

        case LayerMode::roundRobin:
            chosen = nextLayer[(size_t) pad] % found;
            nextLayer[(size_t) pad] = (std::uint8_t) ((chosen + 1) % found);
            break;

        case LayerMode::random:
            chosen = (int) (random.nextInt() % (std::uint32_t) std::max (1, found - 1));

            if (found > 1 && chosen >= lastLayer[(size_t) pad] % found)
                ++chosen; // never the one before

            lastLayer[(size_t) pad] = (std::uint8_t) chosen;
            break;
    }

    startVoice (pad, layers[(size_t) chosen], *layerSounds[(size_t) chosen], hitVelocity, values);
    padMeters[(size_t) pad].raise (hitVelocity);
}

void DrumSampler::startVoice (int pad, int layer, const Sound& sound, float hitVelocity, std::span<const float> values)
{
    const auto at = [&values, pad] (Field field) { return values[(size_t) getParameterIndex (pad, field)]; };

    // A free voice, or else one to take (VoiceRules), whose sound fades out from a copy of it over a few milliseconds, so that
    // the longest sound, taken once every voice sounds, stops without a click (a cut dead at its level otherwise).
    auto& voice = voices.find();

    if (voice.pad >= 0)
        voices.take (voice, (float) (1.0 / (stealFadeSeconds * sampleRate)));

    const auto toSamples = [this] (float milliseconds) { return (int) std::lround ((double) milliseconds * 0.001 * sampleRate); };

    voice.pad = pad;
    voice.layer = layer;
    voice.sound = &sound;
    voice.audio = &sound.getHit (hitVelocity);
    voice.velocity = hitVelocity;
    voice.reversed = isOn (values, getParameterIndex (pad, Field::reverse));
    voice.position = std::floor ((double) at (Field::start) * voice.audio->getNumSamples());
    voice.step = sound.sampleRate / sampleRate * std::exp2 (((double) at (Field::tune) + at (Field::fine) / 100.0) / 12.0);
    voice.played = 0;
    voice.attackSamples = toSamples (at (Field::attack));
    voice.holdSamples = at (Field::hold) >= wholeSound ? std::numeric_limits<int>::max() / 2 : toSamples (at (Field::hold));
    voice.decayStep = (float) std::exp (std::log ((double) silent) / std::max (1.0, (double) at (Field::decay) * 0.001 * sampleRate));
    voice.level = 1.0f;
    voice.decaying = false;
    voice.released = false;
    voice.fade = 1.0f;
    voice.fadeStep = 0.0f;
    voice.pitchOffset = at (Field::sweep);
    voice.pitchFall = std::exp (-1.0 / std::max (1.0, (double) at (Field::sweepTime) * 0.001 * sampleRate));

    voice.filtering = false;
    voice.filters = {};
    applyValues (voice, values);
    voices.stamp (voice);
}

void DrumSampler::applyValues (Voice& voice, std::span<const float> values)
{
    const auto at = [&values, &voice] (Field field) { return values[(size_t) getParameterIndex (voice.pad, field)]; };

    // Its level and its layer's, as much quieter as its velocity is softer as the pad's velocity says, and its pan.
    const auto gain = dsp::decibelsToGain (at (Field::level) + at ((Field) (Field::layer1Level + voice.layer)))
                      * (1.0f - at (Field::velocity) * (1.0f - voice.velocity));
    const auto panning = at (Field::pan);
    voice.gainLeft = gain * std::min (1.0f, 1.0f - panning);
    voice.gainRight = gain * std::min (1.0f, 1.0f + panning);

    // Its filter, its cutoff closed by as many semitones as velocity takes off it; a filter switched on as it plays starts
    // from silence.
    const auto filtering = isOn (values, getParameterIndex (voice.pad, Field::filterOn));
    const auto type = choice<FilterType> (values, getParameterIndex (voice.pad, Field::filter), (int) FilterType::bandPass + 1);

    if (filtering != voice.filtering || type != voice.filterType)
    {
        voice.filtering = filtering;
        voice.filterType = type;
        voice.filters = {};
    }

    if (! filtering)
        return;

    const auto closed = (double) at (Field::velocityToCutoff) * (1.0 - voice.velocity);
    const auto hertz = std::clamp ((double) at (Field::cutoff) * std::exp2 (-closed / 12.0), 20.0, 0.45 * sampleRate);
    auto& c = voice.coefficients;
    c.g = (float) std::tan (juce::MathConstants<double>::pi * hertz / sampleRate);
    c.k = 2.0f - 1.9f * at (Field::resonance); // 1 / Q, from 0.5 to 10
    c.a1 = 1.0f / (1.0f + c.g * (c.g + c.k));
    c.a2 = c.g * c.a1;
    c.a3 = c.g * c.a2;
}

void DrumSampler::release (int pad)
{
    // A gated pad's note ended: its hits decay from where they are.
    for (auto& voice : voices)
    {
        if (voice.pad == pad && ! voice.released)
        {
            voice.released = true;
            voice.decaying = true;
        }
    }
}

void DrumSampler::follow (std::span<const float> values)
{
    const auto soloing = isSoloing (values);

    for (auto& voice : voices)
    {
        if (voice.pad < 0)
            continue;

        if (isSilenced (values, voice.pad, soloing))
            voice.fadeStep = std::max (voice.fadeStep, (float) (1.0 / (fadeSeconds * sampleRate)));

        applyValues (voice, values);
    }
}

void DrumSampler::render (float* left, float* right, int numSamples, std::span<const PartOutput> outputs, int outputStart)
{
    for (auto& voice : voices)
    {
        if (voice.pad < 0)
            continue;

        // A pad on a channel of its own plays into its output, the others into the sampler's channels.
        auto* intoLeft = left;
        auto* intoRight = right;

        for (const auto& output : outputs)
        {
            if (output.part == voice.pad)
            {
                intoLeft = output.channels[0] + outputStart;
                intoRight = output.channels[1] + outputStart;
                break;
            }
        }

        const auto& audio = *voice.audio;
        const auto frames = audio.getNumSamples();
        const auto* first = audio.getReadPointer (0);
        const auto* second = audio.getReadPointer (std::min (1, audio.getNumChannels() - 1));

        for (int i = 0; i < numSamples; ++i)
        {
            if (voice.position >= frames || voice.fade <= 0.0f)
            {
                voice.pad = -1;
                break;
            }

            // Its attack, then its hold at full level, then its decay (a gated hit's from its note's end, even in its attack);
            // and a choke's fade.
            if (! voice.decaying)
            {
                voice.level = voice.played < voice.attackSamples ? (float) voice.played / (float) voice.attackSamples : 1.0f;
                voice.decaying = voice.played >= voice.attackSamples + voice.holdSamples;
            }

            if (voice.decaying)
            {
                voice.level *= voice.decayStep;

                if (voice.level < silent)
                {
                    voice.pad = -1;
                    break;
                }
            }

            const auto envelope = voice.level * voice.fade;

            // Swept from above (or below) its pitch back to it.
            auto step = voice.step;

            if (! juce::exactlyEqual (voice.pitchOffset, 0.0))
            {
                step *= std::exp2 (voice.pitchOffset / 12.0);
                voice.pitchOffset = std::abs (voice.pitchOffset) < 0.001 ? 0.0 : voice.pitchOffset * voice.pitchFall;
            }

            // At its own rate and untuned, its samples as they are, forwards or back; otherwise read between them by a windowed
            // sinc.
            auto sampleLeft = 0.0f, sampleRight = 0.0f;
            const auto at = voice.reversed ? frames - 1 - voice.position : voice.position;

            if (juce::exactlyEqual (step, 1.0))
            {
                const auto index = (int) at;
                sampleLeft = first[index];
                sampleRight = second[index];
            }
            else
            {
                reader.read (first, second, frames, at, step, sampleLeft, sampleRight);
            }

            // Its filter (dsp/Filters.h), each side through its own.
            if (voice.filtering)
            {
                const auto throughFilter = [&voice] (float in, size_t side)
                {
                    const auto out = voice.filters[side].processAll (in, voice.coefficients);

                    if (voice.filterType == FilterType::lowPass)
                        return out.low;

                    if (voice.filterType == FilterType::bandPass)
                        return voice.coefficients.k * out.band; // as loud as it was in its middle, however resonant

                    return out.high;
                };

                sampleLeft = throughFilter (sampleLeft, 0);
                sampleRight = throughFilter (sampleRight, 1);
            }

            intoLeft[i] += sampleLeft * voice.gainLeft * envelope;

            if (intoRight != nullptr)
                intoRight[i] += sampleRight * voice.gainRight * envelope;

            voice.position += step;
            voice.fade -= voice.fadeStep;
            ++voice.played;
        }
    }
}

Played DrumSampler::process (const ProcessContext& block)
{
    const juce::ScopedNoDenormals noDenormals;
    const auto& values = block.parameters;

    if (block.numChannels == 0)
        return { .tailSeconds = getTailSeconds() };

    // The sounds given since the last block, if any were: each layer plays its own from now.
    if (anyPending.exchange (false))
        for (size_t pad = 0; pad < (size_t) numPads; ++pad)
            for (size_t layer = 0; layer < (size_t) numLayers; ++layer)
                if (const auto* taken = pending[pad][layer].exchange (nullptr); taken != nullptr)
                    current[pad][layer] = taken != &noSound ? taken : nullptr;

    // A hit of a sound swapped out fades out, as a voice taken for another does, reading it meanwhile: the sound outlives it
    // (clearBlocks). The others follow their pads' values as they are now (automation, a knob turned); those of pads muted,
    // or left out by a solo, fade.
    for (auto& voice : voices)
        if (voice.pad >= 0 && current[(size_t) voice.pad][(size_t) voice.layer] != voice.sound)
            voice.fadeStep = std::max (voice.fadeStep, (float) (1.0 / (stealFadeSeconds * sampleRate)));

    follow (values);

    // Pads the editor played, unless one waited too long for a block, as while the sampler was off.
    const auto now = Clock::getMillisecondCounter();
    const auto playAudition = [this, now, &values] (const Audition& waiting)
    {
        if (juce::isPositiveAndBelow (waiting.pad, numPads) && (int) (now - waiting.playedAt) <= longestAuditionWait)
            hit (waiting.pad, waiting.velocity, values);
    };
    const auto scope = auditionFifo.read (auditionFifo.getNumReady());

    for (int i = 0; i < scope.blockSize1; ++i)
        playAudition (auditions[(size_t) (scope.startIndex1 + i)]);

    for (int i = 0; i < scope.blockSize2; ++i)
        playAudition (auditions[(size_t) (scope.startIndex2 + i)]);

    auto* left = block.channels[0];
    auto* right = block.numChannels > 1 ? block.channels[1] : nullptr;
    size_t next = 0;

    // A stretch at a time, between the notes; a one-shot plays on whole whatever its note, a gated pad decays at its end.
    for (int done = 0; done < block.numSamples;)
    {
        for (; next < block.events.size() && block.events[next].sample <= done; ++next)
        {
            const auto& event = block.events[next];
            const auto pad = event.number - firstNote;

            const auto isNoteOn = event.type == NoteEvent::Type::noteOn || event.type == NoteEvent::Type::portamentoOn;

            if (isNoteOn && juce::isPositiveAndBelow (pad, numPads))
                hit (pad, event.value, values);

            if (event.type == NoteEvent::Type::noteOff && juce::isPositiveAndBelow (pad, numPads)
                && choice<Mode> (values, getParameterIndex (pad, Field::mode)) == Mode::gate)
                release (pad);

            // Every note lets go (Processor.h): a gated pad decays as at its note's end, which Stop and a jump send no note-off
            // for. Playback stopped, hits that had only just begun fade out too, so that nothing the song began just before
            // Stop sounds after it (the loop's first hits, when Stop came as it went round). Older one-shots ring on.
            if (event.type == NoteEvent::Type::allNotesOff)
            {
                for (auto& voice : voices)
                    if (voice.pad >= 0 && choice<Mode> (values, getParameterIndex (voice.pad, Field::mode)) == Mode::gate)
                        voice.released = voice.decaying = true;

                if (! block.isPlaying)
                    for (auto& voice : voices)
                        if (voice.pad >= 0 && voice.played < justBegunSeconds * sampleRate)
                            voice.fadeStep = std::max (voice.fadeStep, (float) (1.0 / (fadeSeconds * sampleRate)));
            }
        }

        const auto until = next < block.events.size() ? std::min (block.numSamples, block.events[next].sample) : block.numSamples;
        render (left + done, right != nullptr ? right + done : nullptr, until - done, block.partOutputs, block.outputOffset + done);
        done = until;
    }

    measurePlayingTail();

    // The output's level, over the whole block.
    const auto output = dsp::decibelsToGain (values[outputParameter]);

    if (! juce::exactlyEqual (output, 1.0f))
        for (int channel = 0; channel < std::min (block.numChannels, 2); ++channel)
            juce::FloatVectorOperations::multiply (block.channels[channel], output, block.numSamples);

    // Where each pad's newest hit is, for the editor, which draws the hard hit: a softer one, of another length, runs along it
    // at its own pace.
    std::array<const Voice*, numPads> newest {};

    for (const auto& voice : voices)
        if (voice.pad >= 0 && (newest[(size_t) voice.pad] == nullptr || voice.started > newest[(size_t) voice.pad]->started))
            newest[(size_t) voice.pad] = &voice;

    for (size_t pad = 0; pad < numPads; ++pad)
    {
        const auto* voice = newest[pad];
        const auto frames = voice != nullptr ? voice->sound->audio.getNumSamples() : 0;
        playheads[pad].set (frames > 0 ? (float) std::min (1.0, voice->position / frames) : -1.0f);
    }

    // Whether no hit plays any sound but its layer's own as the block began: what was swapped out before it began can go once it
    // ends (clearBlocks).
    auto clear = true;

    for (const auto& voice : voices)
        if (voice.pad >= 0 && current[(size_t) voice.pad][(size_t) voice.layer] != voice.sound)
            clear = false;

    if (clear)
        clearBlocks.fetch_add (1);

    return { .tailSeconds = getTailSeconds() };
}
} // namespace phazite::devices
