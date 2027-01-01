// SPDX-License-Identifier: AGPL-3.0-or-later
#include "DrumRecipe.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace phazite::devices::drums
{
namespace
{
    constexpr double pi = juce::MathConstants<double>::pi;
    constexpr float peakLevel = 0.501187f; // -6 dB
    constexpr double fadeShare = 0.3;      // of a sound, at its end
    constexpr double ringTaus = 2.302585;  // how many time constants a decay takes to fall by 20 dB: ln 10

    // A trait's value from 0 to 1.
    double share (const DrumRecipe& recipe, Trait trait)
    {
        return (double) recipe.get (trait) / traitMost;
    }

    // A trait as a value between two, in equal steps, or in equal ratios, as pitches and lengths are heard.
    double evenly (const DrumRecipe& recipe, Trait trait, double from, double to)
    {
        return from + (to - from) * share (recipe, trait);
    }

    double byRatio (const DrumRecipe& recipe, Trait trait, double from, double to)
    {
        return from * std::pow (to / from, share (recipe, trait));
    }

    double noteToHz (double note)
    {
        return 440.0 * std::pow (2.0, (note - 69.0) / 12.0);
    }

    double pitchBetween (const DrumRecipe& recipe, double leastNote, double mostNote)
    {
        return noteToHz (evenly (recipe, Trait::pitch, leastNote, mostNote));
    }

    double getTunedHz (const DrumRecipe& recipe)
    {
        const auto span = getNoteSpan (recipe.kind).value_or (NoteSpan { 48, 60 });
        return pitchBetween (recipe, span.least, span.most);
    }

    // The decay's time constant, by the kind.
    double getDecaySeconds (const DrumRecipe& recipe)
    {
        const auto between = [&recipe] (double from, double to) { return byRatio (recipe, Trait::length, from, to); };

        switch (recipe.kind)
        {
            case DrumKind::kick:
                return between (0.05, 0.42);
            case DrumKind::bass808:
                return between (0.2, 0.7);
            case DrumKind::snare:
                return between (0.035, 0.28);
            case DrumKind::clap:
                return between (0.04, 0.35);
            case DrumKind::closedHat:
                return between (0.012, 0.08);
            case DrumKind::openHat:
                return between (0.12, 0.6);
            case DrumKind::tom:
                return between (0.09, 0.5);
            case DrumKind::rim:
                return between (0.005, 0.04);
            case DrumKind::percussion:
                return between (0.02, 0.35);
        }

        return 0.1;
    }

    // Long enough for a decay to be 30 dB down before the fade begins.
    double getLength (double decaySeconds)
    {
        return (1.5 * ringTaus * decaySeconds + 0.01) / (1.0 - fadeShare);
    }

    // The noise's own streams of a recipe's seed are the drums' (DrumSynthesis.cpp: 0 to 2); what a kind draws besides
    // comes from this one.
    constexpr int ownStream = 9;

    // A number between two, one of 1001 in equal steps.
    double drawBetween (dsp::Random& random, double from, double to)
    {
        return from + (to - from) * (double) (random.nextInt() % 1001u) / 1000.0;
    }

    //==============================================================================
    Sound makeKickOf (const DrumRecipe& recipe, double rate)
    {
        const auto hz = getTunedHz (recipe);
        const auto decay = getDecaySeconds (recipe);

        return makeKick (rate, { .startHz = hz * byRatio (recipe, Trait::bend, 1.5, 9.0),
                                 .endHz = hz,
                                 .pitchSeconds = evenly (recipe, Trait::bend, 0.012, 0.035),
                                 .decaySeconds = decay,
                                 .click = share (recipe, Trait::attack),
                                 .clickHz = byRatio (recipe, Trait::tone, 700.0, 5500.0),
                                 .noise = 0.35 * share (recipe, Trait::noise),
                                 .noiseHz = byRatio (recipe, Trait::tone, 1200.0, 7000.0),
                                 .noiseSeconds = std::min (0.05, decay),
                                 .length = getLength (decay),
                                 .drive = evenly (recipe, Trait::drive, 0.8, 5.0),
                                 .seed = recipe.seed });
    }

    Sound make808 (const DrumRecipe& recipe, double rate)
    {
        const auto hz = getTunedHz (recipe);
        const auto decay = getDecaySeconds (recipe);

        return makeKick (rate, { .startHz = hz * byRatio (recipe, Trait::bend, 1.0, 5.0),
                                 .endHz = hz,
                                 .pitchSeconds = evenly (recipe, Trait::bend, 0.01, 0.06),
                                 .attackSeconds = 0.001,
                                 .decaySeconds = decay,
                                 .click = 0.6 * share (recipe, Trait::attack),
                                 .clickHz = byRatio (recipe, Trait::tone, 500.0, 4000.0),
                                 .noise = 0.15 * share (recipe, Trait::noise),
                                 .noiseHz = byRatio (recipe, Trait::tone, 800.0, 5000.0),
                                 .length = getLength (decay),
                                 .drive = evenly (recipe, Trait::drive, 0.6, 6.0),
                                 .seed = recipe.seed });
    }

    Sound makeTomOf (const DrumRecipe& recipe, double rate)
    {
        const auto hz = getTunedHz (recipe);
        const auto decay = getDecaySeconds (recipe);

        return makeKick (rate, { .startHz = hz * byRatio (recipe, Trait::bend, 1.05, 2.6),
                                 .endHz = hz,
                                 .pitchSeconds = evenly (recipe, Trait::bend, 0.03, 0.1),
                                 .decaySeconds = decay,
                                 .click = 0.8 * share (recipe, Trait::attack),
                                 .clickHz = byRatio (recipe, Trait::tone, 800.0, 5000.0),
                                 .noise = 0.4 * share (recipe, Trait::noise),
                                 .noiseHz = byRatio (recipe, Trait::tone, 1000.0, 6000.0),
                                 .noiseSeconds = 0.6 * decay,
                                 .length = getLength (decay),
                                 .drive = evenly (recipe, Trait::drive, 0.7, 4.0),
                                 .seed = recipe.seed });
    }

    // The shell's two tones as modes, which can fall in pitch as they are hit, and the stick as a third far above them.
    Sound makeSnareOf (const DrumRecipe& recipe, double rate)
    {
        auto random = makeRandom (recipe.seed, ownStream);
        const auto hz = pitchBetween (recipe, 48.0, 64.0);
        const auto decay = getDecaySeconds (recipe);
        const auto shell = std::max (0.03, 0.6 * decay);
        const auto bend = evenly (recipe, Trait::bend, 1.0, 2.4);
        const auto snares = evenly (recipe, Trait::noise, 0.12, 1.0);

        return makeSnare (
            rate,
            { .snaresSeconds = decay,
              .snaresLevel = snares,
              .snaresLowCut = byRatio (recipe, Trait::tone, 400.0, 2400.0),
              .snaresHighCut = byRatio (recipe, Trait::tone, 4000.0, 15000.0),
              .length = getLength (decay),
              .drive = evenly (recipe, Trait::drive, 0.8, 4.5),
              .seed = recipe.seed,
              .lowLevel = 0.0,
              .highLevel = 0.0,
              .modes = {
                  { .hz = hz, .tau = shell, .bend = bend, .bendTau = 0.012, .level = 0.65 },
                  { .hz = hz * drawBetween (random, 1.5, 1.95), .tau = 0.65 * shell, .bend = bend, .bendTau = 0.012, .level = 0.4 },
                  { .hz = byRatio (recipe, Trait::tone, 1400.0, 4500.0), .tau = 0.002, .level = 0.7 * share (recipe, Trait::attack) } } });
    }

    Sound makeClapOf (const DrumRecipe& recipe, double rate)
    {
        auto random = makeRandom (recipe.seed, ownStream);
        const auto decay = getDecaySeconds (recipe);

        return makeClap (rate, { .centreHz = byRatio (recipe, Trait::tone, 700.0, 2200.0),
                                 .q = drawBetween (random, 0.8, 1.8),
                                 .lowCut = byRatio (recipe, Trait::tone, 250.0, 900.0),
                                 .spread = drawBetween (random, 0.7, 1.4),
                                 .tailSeconds = decay,
                                 .length = getLength (decay) + 0.06, // its hands strike within the first 60 ms
                                 .seed = recipe.seed,
                                 .tailLevel = evenly (recipe, Trait::attack, 1.0, 0.3),
                                 .strikes = 3 + (int) (random.nextInt() % 4u) });
    }

    Sound makeHatOf (const DrumRecipe& recipe, double rate)
    {
        const auto decay = getDecaySeconds (recipe);

        return makeHat (rate, { .decaySeconds = decay,
                                .length = getLength (decay),
                                .noise = evenly (recipe, Trait::noise, 0.02, 1.2),
                                .centreHz = byRatio (recipe, Trait::tone, 4500.0, 12000.0),
                                .lowCut = byRatio (recipe, Trait::tone, 2500.0, 8500.0),
                                .pitch = byRatio (recipe, Trait::pitch, 0.6, 1.9),
                                .seed = recipe.seed });
    }

    Sound makeRimOf (const DrumRecipe& recipe, double rate)
    {
        auto random = makeRandom (recipe.seed, ownStream);
        const auto hz = pitchBetween (recipe, 67.0, 91.0);
        const auto decay = getDecaySeconds (recipe);

        return makeStruck (rate, { .partials = { { .hz = hz, .tau = decay, .level = 0.7 },
                                                 { .hz = hz * drawBetween (random, 1.4, 2.4), .tau = 0.7 * decay, .level = 0.45 } },
                                   .click = evenly (recipe, Trait::attack, 0.1, 1.0),
                                   .clickHz = byRatio (recipe, Trait::tone, 1800.0, 9000.0),
                                   .clickSeconds = 0.003,
                                   .length = getLength (decay),
                                   .seed = recipe.seed });
    }

    // Anything else that is struck, from a wooden block to a bell or a shaker: a few partials the seed spaces, brighter ones
    // louder the brighter it is, and a breath of noise as long as its noise trait says.
    Sound makePercussionOf (const DrumRecipe& recipe, double rate)
    {
        auto random = makeRandom (recipe.seed, ownStream);
        const auto hz = pitchBetween (recipe, 55.0, 91.0);
        const auto decay = getDecaySeconds (recipe);
        const auto bend = evenly (recipe, Trait::bend, 1.0, 1.8);
        const auto brightness = evenly (recipe, Trait::tone, 0.25, 0.95); // each partial's level against the one below it
        StruckShape shape { .click = evenly (recipe, Trait::attack, 0.05, 0.8) + 0.5 * share (recipe, Trait::noise),
                            .clickHz = byRatio (recipe, Trait::tone, 1500.0, 9500.0),
                            .clickSeconds = byRatio (recipe, Trait::noise, 0.003, 0.09),
                            .length = getLength (std::max (decay, byRatio (recipe, Trait::noise, 0.003, 0.09))),
                            .seed = recipe.seed };
        const auto numPartials = 2 + (int) (random.nextInt() % 4u);
        const auto body = evenly (recipe, Trait::noise, 0.8, 0.2);
        auto ratio = 1.0, level = 1.0;

        for (int i = 0; i < numPartials; ++i)
        {
            shape.partials.push_back ({ .hz = std::min (hz * ratio, 0.4 * rate),
                                        .tau = decay / (1.0 + 0.5 * i),
                                        .bend = bend,
                                        .bendTau = 0.015,
                                        .level = body * level });
            ratio *= drawBetween (random, 1.25, 2.1);
            level *= brightness;
        }

        return makeStruck (rate, shape);
    }

    Sound makeDrum (const DrumRecipe& recipe, double rate)
    {
        switch (recipe.kind)
        {
            case DrumKind::kick:
                return makeKickOf (recipe, rate);
            case DrumKind::bass808:
                return make808 (recipe, rate);
            case DrumKind::snare:
                return makeSnareOf (recipe, rate);
            case DrumKind::clap:
                return makeClapOf (recipe, rate);
            case DrumKind::closedHat:
            case DrumKind::openHat:
                return makeHatOf (recipe, rate);
            case DrumKind::tom:
                return makeTomOf (recipe, rate);
            case DrumKind::rim:
                return makeRimOf (recipe, rate);
            case DrumKind::percussion:
                return makePercussionOf (recipe, rate);
        }

        return {};
    }

    // Whether a kind's drum has no drive of its own in DrumSynthesis.h, or none for the whole sound: saturated here.
    bool isDrivenAfterwards (DrumKind kind)
    {
        return kind == DrumKind::clap || kind == DrumKind::closedHat || kind == DrumKind::openHat || kind == DrumKind::rim
               || kind == DrumKind::percussion;
    }

    void setPeak (Sound& sound, float peak)
    {
        if (const auto magnitude = sound.getMagnitude (0, sound.getNumSamples()); magnitude > 0.0f)
            sound.applyGain (peak / magnitude);
    }

    void saturate (Sound& sound, double drive)
    {
        setPeak (sound, 1.0f);

        for (int channel = 0; channel < sound.getNumChannels(); ++channel)
            for (int i = 0; i < sound.getNumSamples(); ++i)
                sound.setSample (channel, i, softClip (sound.getSample (channel, i), drive));
    }

    // Down to nothing over its last part, a half cosine, so that it stops without a click.
    void fadeOut (Sound& sound)
    {
        const auto length = sound.getNumSamples();
        const auto fade = std::clamp ((int) (fadeShare * length), 0, length);

        for (int i = 0; i < fade; ++i)
        {
            const auto gain = (float) (0.5 * (1.0 + std::cos (pi * (i + 1) / fade)));

            for (int channel = 0; channel < sound.getNumChannels(); ++channel)
                sound.setSample (channel, length - fade + i, sound.getSample (channel, length - fade + i) * gain);
        }
    }
} // namespace

//==============================================================================
int DrumRecipe::get (Trait trait) const noexcept
{
    return traits[(std::size_t) trait];
}

void DrumRecipe::set (Trait trait, int value) noexcept
{
    traits[(std::size_t) trait] = std::clamp (value, 0, traitMost);
}

std::string_view getDrumKindID (DrumKind kind)
{
    // not user text in the block below: the names recipes are written with
    switch (kind)
    {
        case DrumKind::kick:
            return "kick";
        case DrumKind::bass808:
            return "808";
        case DrumKind::snare:
            return "snare";
        case DrumKind::clap:
            return "clap";
        case DrumKind::closedHat:
            return "closedHat";
        case DrumKind::openHat:
            return "openHat";
        case DrumKind::tom:
            return "tom";
        case DrumKind::rim:
            return "rim";
        case DrumKind::percussion:
            return "percussion";
    }

    return {};
}

std::optional<DrumKind> findDrumKind (std::string_view id)
{
    for (const auto kind : allDrumKinds)
        if (getDrumKindID (kind) == id)
            return kind;

    return std::nullopt;
}

std::string_view getTraitID (Trait trait)
{
    // not user text in the block below: the names recipes are written with
    switch (trait)
    {
        case Trait::pitch:
            return "pitch";
        case Trait::bend:
            return "bend";
        case Trait::length:
            return "length";
        case Trait::attack:
            return "attack";
        case Trait::noise:
            return "noise";
        case Trait::tone:
            return "tone";
        case Trait::drive:
            return "drive";
        case Trait::grit:
            return "grit";
    }

    return {};
}

bool usesTrait (DrumKind kind, Trait trait)
{
    switch (kind)
    {
        case DrumKind::clap:
            return trait != Trait::pitch && trait != Trait::bend && trait != Trait::noise;
        case DrumKind::closedHat:
        case DrumKind::openHat:
            return trait != Trait::bend && trait != Trait::attack;
        case DrumKind::rim:
            return trait != Trait::bend && trait != Trait::noise;
        case DrumKind::kick:
        case DrumKind::bass808:
        case DrumKind::snare:
        case DrumKind::tom:
        case DrumKind::percussion:
            break;
    }

    return true;
}

std::optional<NoteSpan> getNoteSpan (DrumKind kind)
{
    switch (kind)
    {
        case DrumKind::kick:
            return NoteSpan { 28, 40 }; // 41 to 82 Hz
        case DrumKind::bass808:
            return NoteSpan { 24, 36 }; // 33 to 65 Hz
        case DrumKind::tom:
            return NoteSpan { 41, 57 }; // 87 to 220 Hz
        case DrumKind::snare:
        case DrumKind::clap:
        case DrumKind::closedHat:
        case DrumKind::openHat:
        case DrumKind::rim:
        case DrumKind::percussion:
            break;
    }

    return std::nullopt;
}

double getRingSeconds (const DrumRecipe& recipe)
{
    return ringTaus * getDecaySeconds (recipe);
}

Sound makeSound (const DrumRecipe& recipe, double sampleRate)
{
    auto sound = makeDrum (recipe, sampleRate);

    if (isDrivenAfterwards (recipe.kind) && recipe.get (Trait::drive) > 0)
        saturate (sound, evenly (recipe, Trait::drive, 0.3, 5.0));

    if (recipe.get (Trait::grit) > 0)
    {
        setPeak (sound, 1.0f); // so that its steps are as coarse against it whatever its level
        makeDusty (sound, sampleRate,
                   { .heldRate = std::min (byRatio (recipe, Trait::grit, 40000.0, 7000.0), sampleRate),
                     .bits = 14 - (int) std::lround (8.0 * share (recipe, Trait::grit)),
                     .cutoffHz = std::min (byRatio (recipe, Trait::grit, 16000.0, 4500.0), 0.45 * sampleRate),
                     .drive = evenly (recipe, Trait::grit, 1.0, 2.0) });
    }

    fadeOut (sound);
    setPeak (sound, peakLevel);
    return sound;
}

//==============================================================================
DrumMeasures measureSound (const Sound& sound, double sampleRate)
{
    DrumMeasures measures;
    const auto numSamples = sound.getNumSamples();
    const auto peak = sound.getMagnitude (0, numSamples);

    if (sound.getNumChannels() == 0 || numSamples == 0 || ! (peak > 0.0f))
        return measures;

    const auto* samples = sound.getReadPointer (0);
    const auto window = std::max (1, (int) std::lround (0.05 * sampleRate));
    auto inWindow = 0.0, loudest = 0.0, squares = 0.0, steps = 0.0;
    auto last = 0;

    for (int i = 0; i < numSamples; ++i)
    {
        const auto x = (double) samples[i];
        const auto step = i > 0 ? x - (double) samples[i - 1] : x;
        squares += x * x;
        steps += step * step;
        inWindow += x * x;

        if (i >= window)
            inWindow -= (double) samples[i - window] * (double) samples[i - window];

        loudest = std::max (loudest, inWindow);

        if (std::abs (samples[i]) > 0.01f * peak)
            last = i;
    }

    measures.loudness = 10.0 * std::log10 (std::max (loudest / window, 1.0e-12));
    measures.seconds = last / sampleRate;

    // A sine of f changes from one sample to the next by 2 sin (pi f / rate) times its level.
    measures.brightness = sampleRate / pi * std::asin (std::min (1.0, 0.5 * std::sqrt (steps / squares)));
    return measures;
}

bool isWeak (DrumKind kind, const DrumMeasures& measures)
{
    // The least loudness, the least length, and the brightness between which it is still heard as its kind.
    struct Bounds
    {
        double loudness = -40.0, seconds = 0.0, dullest = 0.0, brightest = 24000.0;
    };

    const auto bounds = [kind]() -> Bounds
    {
        switch (kind)
        {
            case DrumKind::kick:
                return { -22.0, 0.05, 0.0, 3000.0 };
            case DrumKind::bass808:
                return { -20.0, 0.2, 0.0, 1500.0 };
            case DrumKind::snare:
                return { -27.0, 0.05, 150.0, 12000.0 };
            case DrumKind::clap:
                return { -30.0, 0.05, 500.0, 12000.0 };
            case DrumKind::closedHat:
                return { -36.0, 0.015, 2000.0, 24000.0 };
            case DrumKind::openHat:
                return { -30.0, 0.1, 2000.0, 24000.0 };
            case DrumKind::tom:
                return { -22.0, 0.08, 0.0, 3000.0 };
            case DrumKind::rim:
                return { -40.0, 0.006, 300.0, 15000.0 };
            case DrumKind::percussion:
                return { -36.0, 0.015, 150.0, 18000.0 };
        }

        return {};
    }();

    return ! std::isfinite (measures.brightness) || measures.loudness < bounds.loudness || measures.seconds < bounds.seconds
           || measures.brightness < bounds.dullest || measures.brightness > bounds.brightest;
}
} // namespace phazite::devices::drums
