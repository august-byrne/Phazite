// SPDX-License-Identifier: AGPL-3.0-or-later
// A part of the song that an export takes in the place of the whole (Export.h): the loop, or a section, as the song has it
// there or as a loop that repeats without a gap.
#pragma once

#include "model/base/Beats.h"

#include <juce_core/juce_core.h>

namespace phazite
{
// The song's time that an export covers is from its start to its end, or a part's; the tails after it last until they are
// over (under -70 dB for as long as the longest tail the song's devices report, so that a delay's echoes aren't cut at the
// silence between them), up to tailSeconds (internal/ExportScope.h: getExportRange()).
inline constexpr double tailSeconds = 10.0;

// A part to export.
struct ExportPart
{
    BeatRange range {};

    // As the song has it there: what the song plays from the part's start to its end, or the song's if that comes first, with
    // what rings on into it from before, and then its tails, with nothing of what comes after it in the song. Or as a loop:
    // exactly as long as it is, what rings on past its end in its start, so that it repeats without a gap.
    bool loops = false;
};

// A part of the song there is to export: what the Export window offers.
struct SongPart
{
    // What an export of it covers.
    struct Extent
    {
        int firstBar = 1, lastBar = 1; // the bars it is in, counted from 1, as the ruler counts them
        double seconds = 0.0;          // how long it is, before its tails
        juce::StringArray stems {};    // the names of the channels its stems are, in the mixer's order
        juce::StringArray notes {};    // the names of the tracks a MIDI file has the notes of, in the song's order; none as a loop
    };

    juce::String name {}; // a section's, as the playlist shows it; empty for the loop, and for a section without one

    // What its file's name says of it: "Chorus", or "Chorus 2" for the second of that name; and where it is exported as a loop,
    // which is another file beside that one, "Chorus Loop". "Loop" both ways for the loop.
    juce::String fileName {}, loopFileName {};
    bool isLoop = false; // the loop, rather than a section
    BeatRange range {};
    Extent inSong {}, asLoop {}; // as the song has it, and as a loop (ExportPart::loops)
};
} // namespace phazite
