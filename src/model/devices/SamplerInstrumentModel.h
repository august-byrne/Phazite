// SPDX-License-Identifier: AGPL-3.0-or-later
// An SFZ instrument on the sampler (devices/sampler/SamplerInstrument.h; docs/design/devices/sampler.md, "Instruments"), as
// the window shows and picks one: what a sampler's instrument is and how far its load is (DeviceHandle::
// getInstrumentInfo()), the instruments a project still loads, an instrument put on a track, and whether a file is one. The
// song names an instrument's SFZ file where it is, and loads it in the background (model/devices/internal/
// SamplerInstruments.h). Plain values, no sentences: the words are the window's. Message thread.
#pragma once

#include "devices/sampler/SamplerInstrument.h"
#include "model/base/IDs.h"
#include "model/devices/Sfz.h"

#include <juce_core/juce_core.h>

#include <cstdint>
#include <vector>

namespace phazite
{
class ProjectContext;

// What a sampler's instrument is, as its load left it.
struct InstrumentInfo
{
    // None named (or nothing loads it: a song no project plays); loading, with how many of its files are done (its SFZ
    // file's text first, then each sound file) of how many in all, which is 1 until the text is read; loaded, whatever it
    // left out; failed, its text unread, with the reader's problem, its line (from 1; 0 for none) and the file it is in
    // (empty for the main file), and the path an include named, each made fit to show (sfz::makeShowable()).
    enum class State
    {
        none,
        loading,
        loaded,
        failed
    };

    State state = State::none;
    int filesDone = 0, filesInAll = 0;
    sfz::Problem problem = sfz::Problem::none;
    int problemLine = 0;
    juce::String problemFile {}, problemInclude {};

    // Its name (its file's, without ".sfz") and its file; empty for none.
    juce::String name {};
    juce::File file {};

    // The regions it plays, for a picture of them, in the instrument's order: the keys and velocities each plays on (both
    // ends included), what plays it and when the sustain pedal lets it.
    struct Region
    {
        int lowKey = 0, highKey = 127, lowVelocity = 1, highVelocity = 127;
        devices::SamplerInstrument::Trigger trigger = devices::SamplerInstrument::Trigger::keyDown;
        devices::SamplerInstrument::Pedal pedal = devices::SamplerInstrument::Pedal::any;
    };

    std::vector<Region> regions {};

    // How many recordings it holds, and the bytes of samples it keeps in memory: the recordings read whole, and the heads of
    // those read from disk as they play. Of those, how many are read from disk, and the bytes they hold on disk (as 32-bit
    // floats, their first two channels), and what is read of them in memory now beyond their heads, for the notes playing.
    int recordings = 0;
    std::int64_t bytes = 0;
    int recordingsOnDisk = 0;
    std::int64_t bytesOnDisk = 0, bytesReading = 0;

    // The notes cut short since it loaded, because the disk was late with what they played next, and the recordings whose
    // files failed as they were read (moved, deleted or changed since it loaded: a Reload reads them anew).
    std::uint64_t notesCutShort = 0;
    int recordingsUnreadable = 0;

    // What the reader didn't read, by name, as it lists them (sfz::Instrument::unread, readAtStart); and the regions left out,
    // each counted once, by the reader's reasons (sfz::LeftOut) and then the load's: its sound file not found (by its name
    // as written, or that name in another case), not a sound Phazite reads (or one whose rate is beyond any sound's), too
    // large (what it would keep in memory past mostInstrumentBytes, the instrument's in all), outside the
    // instrument's folder (a link or a junction leading out of its tree, or no plain file), two files whose names differ only
    // in case, or a start at or past its recording's end.
    std::vector<sfz::Counted> unread {};
    int unreadOthers = 0;
    std::vector<sfz::Counted> readAtStart {};
    int readAtStartOthers = 0;
    sfz::LeftOut leftOut {};

    struct LeftOutLoading
    {
        int notFound = 0, notSound = 0, tooLarge = 0, outsideFolder = 0, namesAlike = 0, startPastEnd = 0;

        int total() const noexcept { return notFound + notSound + tooLarge + outsideFolder + namesAlike + startPastEnd; }
    };

    LeftOutLoading leftOutLoading {};

    // The sound files it names that weren't found, the first 100 by their paths from its folder (made fit to show), and how
    // many in all.
    std::vector<juce::String> notFound {};
    int notFoundCount = 0;
};

// Whether a file is an instrument's SFZ file, by its name (".sfz", in any case).
bool isInstrumentFile (const juce::File&);

// The instruments a project's samplers name that still load, by their names, each once: a render started meanwhile says so
// and doesn't start, as for a plug-in loading.
juce::StringArray getInstrumentsLoading (const ProjectContext&);

// A count that moves on whenever any instrument's load moves on (begun, a file done, ended, let go of), on any thread: what
// shows an instrument polls it (the displays' ticker), and asks again for what it shows only once it moved.
std::uint64_t getInstrumentLoadsVersion() noexcept;

// A sampler in Instrument mode playing an instrument, as one undo step named after it ("Add Grand Piano"), for a track or
// with an empty ID below the tracks, as an instrument's preset goes there (PresetModel.h: loadPreset()): in place of the
// track's instrument, or on a new track named after the instrument (its name as sfz::makeShowable() shows it); selected. A
// track that holds no instrument (an audio track, a folder, a return) gets a new track for it (placeDevice()). Its sample is the
// sampler's own. Returns the sampler, or none for a file that isn't an instrument's or that the song couldn't name back
// (a network path).
DeviceID addInstrumentTrack (ProjectContext&, const juce::File&, TrackID);
} // namespace phazite
