// SPDX-License-Identifier: AGPL-3.0-or-later
#include "SoundSets.h"
#include "SoundRecipes.h"

#include <juce_core/juce_core.h>

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <utility>

namespace phazite
{
namespace
{
    namespace drums = devices::drums;
    using drums::DrumKind;
    using drums::DrumRecipe;
    using drums::Trait;
    using drums::traitMost;

    constexpr int mostTries = 4; // of a sound that comes out weak

    // splitmix64 (Sebastiano Vigna's, in the public domain), started from a seed, a place in the set and a try, so that each
    // place's sounds are its own whatever the others came out as.
    class Draws
    {
    public:
        Draws (int seed, std::size_t place, int attempt) noexcept
            : state ((std::uint64_t) seed)
        {
            state = next() ^ (std::uint64_t) place;
            state = next() ^ (std::uint64_t) attempt;
        }

        // A whole number from least to greatest, both within reach.
        int between (int least, int greatest) noexcept
        {
            const auto span = (std::uint64_t) std::max (1, greatest - least + 1);
            return least + (int) (next() % span);
        }

    private:
        std::uint64_t state = 0;

        std::uint64_t next() noexcept
        {
            state += 0x9e3779b97f4a7c15u;
            auto z = state;
            z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9u;
            z = (z ^ (z >> 27)) * 0x94d049bb133111ebu;
            return z ^ (z >> 31);
        }
    };

    //==============================================================================
    struct TraitRange
    {
        int least = 0, most = traitMost;
    };

    using TraitRanges = std::array<TraitRange, drums::numTraits>;

    // Where a sound with no word for it falls: the middle of each trait's way, clean of grit.
    constexpr TraitRanges plainRanges { {
        { 150, 850 }, // pitch
        { 200, 750 }, // bend
        { 250, 700 }, // length
        { 200, 750 }, // attack
        { 150, 650 }, // noise
        { 250, 750 }, // tone
        { 50, 450 },  // drive
        { 0, 0 }      // grit
    } };

    // What each word means: the traits it says something of, and where they fall.
    struct CharacterRange
    {
        SoundCharacter character = SoundCharacter::punchy;
        Trait trait = Trait::pitch;
        TraitRange range {};
    };

    constexpr std::array<CharacterRange, 22> characterRanges { {
        { SoundCharacter::punchy, Trait::attack, { 650, 1000 } },    { SoundCharacter::punchy, Trait::bend, { 500, 900 } },
        { SoundCharacter::punchy, Trait::length, { 200, 500 } },     { SoundCharacter::punchy, Trait::drive, { 300, 650 } },
        { SoundCharacter::boomy, Trait::pitch, { 0, 400 } },         { SoundCharacter::boomy, Trait::length, { 600, 950 } },
        { SoundCharacter::boomy, Trait::tone, { 50, 400 } },         { SoundCharacter::tight, Trait::length, { 80, 320 } },
        { SoundCharacter::tight, Trait::noise, { 50, 350 } },        { SoundCharacter::dirty, Trait::drive, { 650, 1000 } },
        { SoundCharacter::dirty, Trait::grit, { 200, 500 } },        { SoundCharacter::dark, Trait::tone, { 0, 250 } },
        { SoundCharacter::dark, Trait::attack, { 50, 450 } },        { SoundCharacter::bright, Trait::tone, { 750, 1000 } },
        { SoundCharacter::bright, Trait::noise, { 350, 800 } },      { SoundCharacter::shortSound, Trait::length, { 0, 200 } },
        { SoundCharacter::longSound, Trait::length, { 800, 1000 } }, { SoundCharacter::longSound, Trait::bend, { 150, 600 } },
        { SoundCharacter::loFi, Trait::grit, { 600, 1000 } },        { SoundCharacter::loFi, Trait::tone, { 150, 550 } },
        { SoundCharacter::loFi, Trait::drive, { 250, 650 } },        { SoundCharacter::loFi, Trait::noise, { 300, 750 } },
    } };

    // Each trait's range: the words' that say something of it, their ends averaged, or the plain one.
    TraitRanges findRanges (const std::vector<SoundCharacter>& characters)
    {
        auto ranges = plainRanges;

        for (const auto trait : drums::allTraits)
        {
            auto least = 0, most = 0, count = 0;

            for (const auto& entry : characterRanges)
            {
                if (entry.trait != trait || std::find (characters.begin(), characters.end(), entry.character) == characters.end())
                    continue;

                least += entry.range.least;
                most += entry.range.most;
                ++count;
            }

            if (count > 0)
                ranges[(std::size_t) trait] = { least / count, most / count };
        }

        return ranges;
    }

    // Within a distance of a sound's own traits.
    TraitRanges findRangesAround (const DrumRecipe& recipe, int distance)
    {
        TraitRanges ranges {};

        for (const auto trait : drums::allTraits)
        {
            const auto value = recipe.get (trait);
            ranges[(std::size_t) trait] = { std::max (0, value - distance), std::min (traitMost, value + distance) };
        }

        return ranges;
    }

    // The pitch trait of the note nearest to a drawn one that is the key's root or its fifth, of those within the range; the
    // one drawn where none is, or for a kind without a note.
    int tunePitch (DrumKind kind, int drawn, TraitRange range, int keyRoot)
    {
        const auto span = drums::getNoteSpan (kind);

        if (! span.has_value())
            return drawn;

        const auto width = span->most - span->least;
        std::optional<int> nearest;

        for (auto note = span->least; note <= span->most; ++note)
        {
            const auto step = juce::negativeAwareModulo (note - keyRoot, 12);

            if (step != 0 && step != 7)
                continue;

            const auto value = (2 * (note - span->least) * traitMost + width) / (2 * width); // rounded to the nearest

            if (value >= range.least && value <= range.most
                && (! nearest.has_value() || std::abs (value - drawn) < std::abs (*nearest - drawn)))
                nearest = value;
        }

        return nearest.value_or (drawn);
    }

    // Until a sound is 20 dB down by the next beat; an 808 is a bass and holds a bar.
    void fitLength (DrumRecipe& recipe, double beatSeconds, double barBeats)
    {
        const auto most = recipe.kind == DrumKind::bass808 ? barBeats * beatSeconds : beatSeconds;

        while (recipe.get (Trait::length) > 0 && drums::getRingSeconds (recipe) > most)
            recipe.set (Trait::length, recipe.get (Trait::length) - 10);
    }

    DrumRecipe drawSound (const SoundSetRequest& request, const TraitRanges& ranges, std::size_t place, int attempt)
    {
        Draws draws (request.seed, place, attempt);
        DrumRecipe recipe;
        recipe.kind = request.around.has_value() ? request.around->kind : request.kind;
        const auto ownSeed = draws.between (1, DrumRecipe::mostSeed);
        recipe.seed = request.around.has_value() ? request.around->seed : ownSeed;

        for (const auto trait : drums::allTraits)
        {
            const auto range = ranges[(std::size_t) trait];
            recipe.set (trait, draws.between (range.least, range.most)); // drawn even where it is held: the next one's stays
        }

        const auto isHeld = [&request] (Trait trait) { return request.held[(std::size_t) trait].has_value(); };

        if (request.keyRoot.has_value() && ! isHeld (Trait::pitch))
            recipe.set (Trait::pitch,
                        tunePitch (recipe.kind, recipe.get (Trait::pitch), ranges[(std::size_t) Trait::pitch], *request.keyRoot));

        const auto isAskedLong =
            std::find (request.characters.begin(), request.characters.end(), SoundCharacter::longSound) != request.characters.end();

        if (request.beatSeconds.has_value() && ! isHeld (Trait::length) && ! isAskedLong && ! request.around.has_value())
            fitLength (recipe, *request.beatSeconds, request.barBeats);

        for (const auto trait : drums::allTraits)
            if (const auto& value = request.held[(std::size_t) trait]; value.has_value())
                recipe.set (trait, *value);

        return recipe;
    }

    SoundOutline findOutline (const drums::Sound& sound)
    {
        SoundOutline outline {};
        const auto length = (juce::int64) sound.getNumSamples();
        const auto numParts = (juce::int64) outline.size();

        for (juce::int64 i = 0; i < numParts; ++i)
        {
            const auto start = (int) (length * i / numParts), end = (int) (length * (i + 1) / numParts);

            if (end > start)
                outline[(std::size_t) i] = sound.getMagnitude (start, end - start);
        }

        if (const auto loudest = *std::max_element (outline.begin(), outline.end()); loudest > 0.0f)
            for (auto& part : outline)
                part /= loudest;

        return outline;
    }

    // A sound made once, for the set and for whether it is drawn again alike.
    struct MadeSound
    {
        SetSound sound {};
        bool weak = false;
    };

    MadeSound makeOnce (const DrumRecipe& recipe, bool locked)
    {
        const auto samples = drums::makeSound (recipe, generatedSoundRate);
        return { .sound = { .recipe = recipe, .locked = locked, .outline = findOutline (samples) },
                 .weak = drums::isWeak (recipe.kind, drums::measureSound (samples, generatedSoundRate)) };
    }
} // namespace

std::vector<SetSound> makeSoundSet (const SoundSetRequest& request)
{
    jassert (request.seed >= 1 && request.seed <= SoundSetRequest::mostSeed);
    const auto numAsked = (std::size_t) std::clamp (request.count, 1, SoundSetRequest::mostSounds);
    const auto numSounds = std::max (numAsked, request.locked.size());
    std::vector<std::optional<DrumRecipe>> kept (numSounds);
    std::vector<DrumRecipe> homeless;

    for (const auto& sound : request.locked)
    {
        if (sound.place < numSounds && ! kept[sound.place].has_value())
            kept[sound.place] = sound.recipe;
        else
            homeless.push_back (sound.recipe);
    }

    for (const auto& recipe : homeless)
        if (const auto place = std::find_if (kept.begin(), kept.end(), [] (const auto& each) { return ! each.has_value(); });
            place != kept.end())
            *place = recipe;

    const auto ranges = request.around.has_value() ? findRangesAround (*request.around, std::clamp (request.distance, 0, traitMost))
                                                   : findRanges (request.characters);
    std::vector<SetSound> sounds;

    for (std::size_t place = 0; place < numSounds; ++place)
    {
        if (kept[place].has_value())
        {
            sounds.push_back (makeOnce (*kept[place], true).sound);
            continue;
        }

        auto made = makeOnce (drawSound (request, ranges, place, 0), false);

        for (int attempt = 1; attempt < mostTries && made.weak; ++attempt)
            made = makeOnce (drawSound (request, ranges, place, attempt), false);

        sounds.push_back (made.sound);
    }

    return sounds;
}

int getSoundDistance (const DrumRecipe& a, const DrumRecipe& b)
{
    if (a.kind != b.kind)
        return traitMost;

    auto furthest = 0;

    for (const auto trait : drums::allTraits)
        if (drums::usesTrait (a.kind, trait))
            furthest = std::max (furthest, std::abs (a.get (trait) - b.get (trait)));

    return furthest;
}
} // namespace phazite
