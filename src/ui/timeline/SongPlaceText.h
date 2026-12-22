// SPDX-License-Identifier: AGPL-3.0-or-later
// Places and lengths in the song as Phazite writes them for people, by the open project's time signatures: a place in bars,
// beats and sixteenths, "17.3.2", each from 1, as Ableton Live counts (the transport bar's position, what a drag shows in the
// hint bar, and the inspector's fields); a place typed so; and a length in bars and beats, "2 bars 1.5 beats", by the time
// signature where it starts, a part of a beat as the grid names its steps, "1/4 beat"; and one typed so.
#pragma once

#include "model/base/Beats.h"
#include "model/project/ProjectContext.h"

#include <optional>

namespace phazite::ui
{
// A sixteenth note: a quarter of a quarter note, whatever the time signature's beat.
inline constexpr double sixteenthBeats = 0.25;

// "17.3.2": the place's bar, its time signature's beat in that, and the sixteenth in that, each from 1, rounded down.
juce::String formatBarPosition (const ProjectContext&, BeatPosition);

// The same, exactly, for a field that sets the place: one past its sixteenth has how far past it is after it, in hundredths of a
// sixteenth, "17.3.2.25", as Bitwig Studio writes it, so that a note off the grid shows that it is.
juce::String formatExactBarPosition (const ProjectContext&, BeatPosition);

// The same of a bar, a beat and a sixteenth counted from 0 ("17.3.2"), and of a bar and a beat ("17.3"), as the rulers label
// them (TimelineRuler).
juce::String formatBarPosition (int bar, int beat, int sixteenth);
juce::String formatBarBeat (int bar, int beat);

// A place typed as a bar, then its beat, its sixteenth and how far past that if wanted, as the digits after a point: "17",
// "17.3", "17.3.2", "17.3.2.25" (a quarter of a sixteenth past, as "17.3.2.5" is half of one) or "17 3 2". Nothing without a
// bar, with a number no song goes as far as, nor for what isn't numbers and points alone ("3/4", "-3").
std::optional<BeatPosition> parseBarPosition (const ProjectContext&, const juce::String&);

// "2 bars 1.5 beats", "1 bar", "3 beats": a length in whole bars and the beats left, to a hundredth, by the time signature
// where it starts; less than a beat as the grid and the piano roll name it (describeNoteLength()), "1/4 beat", "1 bar 1/2 beat".
juce::String formatSongLength (const ProjectContext&, BeatPosition start, BeatDuration);

// A length typed as formatSongLength() writes it ("1 bar 2 beats", "3 beats", "1/4 beat"), in beats alone ("0.5"), or as a note
// value ("1/16", of a whole note of four quarter notes, whatever the time signature), in the time signature at a place. Nothing
// for what is no length, nor for one that is no finite number.
std::optional<BeatDuration> parseSongLength (const ProjectContext&, const juce::String&, BeatPosition start);
} // namespace phazite::ui
