// SPDX-License-Identifier: AGPL-3.0-or-later
#include "Synthesis.h"

#include "devices/drums/DrumSynthesis.h"
#include "devices/drums/FactoryDrums.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <map>
#include <type_traits>
#include <utility>
#include <vector>

namespace phazite::soundkit
{
namespace drums = devices::drums;

namespace
{
    constexpr double twoPi = juce::MathConstants<double>::twoPi;

    bool isNumber (const juce::var& value)
    {
        return value.isInt() || value.isInt64() || value.isDouble();
    }

    // A drum's shape from a recipe: each of its numbers by the name it has in the shape, those left out as the shape has
    // them.
    template <typename Shape, size_t numFields>
    Shape readShape (const juce::var& synth, const std::pair<const char*, double Shape::*> (&fields)[numFields])
    {
        Shape shape;

        for (const auto& property : synth.getDynamicObject()->getProperties())
        {
            const auto name = property.name.toString();

            if (name == "type" || name == "seed" || (name == "strikes" && std::is_same_v<Shape, drums::ClapShape>) )
                continue;

            const auto field = std::find_if (std::begin (fields), std::end (fields), [&name] (const auto& f) { return name == f.first; });

            if (field == std::end (fields) || ! isNumber (property.value))
                fail ("No number \"" + name + "\" in a " + synth["type"].toString());

            shape.*(field->second) = (double) property.value;
        }

        shape.seed = (int) getNumber (synth, "seed", shape.seed);
        return shape;
    }

    // The loudness of what grows, dies or swells over its length, by a name: from 0 to 1 at each place from 0 to 1.
    std::function<double (double)> getCourse (const juce::var& synth)
    {
        static const std::map<juce::String, std::function<double (double)>> courses {
            { "rise", [] (double p) { return p * p; } },
            { "fall", [] (double p) { return (1.0 - p) * (1.0 - p); } },
            { "swell", [] (double p) { return std::sin (juce::MathConstants<double>::pi * p); } },
        };

        const auto course = courses.find (synth["course"].toString());

        if (course == courses.end())
            fail ("A \"course\" is \"rise\", \"fall\" or \"swell\": " + juce::JSON::toString (synth, true));

        return course->second;
    }

    double glide (double from, double to, double position)
    {
        return from * std::pow (to / from, position);
    }

    // Noise of its own on each side, through a resonant low-pass and a high-pass that move from one frequency to another.
    Buffer makeSweep (const juce::var& synth)
    {
        checkNames (synth, { "type", "bars", "bpm", "fromHz", "toHz", "lowFromHz", "lowToHz", "resonance", "course", "seed" });
        const auto course = getCourse (synth);
        const auto fromHz = getNumber (synth, "fromHz"), toHz = getNumber (synth, "toHz"), resonance = getNumber (synth, "resonance", 1.0);
        const auto lowFrom = getNumber (synth, "lowFromHz", 60.0), lowTo = getNumber (synth, "lowToHz", 60.0);
        auto sound = makeSilence (toSamples (barsToSeconds (getAtLeast (synth, "bars", 0.01, 0.0), getBpm (synth))));

        for (int channel = 0; channel < 2; ++channel)
        {
            auto random = drums::makeRandom ((int) getNumber (synth, "seed", 5), channel);
            std::array<juce::IIRFilter, 3> filters; // the low-pass twice, so that its edge is heard to move, and the high-pass

            for (int i = 0; i < sound.getNumSamples(); ++i)
            {
                const auto position = i / (double) sound.getNumSamples();

                if (i % 16 == 0)
                {
                    const auto high = juce::jmin (0.45 * rate, glide (fromHz, toHz, position));
                    filters[0].setCoefficients (juce::IIRCoefficients::makeLowPass (rate, high, resonance));
                    filters[1].setCoefficients (juce::IIRCoefficients::makeLowPass (rate, high, 0.707));
                    filters[2].setCoefficients (juce::IIRCoefficients::makeHighPass (rate, glide (lowFrom, lowTo, position), 0.707));
                }

                auto value = drums::noise (random);

                for (auto& filter : filters)
                    value = filter.processSingleSampleRaw (value);

                sound.setSample (channel, i, (float) (value * course (position)));
            }
        }

        return sound;
    }

    // A stack of saws a little out of tune with each other, some more to the left and some to the right, that glides from
    // one pitch to another through a low-pass that opens or closes meanwhile: a riser's rising chord.
    Buffer makeSaws (const juce::var& synth)
    {
        checkNames (synth, { "type", "bars", "bpm", "fromHz", "toHz", "voices", "cents", "darkHz", "brightHz", "course", "chord" });
        const auto course = getCourse (synth);
        const auto fromHz = getNumber (synth, "fromHz"), toHz = getNumber (synth, "toHz"), cents = getNumber (synth, "cents", 20.0);
        const auto cutoffFrom = getNumber (synth, "darkHz"), cutoffTo = getNumber (synth, "brightHz");
        const auto voices = (int) getNumber (synth, "voices", 7);
        std::vector<double> chord { 0.0 }; // in semitones over the glide's pitch

        if (const auto* notes = synth["chord"].getArray())
        {
            chord.clear();

            for (const auto& note : *notes)
                chord.push_back ((double) note);
        }

        auto sound = makeSilence (toSamples (barsToSeconds (getAtLeast (synth, "bars", 0.01, 0.0), getBpm (synth))));
        juce::Random random (11);

        for (const auto note : chord)
        {
            for (int voice = 0; voice < voices; ++voice)
            {
                const auto place = voices > 1 ? 2.0 * voice / (voices - 1) - 1.0 : 0.0; // -1 to 1, out of tune and across the sides
                const auto ratio = std::exp2 ((note + place * cents / 100.0) / 12.0);
                const auto pan = (voice % 2 == 0 ? 1.0 : -1.0) * std::abs (place) * 0.8;
                auto phase = (double) random.nextFloat();

                for (int i = 0; i < sound.getNumSamples(); ++i)
                {
                    const auto step = glide (fromHz, toHz, i / (double) sound.getNumSamples()) * ratio / rate;
                    phase += step;
                    phase -= std::floor (phase);
                    auto value = 2.0 * phase - 1.0;

                    // The jump rounded over its two samples (a polynomial band-limited step), which keeps most aliases out.
                    if (phase < step)
                        value += juce::square (1.0 - phase / step);
                    else if (phase > 1.0 - step)
                        value -= juce::square (1.0 - (1.0 - phase) / step);

                    sound.addSample (0, i, (float) (value * juce::jmin (1.0, 1.0 - pan)));
                    sound.addSample (1, i, (float) (value * juce::jmin (1.0, 1.0 + pan)));
                }
            }
        }

        for (int channel = 0; channel < 2; ++channel)
        {
            std::array<juce::IIRFilter, 2> filters;

            for (int i = 0; i < sound.getNumSamples(); ++i)
            {
                const auto position = i / (double) sound.getNumSamples();

                if (i % 16 == 0)
                {
                    const auto cutoff = juce::jmin (0.45 * rate, glide (cutoffFrom, cutoffTo, position));
                    filters[0].setCoefficients (juce::IIRCoefficients::makeLowPass (rate, cutoff, 1.2));
                    filters[1].setCoefficients (juce::IIRCoefficients::makeLowPass (rate, cutoff, 0.6));
                }

                auto value = sound.getSample (channel, i);

                for (auto& filter : filters)
                    value = filter.processSingleSampleRaw (value);

                sound.setSample (channel, i, (float) (value * course (position)));
            }
        }

        return sound;
    }

    // A sine that falls from one pitch to another over its length and fades as it goes: a sub drop, or a sub bass that stays
    // where it starts.
    Buffer makeSine (const juce::var& synth)
    {
        checkNames (synth, { "type", "fromHz", "toHz", "seconds", "glideSeconds", "fadeSeconds", "drive" });
        const auto fromHz = getNumber (synth, "fromHz"), toHz = getNumber (synth, "toHz", fromHz),
                   seconds = getAtLeast (synth, "seconds", 0.01, 0.0);
        const auto glideSeconds = getNumber (synth, "glideSeconds", seconds),
                   fadeSeconds = getNumber (synth, "fadeSeconds", 0.45 * seconds);
        const auto drive = getNumber (synth, "drive", 0.0);
        Buffer sound (1, toSamples (seconds));
        auto phase = 0.0;

        for (int i = 0; i < sound.getNumSamples(); ++i)
        {
            const auto t = i / rate;
            const auto value = std::sin (phase) * juce::jmin (1.0, t / 0.004) * std::exp (-t / fadeSeconds);
            phase += twoPi * glide (fromHz, toHz, juce::jmin (1.0, t / glideSeconds)) / rate;
            sound.setSample (0, i, drive > 0.0 ? drums::softClip (value, drive) : (float) value);
        }

        return sound;
    }

    // Noise that dies away, its own on each side, the higher the sooner: a thud's or a hit's burst, which a reverb makes a room of.
    Buffer makeBurst (const juce::var& synth)
    {
        checkNames (synth, { "type", "seconds", "fadeSeconds", "fromHz", "toHz", "lowHz", "seed" });
        const auto fadeSeconds = getNumber (synth, "fadeSeconds"), fromHz = getNumber (synth, "fromHz"),
                   toHz = getNumber (synth, "toHz", fromHz);
        auto sound = makeSilence (toSamples (getAtLeast (synth, "seconds", 0.01, 0.0)));

        for (int channel = 0; channel < 2; ++channel)
        {
            auto random = drums::makeRandom ((int) getNumber (synth, "seed", 6), channel);
            juce::IIRFilter lowPass, highPass;
            highPass.setCoefficients (juce::IIRCoefficients::makeHighPass (rate, getNumber (synth, "lowHz", 40.0), 0.707));

            for (int i = 0; i < sound.getNumSamples(); ++i)
            {
                const auto t = i / rate;

                if (i % 16 == 0)
                    lowPass.setCoefficients (juce::IIRCoefficients::makeLowPass (
                        rate, juce::jmin (0.45 * rate, glide (fromHz, toHz, juce::jmin (1.0, t / (3.0 * fadeSeconds)))), 0.707));

                const auto value = highPass.processSingleSampleRaw (lowPass.processSingleSampleRaw (drums::noise (random)));
                sound.setSample (channel, i, (float) (value * std::exp (-t / fadeSeconds)));
            }
        }

        return sound;
    }
} // namespace

void checkNames (const juce::var& object, std::initializer_list<const char*> names)
{
    if (auto* properties = object.getDynamicObject())
        for (const auto& property : properties->getProperties())
            if (std::none_of (names.begin(), names.end(), [&property] (const char* name) { return property.name.toString() == name; }))
                fail ("Unknown \"" + property.name.toString() + "\" in " + juce::JSON::toString (object, true));
}

double getNumber (const juce::var& recipe, const char* name)
{
    if (! isNumber (recipe[name]))
        fail ("This needs a number for \"" + juce::String (name) + "\": " + juce::JSON::toString (recipe, true));

    return (double) recipe[name];
}

double getNumber (const juce::var& recipe, const char* name, double otherwise)
{
    return recipe.hasProperty (name) ? getNumber (recipe, name) : otherwise;
}

double getAtLeast (const juce::var& recipe, const char* name, double least, double otherwise)
{
    const auto number = recipe.hasProperty (name) || otherwise < least ? getNumber (recipe, name) : otherwise;

    if (number < least)
        fail ("\"" + juce::String (name) + "\" is at least " + juce::String (least) + ": " + juce::JSON::toString (recipe, true));

    return number;
}

int getCount (const juce::var& recipe, const char* name)
{
    const auto number = getNumber (recipe, name);

    if (number < 1.0 || number > 1000.0 || ! juce::exactlyEqual (number, std::floor (number)))
        fail ("\"" + juce::String (name) + "\" is a whole number, 1 or more: " + juce::JSON::toString (recipe, true));

    return (int) number;
}

double getBpm (const juce::var& recipe)
{
    const auto bpm = getNumber (recipe, "bpm");

    if (bpm < 20.0 || bpm > 400.0)
        fail ("\"bpm\" goes from 20 to 400: " + juce::JSON::toString (recipe, true));

    return bpm;
}

double getBpm (const juce::var& recipe, double otherwise)
{
    return recipe.hasProperty ("bpm") ? getBpm (recipe) : otherwise;
}

double barsToSeconds (double bars, double bpm)
{
    return bars * 4.0 * 60.0 / bpm;
}

Buffer synthesize (const juce::var& synth)
{
    if (synth.getDynamicObject() == nullptr)
        fail ("A \"synth\" is a type with its numbers: " + juce::JSON::toString (synth, true));

    const auto type = synth["type"].toString();

    if (type == "kick") // kicks, 808s and toms
    {
        using K = drums::KickShape;
        return drums::makeKick (rate, readShape<K> (synth, { { "chirpHz", &K::chirpHz },
                                                             { "chirpSeconds", &K::chirpSeconds },
                                                             { "startHz", &K::startHz },
                                                             { "endHz", &K::endHz },
                                                             { "pitchSeconds", &K::pitchSeconds },
                                                             { "attackSeconds", &K::attackSeconds },
                                                             { "holdSeconds", &K::holdSeconds },
                                                             { "decaySeconds", &K::decaySeconds },
                                                             { "boostHz", &K::boostHz },
                                                             { "boostQ", &K::boostQ },
                                                             { "boostDecibels", &K::boostDecibels },
                                                             { "shelfHz", &K::shelfHz },
                                                             { "shelfDecibels", &K::shelfDecibels },
                                                             { "click", &K::click },
                                                             { "clickHz", &K::clickHz },
                                                             { "clickSeconds", &K::clickSeconds },
                                                             { "clickQ", &K::clickQ },
                                                             { "clickKnock", &K::clickKnock },
                                                             { "noise", &K::noise },
                                                             { "noiseHz", &K::noiseHz },
                                                             { "noiseSeconds", &K::noiseSeconds },
                                                             { "length", &K::length },
                                                             { "drive", &K::drive } }));
    }

    if (type == "snare")
    {
        using S = drums::SnareShape;
        return drums::makeSnare (rate, readShape<S> (synth, { { "lowHz", &S::lowHz },
                                                              { "highHz", &S::highHz },
                                                              { "lowSeconds", &S::lowSeconds },
                                                              { "highSeconds", &S::highSeconds },
                                                              { "snaresSeconds", &S::snaresSeconds },
                                                              { "snaresLevel", &S::snaresLevel },
                                                              { "snaresLowCut", &S::snaresLowCut },
                                                              { "snaresHighCut", &S::snaresHighCut },
                                                              { "length", &S::length },
                                                              { "drive", &S::drive },
                                                              { "lowLevel", &S::lowLevel },
                                                              { "highLevel", &S::highLevel } }));
    }

    if (type == "clap")
    {
        using C = drums::ClapShape;
        auto clap = readShape<C> (synth, { { "centreHz", &C::centreHz },
                                           { "q", &C::q },
                                           { "lowCut", &C::lowCut },
                                           { "spread", &C::spread },
                                           { "tailSeconds", &C::tailSeconds },
                                           { "length", &C::length },
                                           { "tailLevel", &C::tailLevel },
                                           { "width", &C::width } });
        clap.strikes = (int) getNumber (synth, "strikes", clap.strikes);
        return drums::makeClap (rate, clap);
    }

    if (type == "hat")
    {
        using H = drums::HatShape;
        return drums::makeHat (rate, readShape<H> (synth, { { "decaySeconds", &H::decaySeconds },
                                                            { "length", &H::length },
                                                            { "noise", &H::noise },
                                                            { "centreHz", &H::centreHz },
                                                            { "lowCut", &H::lowCut },
                                                            { "pitch", &H::pitch },
                                                            { "lowCutQ", &H::lowCutQ },
                                                            { "holdSeconds", &H::holdSeconds },
                                                            { "fadeSeconds", &H::fadeSeconds },
                                                            { "attackSeconds", &H::attackSeconds } }));
    }

    if (type == "cowbell")
    {
        checkNames (synth, { "type" });
        return drums::makeCowbell (rate);
    }

    if (type == "sine")
        return makeSine (synth);

    if (type == "sweep")
        return makeSweep (synth);

    if (type == "saws")
        return makeSaws (synth);

    if (type == "burst")
        return makeBurst (synth);

    if (type == "silence") // which an effect's own noise plays over: a record's crackle
    {
        checkNames (synth, { "type", "seconds" });
        return makeSilence (toSamples (getAtLeast (synth, "seconds", 0.01, 0.0)));
    }

    fail ("Unknown synth type \"" + type + "\": " + juce::JSON::toString (synth, true));
}

Buffer makeFactoryDrum (const juce::String& id)
{
    const auto index = devices::findFactoryDrum (id.toStdString());

    if (index < 0)
        fail ("The drum sampler has no sound \"" + id + "\"");

    const auto sound = devices::getFactoryDrum (index);
    return resample (sound->audio, sound->sampleRate);
}
} // namespace phazite::soundkit
