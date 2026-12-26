// SPDX-License-Identifier: AGPL-3.0-or-later
// The files of Phazite's own instruments (resources/instruments/<name>.phaziteinstrument, next to the app in instruments/):
// measurements of real ones, which the sampler plays in its Instrument mode (devices/sampler/MeasuredInstrument.h). A file is
// JSON:
//
//   "name", "source"         what it is, and what it was measured from
//   "release", "spread"      how its notes end (seconds), and how far apart its lowest and highest sit (0 to 1)
//   "held"                   for one that is bowed or blown, how a note is held, each number as MeasuredInstrument::Held says:
//                            "players", "detune", "vibratoRate", "vibratoDepth", "shimmer", "drift", "sway" and "width"
//   "times"                  when the partials' levels were measured: milliseconds from a note's start, rising from 0
//   "noiseBands"             the edges of the bands that what is left beside the partials was measured in: hertz, rising
//   "noiseTimes"             when that was measured, as "times"
//   "layers"                 one for each range of velocities, from soft to hard: its "velocities" (the lowest and the
//                            highest) and its "notes", from low to high, each with:
//     "key"                  the MIDI note it was measured on
//     "level"                the decibels that an "A" stands for in it
//     "partials"             a line for each: its pitch over the note's, where in its turn it starts (0 to 1), and its level
//                            at each of "times", a space between them
//     "noise"                a line for each band: its level at each of "noiseTimes"
//     "slide"                where a held note slides as it starts: cents from its pitch at each of "times", 0 at the last
//
// A level is a letter: "A" the note's "level", each letter after it 2 dB less ("B", ... "Z", "a", ... "z", 102 dB less).
// tools/instruments writes these files from recordings.
#pragma once

#include "devices/sampler/MeasuredInstrument.h"

#include <cstddef>
#include <optional>
#include <string_view>

namespace phazite
{
// A file's name's ending, with its dot.
inline constexpr const char* measuredInstrumentExtension = ".phaziteinstrument";

// The largest file read: several times the largest that comes with Phazite.
inline constexpr std::size_t mostMeasuredInstrumentBytes = std::size_t (1) << 20;

// The instrument a file's bytes hold, or none for one that is damaged or no such file: not JSON in UTF-8, a name missing or
// of another kind, a line of another length than its times, more of anything than an instrument has, or a number out of its
// range (a held note's partials are whole multiples of its pitch, and its noise holds no later than they do). What the sampler would make of it may still be too much to hold: getBytesMade() says (MeasuredInstrument.h). Pure;
// any thread.
std::optional<devices::MeasuredInstrument> readMeasuredInstrument (std::string_view bytes);
} // namespace phazite
