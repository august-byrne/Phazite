// SPDX-License-Identifier: AGPL-3.0-or-later
// What a share link says of a song besides its sound, for the page that plays it (docs/design/sharing.md): its title and its
// version's name, where its bars are, its sections, its waveform, and, where the page can switch its stems on and off, what
// those are. The sound, the stems' too, is an export of its own format (Export.h: ExportSettings::Format::opus), and the
// sharing service sends both (services/Sharing.h).
#pragma once

#include "model/base/IDs.h"
#include "model/base/TrackColours.h"

#include <juce_core/juce_core.h>

#include <vector>

namespace phazite
{
class ProjectContext;

struct SharedSong
{
    struct Section
    {
        juce::String name {};
        int bar = 1; // the one it starts with, from 1
        TrackColourKey colour = TrackColourKey::skyBlue;
    };

    // One of the stems that an export of them has (internal/ExportScope.h: getStemChannels()).
    struct Stem
    {
        juce::String name {}; // its track's, and its own among them: of two "Bass" the second is "Bass 2"
        TrackColourKey colour = TrackColourKey::skyBlue;
        TrackID track {}; // which the link isn't told
    };

    juce::String title {}, version {};
    std::vector<double> bars {};            // where each starts in the sound, in seconds, and last where the last one ends
    std::vector<Section> sections {};       // in their order, no two at one bar
    double seconds = 0.0;                   // how long the sound is, the tails after the last bar included
    std::vector<unsigned char> waveform {}; // how loud each bar is, in slices (internal/SharedSong.h: measureWaveform())
    std::vector<Stem> stems {};             // in the mixer's order; none for a link without them
};

// The most a link takes of a song: letters, as JavaScript counts them, of its title and of its version's or a section's name;
// bars; sections, of which it has the first; and seconds, which its sound's 95 MB hold with some room.
inline constexpr int maxSharedTitle = 200, maxSharedName = 100, maxSharedBars = 10'000, maxSharedSections = 1000;
inline constexpr double maxSharedSeconds = 45.0 * 60.0;

// And of its stems: how many, how many seconds of bars they have in all, and the bytes of the one file they are in.
inline constexpr int maxSharedStems = 32;
inline constexpr double maxSharedStemSeconds = 5.0 * 60.0 * 60.0;
inline constexpr juce::int64 maxSharedStemsBytes = 95'000'000;

// How many days a link lasts, as its server has it, said before there is one: the server says when each ends.
inline constexpr int sharedDays = 30;

// Why a link takes no song like this one, whose bars alone are known yet: it is too long. Empty where it does. And why it
// can't have the stems of one that it takes, whose bars and stems are known: they are too few to switch any of them off, or
// more than it takes, or longer.
juce::String findWhyNotShared (const SharedSong&);
juce::String findWhyNoStems (const SharedSong&);

// The track of the open song whose stem a link made now would call this, or none.
TrackID findTrackOfStem (const ProjectContext&, const juce::String& name);

// A name as a link takes it: one line, without what shows nothing (model/versions/VersionsModel.h: toOneLineName()), and no
// longer than so many of JavaScript's letters, of which most emoji have two. Empty if nothing is left that shows.
juce::String toSharedText (const juce::String&, int maxLetters);
} // namespace phazite
