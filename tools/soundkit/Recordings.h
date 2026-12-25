// SPDX-License-Identifier: AGPL-3.0-or-later
// The recordings the sound tool takes sounds from (SoundKit.cpp): the collections they come from, files taken as they are,
// and drums recorded by several microphones at several strengths, mixed as an engineer would mix them.
#pragma once

#include "Effects.h"
#include "Sounds.h"

#include <map>
#include <vector>

namespace phazite::soundkit
{
// Where third-party sounds come from. Its files are at an address pinned to a commit, to which a file's path is added; or
// inside one download, an archive, which its SHA-256 pins.
struct Collection
{
    juce::String title, author, url;
    juce::String licenceEvidence; // what says the files are CC0
    juce::String archive;         // the download's SHA-256, or nothing
    juce::var names;              // shorter names here for files whose own are too long for a path, or nothing
};

// What a sound was made of, for sources.json: the files taken from each collection, each once; whether some of it was
// synthesized; and what was done to it.
class Sources
{
public:
    void add (const juce::String& collection, const juce::String& path);
    void add (const Sources&); // what another sound it is made of was made of
    void addSynthesized() { synthesized = true; }
    void addEffects (const std::vector<Effect>&);
    void addTuning (double semitones); // none for 0

    bool hasFiles() const { return ! paths.empty(); }
    int getNumFiles() const;
    bool isSynthesized() const { return synthesized; }
    const std::map<juce::String, juce::StringArray>& getPaths() const { return paths; } // by collection

    // "tuned, put through Phazite's own EQ, Compressor and Limiter, ": nothing where nothing was done.
    juce::String describeTreatment() const;

private:
    std::map<juce::String, juce::StringArray> paths;
    juce::StringArray effects;
    bool synthesized = false, tuned = false;
};

// How hard a drum was hit, and what it sounded like each time: a loop plays one or another, never the same twice in a row.
struct Strength
{
    std::vector<Buffer> takes;
    double level = 0.0; // as getHitLevel() reads it, their mean
};

struct Drum
{
    std::vector<Strength> strengths; // from soft to hard: the hardest peaks at 0 dB
    Sources sources;
};

class Recordings
{
public:
    // The recipes' "collections" and "recordings", and the folder with the downloaded sources, a folder in it for each
    // collection, by its name.
    Recordings (const juce::var& recipes, juce::File sourcesFolder);

    // A file as it is, at the pack's rate; and one hit of a recorded drum, by its name in the files, mixed.
    Buffer take (const juce::String& collection, const juce::String& path, Sources&) const;
    Buffer getHit (const juce::String& recording, const juce::String& hit, Sources&) const;

    // Every strength of a recorded drum, mixed once.
    const Drum& getDrum (const juce::String& recording);

    // Files as sources.json lists them.
    juce::Array<juce::var> describe (const Sources&) const;

private:
    juce::var recordings;
    juce::File folder;
    std::map<juce::String, Collection> collections;
    std::map<juce::String, Drum> drums;

    const juce::var& find (const juce::String& recording) const;
    juce::File getFile (const juce::String& collection, const juce::String& path) const;
};
} // namespace phazite::soundkit
