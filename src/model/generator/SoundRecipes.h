// SPDX-License-Identifier: AGPL-3.0-or-later
// A generated sound's recipe outside the generator (docs/design/sound-generator.md): as a record a script and an assistant
// read and hand back, in words a user reads, and in the sound's own file, whose recipe is in its comment, so that it goes
// wherever the file is copied: into a project, a folder of samples or another computer. And the files themselves: into the
// open project's Generated folder, or any other.
#pragma once

#include "devices/drums/DrumRecipe.h"
#include "model/commands/CommandValue.h"

#include <juce_core/juce_core.h>

#include <optional>

namespace phazite
{
class ProjectContext;

// The recipe as a record: { "engine": 1, "type": "kick", "seed": 12, "traits": { "pitch": 500, ... } }; and back, none for
// one that lacks a part, or whose numbers are beyond what a recipe holds. A recipe of another engine is read as it is.
CommandValue writeRecipe (const devices::drums::DrumRecipe&);
std::optional<devices::drums::DrumRecipe> readRecipe (const CommandValue&);

// What a sound is, for a row or a screen reader: "Kick: G1, short and bright", or the kind alone.
juce::String describeRecipe (const devices::drums::DrumRecipe&);

//==============================================================================
// The rate a generated sound is measured, played and written at: the same whatever the audio device's, as the noise in a
// sound follows its rate, so that what the window plays is what the file holds.
inline constexpr double generatedSoundRate = 48000.0;

// A generated sound's file: WAV, 24 bits at that rate, its recipe in its INFO comment (ICMT). Reading gives the recipe back,
// none for a file without one: any other sound's. They read and write the disk: any thread but the audio thread.
juce::Result writeSoundFile (const devices::drums::DrumRecipe&, const juce::File&);
std::optional<devices::drums::DrumRecipe> readSoundFileRecipe (const juce::File&);

// The sound put in a folder, which is made if it isn't there: under a name of its own ("Kick 583920113.wav", its kind and its
// seed, and a number after for another sound of that name), or the file there that holds this very recipe already. With why
// not, where it couldn't be written.
struct SavedSound
{
    juce::File file {};
    juce::String error {}; // empty where it was saved
};

SavedSound saveSoundIn (const juce::File& folder, const devices::drums::DrumRecipe&);

// The same into the open project's Generated folder, for the user to use later: no change to the song, so no undo step.
SavedSound keepSoundInProject (const ProjectContext&, const devices::drums::DrumRecipe&);
} // namespace phazite
