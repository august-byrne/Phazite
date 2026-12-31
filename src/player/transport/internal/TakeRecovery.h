// SPDX-License-Identifier: AGPL-3.0-or-later
// The takes that a crash or a power cut kept out of a song, put back as its project opens again (roadmap step S5.5), from
// what each wrote down as it recorded: its journal (TakeJournal.h), and its sound files as far as they go. Each comes back
// where Stop would have put it at that moment (Take::recover()), on the tracks it was recorded on, or where the song that
// opens hasn't one (a track added after what the project's file holds), on a new one of the same name at the end. All of
// them are one undo step, "Record", so that Undo takes them out again.
//
// A take goes back only where the song that opens hasn't it: none of its clips plays one of the take's sound files, and what
// opened was written before the take's clips were made, as the song's count of its IDs says (TakeJournal::placed). No edit
// and no Undo takes that count back; only the way back to now from an open version does, and no take is made while one is
// open. A take the user undid stays away so too, once the song was saved without it. A song that opens without a take, as a
// file of it can't be used as things are, would count as one that has it before long: the take's journal says that it had to
// wait (TakeFate), as soon as it can be written, so that the take comes back all the same the next time.
//
// A project from someone else may hold files that look like a take's (docs/design/projects-saving-export.md, "Files from
// others"). So a journal or a sound file that is a link to another place is left alone, and nothing is deleted but journals
// and sound files that hold no sound at all.
#pragma once

#include <juce_core/juce_core.h>

#include <cstdint>
#include <vector>

namespace phazite
{
class PlaybackSession;
class Song;

// What came of them, the tracks by their names, each once.
struct RecoveredTakes
{
    juce::StringArray tracks; // those that got a recording back

    // Those whose sound didn't come back, though a file of it is there: one that a power cut left without what it says of
    // itself, or empty; or a take's that had written down nothing of where it started. Said once: the file stays.
    juce::StringArray lostSound;

    // Those of takes that are left out from now on, as Phazite stopped each of the last times it put them back
    // (mostRecoveries), which may be their doing: their journals stay where they are, and the sound files of those that have
    // any. Apart, those of takes of notes alone, which nothing else holds.
    juce::StringArray setAside, notesSetAside;

    // Whether one waits for the project to be opened again: a file of it can't be read or written as things are (another
    // program holds it, or the drive is full).
    bool isOneWaiting = false;

    // The journals that stay for the next time, those of takes left out too: what a copy of the project takes along
    // (Project::setTakesLeft()).
    std::vector<juce::File> journalsLeft;
};

// Puts them back into a session's song, which has just been opened, its count of IDs then given (Project.h:
// getIDCountAsOpened()): what was added to the song since is none of a take's tracks. Message thread.
RecoveredTakes recoverTakes (PlaybackSession&, std::uint64_t idCountAsOpened);
inline constexpr int mostRecoveries = 3;

// The sound files in a song's project that its takes' journals name: whether they come back, and where, is recoverTakes()'s
// to say, so that nothing else puts them into the song (UnsavedProjects.h: recoverUnusedAudio()). Without those that hold
// sound of a take whose journal doesn't say where it started, which recoverTakes() can't place.
std::vector<juce::File> findFilesOfJournals (const Song&);
} // namespace phazite
