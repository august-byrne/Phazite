// SPDX-License-Identifier: AGPL-3.0-or-later
// The sound generator's engine (docs/design/sound-generator.md): sets of drum sounds, each a recipe
// (devices/drums/DrumRecipe.h) drawn from the ranges its character words give, or a few steps away from a sound it varies.
// The same request gives the same set every time: what is drawn comes from the seed alone, through a generator of Phazite's
// own (splitmix64) and whole numbers, never from the clock, an address or the standard library's distributions, which each
// library works out its own way. One doubt is left between builds: whether a sound came out too weak, and is drawn again, is
// measured on its samples (DrumRecipe.h: isWeak()), which differ by what their math libraries round. Plain values, of no
// project and no window; from any thread, but the audio thread.
#pragma once

#include "SoundWords.h"
#include "devices/drums/DrumRecipe.h"

#include <array>
#include <cstddef>
#include <optional>
#include <vector>

namespace phazite
{
struct SoundSetRequest
{
    static constexpr int mostSounds = 24;
    static constexpr int mostSeed = devices::drums::DrumRecipe::mostSeed;

    devices::drums::DrumKind kind = devices::drums::DrumKind::kick;
    std::vector<SoundCharacter> characters {}; // several that say something of one trait meet in the middle
    int seed = 1;                              // from 1 to mostSeed
    int count = 5;                             // from 1 to mostSounds

    // The sounds that stay while the rest are made again, each at its place in the set. Those past the set's end take the
    // first free places, so that none is lost, and a set is as long as they are many. The others come out as they would
    // without any locked.
    struct Locked
    {
        std::size_t place = 0;
        devices::drums::DrumRecipe recipe {};
    };

    std::vector<Locked> locked {};

    // The traits held where they are in every sound drawn, whatever else is asked.
    std::array<std::optional<int>, devices::drums::numTraits> held {};

    // A sound to vary, in place of the kind and the characters: each trait goes at most this far from its own (of
    // devices::drums::traitMost), and its seed stays, so that its noise and its partials are its own.
    std::optional<devices::drums::DrumRecipe> around {};
    int distance = 200;

    // What of the project it fits, where it is given: the key's root (0 is C), which kicks, 808s and toms are tuned to, or to
    // its fifth, whichever is nearer; and how long a beat lasts, with how many a bar holds, so that a sound has died away as
    // the next beat comes, and an 808 as the next bar does (all but one asked to be long, and one varied from another).
    std::optional<int> keyRoot {};
    std::optional<double> beatSeconds {};
    double barBeats = 4.0;
};

// A sound in small: how loud each of its parts is, all equally long, from 0 to 1 for the loudest.
using SoundOutline = std::array<float, 120>;

struct SetSound
{
    devices::drums::DrumRecipe recipe {};
    bool locked = false;
    SoundOutline outline {}; // kept, as making the set makes the sound anyway

    bool operator== (const SetSound&) const = default;
};

// The set. A sound that measures too faint, too short or too unlike its kind (devices::drums::isWeak()) is drawn again, a
// few times at most: the last one drawn is kept, whatever it measures, so that a set is always whole.
std::vector<SetSound> makeSoundSet (const SoundSetRequest&);

// How far two sounds are apart: the most any trait that their kind uses differs by, or devices::drums::traitMost for two of
// different kinds.
int getSoundDistance (const devices::drums::DrumRecipe&, const devices::drums::DrumRecipe&);
} // namespace phazite
