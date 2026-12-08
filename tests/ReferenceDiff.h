// SPDX-License-Identifier: AGPL-3.0-or-later
// The versions' differences of two songs written as trees (WholeState.h: writeSongTree()), element by element, as the model
// compared them while a merge, its preview and a version applied held trees: what the model's comparison of two states
// (model/versions/internal/SongDiff.h: findChanges()) must say alike, line for line (ChangesAlike.h), and what tests that
// hold trees ask. The same names as the model's, of trees; the words, the counts and the order are the model's rules, written
// again here of elements, so that the two are two readings of one rule. Not counted among the elements the model compares
// (countElementsCompared()).
#pragma once

#include "model/versions/internal/SongDiff.h"

#include <juce_core/juce_core.h>
#include <juce_data_structures/juce_data_structures.h>

#include <cstdint>
#include <set>
#include <vector>

namespace phazite
{
// Whether two elements hold the same, counted as a project's changes are: the same properties, and the same children by
// their keys, those with an order in the same order.
bool holdTheSame (const juce::ValueTree& a, const juce::ValueTree& b);

// The changes from one song to another: its tracks in the song's order, then the tracks it doesn't have any more, the
// master, and the song's own. Nothing for a song that is the same.
std::vector<SongChange> findChanges (const juce::ValueTree& songBefore, const juce::ValueTree& songAfter, const PluginValues& = {});

// The parts of findChanges(): one track's or the master's own (from its element then to now; invalid then for one added,
// now for one removed), without its automation; the song's own; and the devices whose automation changed (Schema.h: CURVE,
// by curveDevice), which each track's line names.
SongChange findTrackChange (const juce::ValueTree& before, const juce::ValueTree& after, const juce::ValueTree& songBefore,
                            const juce::ValueTree& songAfter, const PluginValues& = {});
SongChange findSongChange (const juce::ValueTree& songBefore, const juce::ValueTree& songAfter);
std::set<std::uint64_t> findAutomatedDevicesChanged (const juce::ValueTree& songBefore, const juce::ValueTree& songAfter);

// The IDs a track's (or the master's) element holds of what automation names: its devices', its containers', its channel's
// fader and VCA, its sends', its modulators' and its macros'. Not its tracks', which are lines of their own.
std::set<std::uint64_t> getAutomatableIDs (const juce::ValueTree& track);

// Every track's element in a song, folders' tracks after their folder, as the playlist shows them top to bottom, and the
// name it shows (Tracks.h: getTrackName()).
std::vector<juce::ValueTree> getTrackElements (const juce::ValueTree& song);
juce::String getTrackNameIn (const juce::ValueTree& song, const juce::ValueTree& track);
} // namespace phazite
