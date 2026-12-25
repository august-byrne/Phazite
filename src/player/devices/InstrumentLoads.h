// SPDX-License-Identifier: AGPL-3.0-or-later
// The loads of the instruments that a song's samplers name, SFZ files' and Phazite's own, as the window shows them
// (docs/design/devices/sampler.md, "Instruments"): what a sampler's instrument is and how far its load is
// (getInstrumentInfo()), and the instruments a project still loads. What plays the song loads them in the background
// (internal/SamplerInstruments.h). Plain values, no sentences: the words are the window's. Message thread.
#pragma once

#include "devices/sampler/SamplerInstrument.h"
#include "model/devices/Sfz.h"

#include <juce_core/juce_core.h>

#include <cstdint>
#include <vector>

namespace phazite
{
class DeviceHandle;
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

    // Its name (its file's, without its ending) and its file; empty for none.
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

    // How many recordings it holds (none for one of Phazite's own, whose notes are made as it loads), and the bytes of
    // samples it keeps in memory: the recordings read whole, or the notes made, and the heads of
    // those read from disk as they play. Of those, how many are read from disk, and the bytes they hold on disk (the sizes of
    // their files, compressed as they are, taken as it loaded), and what is read of them in memory now beyond their heads,
    // for the notes playing.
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

// The two counts of a loaded instrument that move as it plays, with no load moving on (InstrumentInfo's notesCutShort and
// recordingsUnreadable), read without the rest and without allocating: what its view asks at each tick of the displays.
// Zero while none is loaded.
struct InstrumentPlayCounts
{
    std::uint64_t notesCutShort = 0;
    int recordingsUnreadable = 0;

    bool operator== (const InstrumentPlayCounts&) const = default;
};

// A sampler's instrument, by the sampler's handle (DeviceHandle.h): what it is and how far its load is; the counts of that which
// move as it plays, alone, which a tick may ask; and its files read again as they are now, for every sampler that names it,
// which is no undo step. None, zero and nothing for a handle of another device.
InstrumentInfo getInstrumentInfo (const DeviceHandle&);
InstrumentPlayCounts getInstrumentPlayCounts (const DeviceHandle&);
void reloadInstrument (const DeviceHandle&);

// The instruments a project's samplers name that still load, by their names, each once: a render started meanwhile says so
// and doesn't start, as for a plug-in loading.
juce::StringArray getInstrumentsLoading (const ProjectContext&);

// A sound pack just installed (services/SoundPack.h): every sampler that names an instrument of it by the pack's form
// ("pack:Phazite Grand Piano/Grand Piano.sfz": SamplerInstrumentModel.h, findInstrumentPack()) reads it again, as Reload does,
// so that a project opened while the pack was missing plays it. Not an undo step, and no change of the song. How many
// samplers' instruments it read again: none for a pack no sampler names.
int reloadPackInstruments (ProjectContext&, const juce::String& pack);

// A count that moves on whenever any instrument's load moves on (begun, a file done, ended, let go of), on any thread: what
// shows an instrument polls it (the displays' ticker), and asks again for what it shows only once it moved.
std::uint64_t getInstrumentLoadsVersion() noexcept;
} // namespace phazite
