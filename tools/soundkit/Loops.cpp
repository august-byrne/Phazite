// SPDX-License-Identifier: AGPL-3.0-or-later
#include "Loops.h"

#include "Effects.h"
#include "Synthesis.h"

#include <algorithm>
#include <cmath>
#include <deque>
#include <limits>
#include <utility>
#include <vector>

namespace phazite::soundkit
{
namespace
{
    // One hit: its place in the loop as it is written, in 16th notes, and as it is played, in samples; and what it plays, at
    // a gain.
    struct Hit
    {
        int part = 0;
        double place = 0.0;
        int start = 0;
        const Buffer* sound = nullptr;
        double gain = 1.0;
    };

    struct Part
    {
        std::vector<std::pair<double, double>> strikes; // in 16th notes from the start, and how hard, from 0 to 1
        int choke = 0;                                  // hits in one group cut each other off, as open and closed hats do
        double level = 0.0, pan = 0.0, lateSeconds = 0.0;
        double range = 21.0; // how many decibels the softest hit, a 1, is under the hardest, a 9
        std::vector<Effect> effects;
    };

    // A part's hits: a line for a bar, or fewer than the loop's bars, played over again. In a line, a digit from 1 to 9 is a hit
    // that hard and "." none, one for each step, of which a bar has 16 unless the part says another count; "|" and spaces
    // only keep the line easy to read.
    std::vector<std::pair<double, double>> readHits (const juce::var& part, int bars)
    {
        const auto steps = part.hasProperty ("steps") ? getCount (part, "steps") : 16;
        const auto* lines = part["hits"].getArray();

        if (lines == nullptr || lines->isEmpty() || bars % lines->size() != 0)
            fail ("\"hits\" has a line for each bar, or for as many as go into the loop's " + juce::String (bars) + ": "
                  + juce::JSON::toString (part, true));

        std::vector<std::pair<double, double>> strikes;

        for (int bar = 0; bar < bars; ++bar)
        {
            const auto line = (*lines)[bar % lines->size()].toString().removeCharacters (" |");

            if (line.length() != steps || ! line.containsOnly ("123456789."))
                fail ("A bar has " + juce::String (steps) + " steps, each a digit from 1 to 9 or a dot: " + line);

            for (int step = 0; step < steps; ++step)
                if (line[step] != '.')
                    strikes.emplace_back (16.0 * (bar + step / (double) steps), (line[step] - '1') / 8.0);
        }

        return strikes;
    }

    // Where a place in 16th notes falls once every second one is late: the first of each two is that much longer, and the
    // second as much shorter.
    double swung (double sixteenths, double swing)
    {
        const auto pair = 2.0 * std::floor (sixteenths / 2.0), within = sixteenths - pair;
        return pair + (within < 1.0 ? within * (1.0 + swing) : (1.0 + swing) + (within - 1.0) * (1.0 - swing));
    }

    // The take a hit plays: of the strength nearest to how loud it should be, any but the one played last.
    const Buffer& pickTake (const Strength& strength, juce::Random& random, std::map<const Strength*, int>& last)
    {
        const auto count = (int) strength.takes.size();
        auto take = random.nextInt (count);

        if (const auto before = last.find (&strength); count > 1 && before != last.end() && before->second == take)
            take = (take + 1) % count;

        last[&strength] = take;
        return strength.takes[(size_t) take];
    }

    Part readPart (const juce::var& recipe, int bars)
    {
        checkNames (recipe, { "recording", "sound", "drum", "hits", "steps", "level", "pan", "late", "choke", "range", "effects" });
        Part part;
        part.strikes = readHits (recipe, bars);
        part.choke = (int) getNumber (recipe, "choke", 0);
        part.level = getNumber (recipe, "level");
        part.pan = getNumber (recipe, "pan", 0.0);
        part.lateSeconds = getNumber (recipe, "late", 0.0) / 1000.0;
        part.range = getNumber (recipe, "range", part.range);
        part.effects = readEffects (recipe["effects"]);
        return part;
    }
} // namespace

Buffer playLoop (const juce::var& recipe, Recordings& recordings, const std::map<juce::String, PackSound>& sounds, juce::int64 seed,
                 Sources& from)
{
    const auto bpm = getBpm (recipe);
    const auto bars = getCount (recipe, "bars");
    const auto swing = getNumber (recipe, "swing", 0.0);          // how late every second 16th note is, in 16th notes
    const auto loose = getNumber (recipe, "loose", 0.0) / 1000.0; // how far a hit may fall from its place, in seconds
    const auto length = toSamples (barsToSeconds (bars, bpm));
    const auto* lines = recipe["parts"].getArray();

    if (lines == nullptr || lines->isEmpty())
        fail ("A loop has \"parts\", or a \"take\": " + juce::JSON::toString (recipe, true));

    std::vector<Part> parts;
    std::vector<Hit> hits;
    std::deque<Buffer> factoryDrums; // a deque, whose sounds stay where they are as more come

    for (const auto& line : *lines)
    {
        const auto index = (int) parts.size();
        const auto& part = parts.emplace_back (readPart (line, bars));
        const Drum* drum = nullptr;
        const Buffer* sound = nullptr;

        if (line.hasProperty ("recording"))
        {
            drum = &recordings.getDrum (line["recording"].toString());
            from.add (drum->sources);
        }
        else if (line.hasProperty ("drum"))
        {
            auto& made = factoryDrums.emplace_back (makeFactoryDrum (line["drum"].toString()));
            normalize (made, 0.0f);
            sound = &made;
            from.addSynthesized();
        }
        else if (const auto found = sounds.find (line["sound"].toString()); found != sounds.end())
        {
            sound = &found->second.audio;
            from.add (found->second.from);
        }
        else
        {
            fail ("No sound for a part: " + juce::JSON::toString (line, true));
        }

        from.addEffects (part.effects);

        // Every part has chances of its own, so that a change of one moves no other's hits.
        juce::Random random (seed + 7919 * (index + 1));
        std::map<const Strength*, int> last;

        for (const auto& [place, hardness] : part.strikes)
        {
            // A loose hit falls a little early or late, and a decibel louder or softer at most.
            const auto off = loose * (2.0 * random.nextDouble() - 1.0);
            const auto softer = loose > 0.0 ? 2.0 * random.nextDouble() - 1.0 : 0.0;
            const auto seconds = swung (place, swing) * 60.0 / bpm / 4.0 + part.lateSeconds + (place > 0.0 ? off : 0.0);
            const auto start = ((toSamples (seconds) % length) + length) % length;
            const auto under = part.range * (1.0 - hardness) + softer; // decibels

            if (drum == nullptr)
            {
                hits.push_back ({ index, place, start, sound, juce::Decibels::decibelsToGain (part.level - under) });
                continue;
            }

            // The strength it was recorded at that is as loud as this hit should be, nearest, and turned the rest of the way.
            const auto wanted = drum->strengths.back().level - under;
            const auto& strength =
                *std::min_element (drum->strengths.begin(), drum->strengths.end(), [wanted] (const auto& a, const auto& b)
                                   { return std::abs (a.level - wanted) < std::abs (b.level - wanted); });
            hits.push_back ({ index, place, start, &pickTake (strength, random, last),
                              juce::Decibels::decibelsToGain (part.level + wanted - strength.level) });
        }
    }

    auto mix = makeSilence (length);

    for (int index = 0; index < (int) parts.size(); ++index)
    {
        const auto& part = parts[(size_t) index];
        auto heard = makeSilence (length);

        for (const auto& hit : hits)
        {
            if (hit.part != index)
                continue;

            // Until the next hit of its group starts, which cuts it off over a hundredth of a second; one written on the same
            // step sounds with it, whichever of the two happens to fall first.
            auto until = std::numeric_limits<int>::max();

            if (part.choke > 0)
                for (const auto& other : hits)
                    if (! juce::exactlyEqual (other.place, hit.place) && parts[(size_t) other.part].choke == part.choke)
                        if (const auto distance = (other.start - hit.start + length) % length; distance > 0)
                            until = juce::jmin (until, distance);

            const auto fade = toSamples (0.01);
            const auto left = juce::jmin (1.0, 1.0 - part.pan) * hit.gain, right = juce::jmin (1.0, 1.0 + part.pan) * hit.gain;

            for (int i = 0; i < hit.sound->getNumSamples() && i - until < fade; ++i)
            {
                const auto stays = i < until ? 1.0 : 1.0 - (i - until) / (double) fade;
                const auto at = (hit.start + i) % length;
                heard.addSample (0, at, (float) (hit.sound->getSample (0, i) * left * stays));
                heard.addSample (1, at, (float) (hit.sound->getSample (hit.sound->getNumChannels() - 1, i) * right * stays));
            }
        }

        add (mix, playRound (heard, part.effects, bpm), 0, 1.0);
    }

    const auto effects = readEffects (recipe["effects"]);
    from.addEffects (effects);
    return playRound (mix, effects, bpm);
}
} // namespace phazite::soundkit
