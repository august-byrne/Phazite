// SPDX-License-Identifier: AGPL-3.0-or-later
// The chords some notes make, in Phazite's own kinds of chord (NoteValues.h: ChordType): what Detect Chords writes into the
// chord lane from the notes heard in an audio clip (model/arrangement/HeardNotes.h). Rules alone, no model: each kind of chord
// on each root is held against how much of each of the twelve notes sounds, by how long and how loudly, and the lowest note
// says which inversion it is. How it weighs each is in ChordDetection.cpp, with why.
#pragma once

#include "model/base/NoteValues.h"
#include "model/base/TempoValues.h"

#include <vector>

namespace phazite
{
struct FoundChord
{
    BeatRange range {};
    int root = 0; // 0 is C, 1 C sharp, ..., 11 B
    ChordType type = ChordType::major;
    int inversion = 0; // 0: the root lowest; 1: the next note up lowest; and so on, up to 3
};

// The chords in a range of the song, in its order, never overlapping: one a bar, or one for each half of it, or for each beat,
// where the notes of those are clearly different chords; neighbours that are the same are one, across bar lines too. Where too
// little sounds to say, there is none.
std::vector<FoundChord> findChords (const std::vector<NoteData>&, BeatRange, const Bars&);
} // namespace phazite
