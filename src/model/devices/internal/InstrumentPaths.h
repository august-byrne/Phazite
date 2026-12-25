// SPDX-License-Identifier: AGPL-3.0-or-later
// How a song's samplers name their instruments (docs/design/devices/sampler.md, "Instruments"), SFZ files' and Phazite's
// own. A sampler names its instrument's file where it is (Schema.h: samplerInstrument), never a copy: instruments are
// hundreds of megabytes that many songs share, so nothing of one goes into the project's folder, a preset's folder of sounds
// or a version, nor is swept as the project's unused audio. Putting one on a sampler, or taking it off, is an undo step; what
// plays the song loads it (SamplerInstruments.h). And what finds the sound files that an SFZ instrument's text names, for its
// load and for Clean Up.
#pragma once

#include "model/base/IDs.h"
#include "model/base/Song.h"

#include <juce_core/juce_core.h>

#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace phazite
{
struct DeviceValue;
struct SongState;

//==============================================================================
// The names in a folder's listing, by name and by name in lower case, for finding the one a path's piece names (one look
// in each index, however long the listing): the entry of exactly that name; else the one entry whose name is the same in
// another case; none where there is no such entry, and alike where two or more are (each of which the piece names as
// well as the other: the region is left out). A pure function of the names, the same on every system.
class FolderNames
{
public:
    explicit FolderNames (const std::vector<juce::String>& names);

    struct Found
    {
        enum class Kind
        {
            one,
            none,
            alike
        };

        Kind kind = Kind::none;
        juce::String name {};
    };

    Found find (const juce::String& piece) const;

private:
    std::set<juce::String> exact;
    std::map<juce::String, std::vector<juce::String>> byLowered;
};

// Why a sound file that an instrument's region plays is left out, if it is (InstrumentInfo::LeftOutLoading).
enum class SoundProblem
{
    none,
    notFound,
    notSound,
    tooLarge,
    outsideFolder,
    namesAlike
};

// A sound file a region names found (sfz::Instrument::samples' path, from the SFZ file's folder): by its exact name, or,
// piece by piece, the entry of each folder whose name is that piece (FolderNames: its own name, else the one in another
// case; an instrument made on Windows names "Samples\C4.WAV" for "samples/c4.wav", as players find it), each folder
// listed once a load and indexed by name (one look a piece, however long the folder); then only where the reader's rule
// for its includes takes it (sfz::findFileInTree(): a regular file inside the instrument's tree). A folder is listed only
// where that rule puts it inside the tree (sfz::findPathInTree()), its links resolved by name before it is asked of.
class SoundFinder
{
public:
    explicit SoundFinder (const juce::File& sfz);

    std::pair<std::optional<juce::File>, SoundProblem> find (const std::string& path);

private:
    // A folder's entries, its files' names and its folders' apart; a link's (never followed here) in both, which the
    // reader's rule then judges.
    struct Listing
    {
        FolderNames files, folders;
    };

    const juce::File main;
    std::map<juce::String, std::unique_ptr<Listing>> listings; // by the path from the main file's folder

    const Listing* list (const juce::String& relative);
};

//==============================================================================
// The folder that a song's instruments are named from: its project file's, or none for a song without a file.
juce::File getSongFolder (const Song&);

// An instrument's name as the user reads it: its file's, without the marks that would hide or reorder it
// (sfz::makeShowable()).
juce::String showInstrumentName (const juce::File&);

// An instrument's file as a song or a preset names it, and the file a name names: the one pair of functions every reader and
// writer of the name goes through. Within the packs' folder by its pack's form ("pack:Phazite Grand Piano/Grand Piano.sfz":
// SamplerInstrumentModel.h, getPacksFolder()), read back from this computer's packs' folder and judged by its text alone
// (isPackInstrumentPath()), and one of Phazite's own the same way ("pack:Phazite/Nylon Guitar.phaziteinstrument":
// getOwnInstrumentsFolder()); else within a folder (the project's, or a preset's) relative to it; else "~/" and the rest for
// one under the user's home folder; else its full path (WholeFile.h: writeSongPath()); and back, judged by where it leads as
// readSongPath() judges it (never a network path). Empty, and none, for a file whose name doesn't end as an instrument's
// (endsAsInstrument()), and none for the pack's form while its folder isn't set. Any thread; neither asks the disk.
juce::String writeInstrumentPath (const juce::File&, const juce::File& folder);
juce::File readInstrumentPath (const juce::String& path, const juce::File& folder);

// A device's instrument, as a sampler's value names it (none for any other device, or a sampler that names none), with
// the song's folder.
juce::File findSamplerInstrument (const Song&, const DeviceValue&);
juce::File findSamplerInstrument (const Song&, DeviceID);

// Puts an instrument on a sampler, as one undo step named after it ("Put Grand Piano on the Sampler", its name shown as
// sfz::makeShowable() shows it, as everywhere it is shown): the sampler names its file and plays in Instrument mode; the
// sample it had stays named, so that another mode plays it again. Its load begins in the background. False, changing
// nothing, for a device that isn't a sampler, a file that isn't an instrument's (isInstrumentFile()), or one the song
// couldn't name back (readInstrumentPath(): a network path); whether the file is there is the load's to find.
bool setSamplerInstrument (Song&, DeviceID, const juce::File&);

// Takes a sampler's instrument off, as one undo step ("Take the Instrument off the Sampler"): Instrument mode plays nothing.
// Nothing for one that names none.
void clearSamplerInstrument (Song&, DeviceID);

// A song written into another folder by Save As (Project::saveCopyAs()), as its copy names its instruments: one that lay
// inside the old project's folder but outside the folders the copy takes along (the copied, each a folder of it) named by
// its whole path (writeInstrumentPath() against the new folder), as the copy doesn't take it; every other as it was. Pure.
SongState nameInstrumentsForCopy (SongState, const juce::File& fromFolder, const juce::File& toFolder,
                                  const juce::Array<juce::File>& copied);

// The sound files an instrument's text names, found as its load finds them (its tree, any case), for Clean Up, which never
// offers them as the project's unused audio; none where its text can't be read (or once stopped). Each is spelt from the
// instrument's folder as the file given spells it (its way from there as the load found it), not as the load's rule spells
// the folder (where its links lead, its long names): Clean Up compares them with what it lists of a folder named so. Any
// thread: it reads the text, and lists the folders on the way, but opens no sound file.
std::optional<std::vector<juce::File>> findInstrumentRecordings (const juce::File& instrument, const std::function<bool()>& stopped);
} // namespace phazite
