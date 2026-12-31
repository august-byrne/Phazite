// SPDX-License-Identifier: AGPL-3.0-or-later
// Song outlines (docs/design.md, section 13): how the songs of a genre are usually built. Each says how fast they are, what
// their beat, bass and chords do and what sounds they use, and lays out a song's sections with their usual lengths, an energy
// level and a tip each. The Genre Guide shows them (ui/shell/GenreGuidePanel.h), and a command for each lays its sections
// out in the song, which are names and lengths: an outline puts no music there. They are data files
// (resources/outlines/*.outline.json), so a new genre needs no code: add its file and list it in CMakeLists.txt.
#pragma once

#include "model/base/TrackColours.h"

#include <juce_core/juce_core.h>

#include <optional>
#include <vector>

namespace phazite
{
class ProjectContext;

struct Outline
{
    struct Section
    {
        juce::String name {}, role {}, tip {};
        int bars = 8;
        float energy = 0.5f;
        std::optional<TrackColourKey> colour {}; // from the file (a palette colour's word, "skyBlue"), or else the role's

        TrackColourKey getColour() const; // the one it is laid out in: its own, or its role's
    };

    // How fast the genre's songs are, in beats a minute.
    struct Tempo
    {
        int usual = 120, slowest = 120, fastest = 120;
    };

    juce::String id, name, description;
    Tempo tempo;
    juce::String beat, bass, chords, sounds; // what each of them is in the genre's songs, a sentence each

    // The chord progressions common in it (findCommonProgressions(), chords/Progressions.h): the genres they are listed by,
    // and the IDs of the most typical ones, which come first in this order.
    juce::StringArray progressionGenres, typicalProgressions;

    std::vector<Section> sections;

    int getLengthInBars() const;
    double getLengthInSeconds() const; // at its usual tempo, with four beats to a bar

    // Reads an outline file. Returns nothing if it has no id, name or sections, or a section without a
    // name or with no bars.
    static std::optional<Outline> fromJSON (const juce::String&);
};

// The outlines that ship with Phazite, in their names' order.
const std::vector<Outline>& getBuiltInOutlines();
const Outline* findOutline (const juce::String& id);

// The id of the command that applies an outline: "section.outline.<outline's id>".
juce::String getOutlineCommandID (const juce::String& outlineID);

// The outline applied last to the open project's song, while the song still has sections; none otherwise.
const Outline* getAppliedOutline (const ProjectContext&);
} // namespace phazite
