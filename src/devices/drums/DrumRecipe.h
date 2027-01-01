// SPDX-License-Identifier: AGPL-3.0-or-later
// A drum sound as a recipe: which engine made it, the kind of drum, a few traits as whole numbers and a seed, from which
// DrumSynthesis.h's drums make the sound again at any sample rate (docs/design/sound-generator.md). The sound generator
// draws them (model/generator/SoundSets.h). A recipe is whole numbers alone, so that two are the same or they aren't, on
// every compiler and through every file. The sound it makes is the same every time the same build makes it; between builds
// its samples differ by what their math libraries round. It allocates: never on the audio thread.
#pragma once

#include "DrumSynthesis.h"

#include <array>
#include <cstddef>
#include <optional>
#include <string_view>

namespace phazite::devices::drums
{
enum class DrumKind
{
    kick,
    bass808,
    snare,
    clap,
    closedHat,
    openHat,
    tom,
    rim,
    percussion
};

inline constexpr std::array<DrumKind, 9> allDrumKinds { DrumKind::kick, DrumKind::bass808,   DrumKind::snare,
                                                        DrumKind::clap, DrumKind::closedHat, DrumKind::openHat,
                                                        DrumKind::tom,  DrumKind::rim,       DrumKind::percussion };

// What of a drum can be set, whatever its kind: each from 0 to traitMost, which a kind turns into its own hertz, seconds
// and levels (DrumRecipe.cpp).
enum class Trait
{
    pitch,
    bend,   // how far its pitch falls as it is hit
    length, // how long it rings
    attack, // its click or stick, against its body
    noise,  // its breath, its snares or its air, against its tone
    tone,   // how bright it is
    drive,  // how saturated
    grit    // how much of an old sampler's low rate and few bits it has
};

inline constexpr std::size_t numTraits = 8;
inline constexpr int traitMost = 1000;

inline constexpr std::array<Trait, numTraits> allTraits { Trait::pitch, Trait::bend, Trait::length, Trait::attack,
                                                          Trait::noise, Trait::tone, Trait::drive,  Trait::grit };

using Traits = std::array<int, numTraits>; // each trait's value, by its place in allTraits

struct DrumRecipe
{
    // The engine that a recipe was drawn for: raised when a change to DrumRecipe.cpp makes the same numbers another sound.
    static constexpr int currentEngine = 1;
    static constexpr int mostSeed = 999999999;

    int engine = currentEngine;
    DrumKind kind = DrumKind::kick;
    Traits traits { 500, 500, 500, 500, 500, 500, 200, 0 };
    int seed = 1; // of its noise, and of what a kind draws of its own (a percussion sound's partials)

    int get (Trait) const noexcept;
    void set (Trait, int value) noexcept; // taken into 0 to traitMost

    bool operator== (const DrumRecipe&) const = default;
};

// The names recipes are written with ("kick", "808", "closedHat"; "pitch"), never shown, and back: none for another name.
std::string_view getDrumKindID (DrumKind);
std::optional<DrumKind> findDrumKind (std::string_view id);
std::string_view getTraitID (Trait);

// Whether a kind's sound changes with a trait: a clap has no pitch that falls.
bool usesTrait (DrumKind, Trait);

// The MIDI notes a kind with a pitch to tune spans, from its pitch trait at 0 to it at traitMost, in equal steps: kicks,
// 808s and toms. None for the others, which are heard as noise or a knock rather than as a note.
struct NoteSpan
{
    int least = 0, most = 0;
};

std::optional<NoteSpan> getNoteSpan (DrumKind);

// How long its body takes to fall by 20 dB, in seconds, as its length trait says: how long it is heard in a beat.
double getRingSeconds (const DrumRecipe&);

// The sound, mono, its peak at -6 dB as the drum sampler's factory sounds have it (FactoryDrums.h), faded out over its last
// part. The current engine makes every recipe, one of another engine too.
Sound makeSound (const DrumRecipe&, double sampleRate);

// What a sound measures, to tell a weak one: how loud its loudest 50 ms are (dB), how long until it stays 40 dB under its
// peak, and how bright it is (the frequency its samples change at, as a sine as fast would).
struct DrumMeasures
{
    double loudness = -120.0;
    double seconds = 0.0;
    double brightness = 0.0; // Hz
};

DrumMeasures measureSound (const Sound&, double sampleRate);

// Whether a sound is too faint, too short, or too dull or bright to be heard as its kind.
bool isWeak (DrumKind, const DrumMeasures&);
} // namespace phazite::devices::drums
