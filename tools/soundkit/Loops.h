// SPDX-License-Identifier: AGPL-3.0-or-later
// The loops the sound tool plays (SoundKit.cpp), as a drummer would: each part a recorded drum at the strength each hit asks
// for, one of the pack's own sounds or one of the drum sampler's, a little loose in time, and all of it through effects as a
// mix is.
#pragma once

#include "Recordings.h"
#include "Sounds.h"

#include <map>

namespace phazite::soundkit
{
// A sound of the pack, and what it was made of.
struct PackSound
{
    Buffer audio;
    Sources from;
};

// Plays a loop's recipe: its "parts" over its "bars" at its "bpm". What rings past the last bar comes in again at the start,
// so that it repeats without a seam. The sounds are the pack's, by their files; seed decides where each hit falls loosely
// and which take it plays.
Buffer playLoop (const juce::var& recipe, Recordings&, const std::map<juce::String, PackSound>& sounds, juce::int64 seed, Sources&);
} // namespace phazite::soundkit
