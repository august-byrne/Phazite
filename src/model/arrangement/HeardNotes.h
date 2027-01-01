// SPDX-License-Identifier: AGPL-3.0-or-later
// Notes heard in an audio clip put into the song: as a MIDI clip on a track of its own (Convert to MIDI), or as the chords they
// make, in the chord lane (Detect Chords). Who heard them is not its concern (services/AudioToMidi.h, with a model): it takes
// them as times in the clip's sound (ClipAudio.h), which are times of the song from the clip's start whatever its tempo does.
#pragma once

#include "model/base/IDs.h"

#include <vector>

namespace phazite
{
class ProjectContext;

struct HeardNote
{
    double start = 0.0, end = 0.0; // in seconds from the clip's start
    int pitch = 60;
    float loudness = 1.0f; // from 0 to 1, which becomes its velocity

    // How far its pitch is from the note's, in semitones, at even steps from its start to its end, both included; none for a
    // note that holds its pitch, or whose bend isn't wanted.
    std::vector<float> bend {};
};

// The notes in a new MIDI clip, on a new track right under the audio clip's, as one undo step, "Convert to MIDI": from the
// audio clip's start to its end and called what it is called, selected alone, so that the piano roll shows it. Notes that start
// outside it are left out, and one that rings past its end is cut there. The audio clip stays as it is.
//
// The track gets a Synth, so that the notes can be heard beside the audio at once: whoever converts a clip listens to both, to
// see what came across. (A MIDI file's track gets none: there is nothing of it to compare with.)
//
// Bends become the clip's pitch bend, which is one for all its notes at once: two semitones either way at most, as Phazite's
// instruments and most others bend by default, cut there beyond; a value each 1/64 beat at most; and back in the middle as the
// next note without a bend starts, so that a bent note's tail doesn't jump. Notes that sound together can't be bent apart, so
// their bends shouldn't be given.
//
// Returns the clip, or none, with nothing changed, for a clip that isn't an audio clip of the open project's, and where no note
// is left. Message thread, as putHeardChords().
ClipID addHeardNotes (ProjectContext&, ClipID audio, const std::vector<HeardNote>&);

// The chords the notes make (model/chords/ChordDetection.h) in the chord lane, over the clip and in place of what was there, as
// one undo step, "Detect Chords", each written in the lane's key where it starts, which stays as it is. Returns how many; 0, with
// nothing changed, where they make none.
int putHeardChords (ProjectContext&, ClipID audio, const std::vector<HeardNote>&);
} // namespace phazite
