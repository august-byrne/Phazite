// SPDX-License-Identifier: AGPL-3.0-or-later
// The notes in what the Basic Pitch model answers (services/BasicPitch.h runs it): how strongly each of the piano's 88 notes
// starts and sounds in each hundredth of a second or so, made into notes with starts, ends and bends. Plain arrays in and
// plain notes out: no model, no song, no thread of its own.
//
// Ported from Basic Pitch (https://github.com/spotify/basic-pitch, commit fa5997a, Copyright 2022 Spotify AB, Apache-2.0:
// docs/third-party.md), the functions of basic_pitch/note_creation.py that each function in BasicPitchNotes.cpp names, with the
// same constants, so that a clip gives the notes Basic Pitch itself gives.
#pragma once

#include "model/arrangement/HeardNotes.h"

#include <cstddef>
#include <functional>
#include <vector>

namespace phazite
{
// What the model answers for a sound: a row for each frame of 256 samples at 22,050 Hz, one after another, each of the piano's
// notes from the lowest A up, or of the pitches a third of a semitone apart from there, all from 0 to 1.
struct NoteActivations
{
    static constexpr int notesWide = 88, pitchesWide = 264;

    int frames = 0;
    std::vector<float> notes {};    // how surely each note sounds: frames x notesWide
    std::vector<float> onsets {};   // how surely each starts: frames x notesWide
    std::vector<float> contours {}; // how surely each pitch sounds: frames x pitchesWide

    bool isWhole() const noexcept
    {
        const auto rows = (std::size_t) frames;
        return frames >= 0 && notes.size() == rows * notesWide && onsets.size() == rows * notesWide
               && contours.size() == rows * pitchesWide;
    }
};

// Basic Pitch's own defaults.
struct NoteFinding
{
    double onsetThreshold = 0.5;         // how sure a start must be, from 0 to 1: less finds more notes, and more wrong ones
    double soundThreshold = 0.3;         // how sure a note must be to go on sounding
    double shortestMilliseconds = 127.7; // a note this short or shorter is left out
    bool bends = true;                   // whether each note's bend is given (HeardNote::bend), where no other sounds with it
};

// The notes, in the order they start, in seconds from the sound's start. It looks at whether to stop as it goes, and then gives
// none.
std::vector<HeardNote> makeNotes (const NoteActivations&, const NoteFinding& = {}, const std::function<bool()>& shouldStop = {});

// For its tests: when a frame is, in seconds from the sound's start.
double getFrameTime (int frame);
} // namespace phazite
