// SPDX-License-Identifier: AGPL-3.0-or-later
// A file written whole or not at all: what the project file, the autosave and the versions' files are written with, so
// that a write that fails (a full disk, a drive that went) never leaves a file cut short where a whole one was, and never
// passes for one that worked; and a file copied so, which a first save's copy of the project and a bounce's copy of its
// file into the cache are made with.
#pragma once

#include <juce_core/juce_core.h>

#include <atomic>
#include <functional>
#include <optional>

namespace phazite
{
// Replaces a file with what `write` writes into the stream it is given, or leaves the file as it was (none, if there was
// none): written into a temporary file beside it, flushed to the disk, and put in the file's place only once every write
// worked and the temporary file holds all of it. Fails, with the reason (the operating system's, where it gave one), and
// leaves no temporary file behind, if `write` returns false, if anything couldn't be written or if the file couldn't be
// replaced. The file's folder must exist. Any thread.
//
// JUCE's own File::replaceWithData() and replaceWithText() don't look at whether their write worked before they move what
// was written into place, and say that it did; and a FileOutputStream that closes hands its bytes to the operating system
// without asking for them to reach the disk. JUCE workaround W30 (docs/juce-workarounds.md).
juce::Result writeWholeFile (const juce::File& file, const std::function<bool (juce::OutputStream&)>& write);

// The same, for bytes that are at hand.
juce::Result writeWholeFile (const juce::File& file, const void* data, size_t size);

// Puts a file in another's place in one step, as a rename that replaces the other does, so that whoever looks finds the
// other or the file at every moment, never neither. False where it can't (on Windows, the other open by someone who
// doesn't share its deletion), leaving both as they were; where there is no other, it is moved there. Any thread.
// JUCE's File::replaceFileIn() replaces it with Windows' ReplaceFile(), under which the name is absent for a moment, and
// moveFileTo() deletes the other first. JUCE workaround W72 (docs/juce-workarounds.md).
bool moveFileOver (const juce::File& from, const juce::File& to);

// A file copied into a new one, whole or not at all: a piece (a megabyte) at a time, so that the copy stops between pieces
// once shouldStop says so; with its time of change kept (a frozen track's file is known by it); what it copied added to
// `copied`, if given. What it made of the copy is deleted if it was stopped (the result says the copy was cancelled) or
// anything couldn't be read or written (the result says what, a full disk among them); one written again while it was
// copied is no copy of it either. A file another program holds a moment (an antivirus, the indexer, a backup tool, as it
// is made or changed) is tried again for a second or so, but on the message thread, which no wait may hold up. Any thread.
juce::Result copyWholeFile (const juce::File& from, const juce::File& to, const std::function<bool()>& shouldStop,
                            std::atomic<juce::int64>* copied = nullptr);

// The file of a name in a folder, and one of a stem and an extension that isn't there yet, with a number after the stem where
// one is (juce::File::getNonexistentChildFile(), without brackets): for a name taken from another file's. getChildFile()
// takes a name that is a full path for that path, and on Linux and macOS one that starts with "~" counts as one (a user's
// home folder), which any file there can be named. And the file that a whole file is written into before it takes another's
// place (writeWholeFile()), beside it, for a juce::TemporaryFile.
juce::File getFileIn (const juce::File& folder, const juce::String& name);
juce::File getNewFileIn (const juce::File& folder, const juce::String& stem, const juce::String& extension);
juce::File getTemporaryFileBeside (const juce::File& file);

// For tests: while one is set, called on the copying thread each time a copy (above) is about to try a file again that
// couldn't be opened, read or written, with how many tries it made, so that a test can let go of a file it holds after a
// few; and, while the other is set, after each piece it wrote, with what says whether to stop, so that a test can stop a
// copy part of the way. None: nullptr. Any thread.
void setFileCopyRetryHook (std::function<void (int tries)>);
void setFileCopyPieceHook (std::function<void (const std::function<bool()>& shouldStop)>);

// A folder nothing may write into for now: a project's Versions folder while a first save copies it, from the copy's start
// until it is over (VersionHistory::copyFolder()), as what was written after the copy would be lost with the folder the
// project leaves. Every write into a file inside a held folder asserts in Debug, where a JUCE assertion fails its test: here
// in writeWholeFile(), which every file of the versions' store is written with, and in the store's two writers that append
// (PieceStore::joinPacks(), VersionStore::logBranchMove()), so that a writer added later that forgets the history's hold is
// found. Any thread.
void holdFolder (const juce::File& folder, bool held);
bool isInHeldFolder (const juce::File& file);

// For tests: while one lives, `asked` is asked about each write of a whole file, on the writing thread, once what is written
// is whole in the temporary file beside it and before that takes the file's place: false makes the write fail, as a full
// disk does, leaving the file as it was; and it may take its time, to make a writer slow. One at a time.
class WholeFileHook
{
public:
    explicit WholeFileHook (std::function<bool (const juce::File&)> asked);
    ~WholeFileHook();

private:
    JUCE_DECLARE_NON_COPYABLE (WholeFileHook)
};

// The file of a full path that a file holds (a project's, a preset's, a version's: File::isAbsolutePath() says it is one),
// as juce::File makes it. On Windows a path from a root with no drive ("\Sounds\Kick.wav", or a full path of a Mac's or
// Linux's) counts as full too, and juce::File asserts before it takes it for one on the current drive: here it is that
// file without the assertion, as such a path is nothing Phazite did wrong. JUCE workaround W37 (docs/juce-workarounds.md).
juce::File makeFileOfFullPath (const juce::String& path);

// A file's path as a song holds it, and so its project and its versions (Schema.h: clipFile, the devices' sound files,
// pluginIdentifier; a version's FILE), with no name of the user's in it, as people post their projects: one within the
// project's folder (if one is given) relative to it ("Audio/Kick.wav"); one under the user's home folder "~/" and the rest
// ("~/Music/Kick.wav"), whatever the system, unless the home folder is a root or no folder; each with "/" between its
// parts. Any other as its full path, as it is ("D:\Samples\Kick.wav", "/usr/lib/vst3/Synth.vst3"). Any thread.
juce::String writeSongPath (const juce::File& file, const juce::File& projectFolder = {});

// The file a path from a file names (a project's, a version's, a preset's, each maybe someone else's), judged by where it
// leads, never by its text alone; none where that isn't where such a path may lead. Any thread.
// - "~/" and the rest: the file in this computer's user's home folder, whatever system wrote it, within that folder (the
//   rest walked: walkPathWithin()), not "~/" alone, and none where the home folder is a root or no folder (HOME=/).
// - A full path, this system's (juce::File::isAbsolutePath()): the file from its root, the rest walked from there; none for
//   a network path, a drive's path that names no root ("C:Kick.wav"), or another system's (a drive's on Linux).
// - Any other: within the project's folder, walked from there; none without one.
// A full path is none where it is a network path, two separators first ("\\server\share", "\\?\UNC\...", "\\.\pipe"), so
// that a file from someone else makes Windows ask no share as it is looked for, read or hashed; a path within the home
// folder or the project's is kept wherever that folder is, a share too (a project opened from one), as Windows asks no
// share for it that it hasn't asked already.
// Whether a path is one from the home folder ("~/" and a rest within it, wherever this computer's home folder is); whether
// it starts with "~" and isn't, which the loader names from the project's Audio folder instead (SongLoader.h:
// makeDocumentConsistent()); whether a full path's rest stays within its root, on any system's terms; and whether a path
// is whole, naming a file wherever the song is (from the home folder, or full, as readSongPath() reads it here).
juce::File readSongPath (const juce::String& path, const juce::File& projectFolder = {});
bool isHomePath (const juce::String& path);
bool isBrokenHomePath (const juce::String& path);
bool isFullPathWithin (const juce::String& path);
bool isWholePath (const juce::String& path);

// A path's pieces walked from where it starts, without the file system, as each path from a file is before juce::File
// sees it: between separators of either kind, an empty piece ("a//b") and "." are none, ".." a step back, which may not go
// above the start; joined with "/" ("Audio/./x/../Kick.wav": "Audio/Kick.wav"; "" for none). None for one that climbs
// above its start, or holds a piece of dots and spaces alone but "." and "..", which Windows may read as a step. A plain
// function, which tests/SongCheck.cpp shares. JUCE workaround W66 (docs/juce-workarounds.md).
std::optional<juce::String> walkPathWithin (const juce::String& path);

// The user's home folder as the song's paths are written and read from it: none where it is a root or no folder; the
// tests' stand-in while one lives (HomeFolderForTests). Any thread.
juce::File getHomeFolder();

// For tests: while one lives, the folder writeSongPath() and readSongPath() take for the user's home folder, on every
// thread, in place of the computer's (juce::File::userHomeDirectory). One at a time.
class HomeFolderForTests
{
public:
    explicit HomeFolderForTests (const juce::File& folder);
    ~HomeFolderForTests();

private:
    JUCE_DECLARE_NON_COPYABLE (HomeFolderForTests)
};

// Whether Windows keeps a file's name for a device (CON, PRN, AUX, NUL, CONIN$, CONOUT$, COM0 to COM9, LPT0 to LPT9, in any
// case, and with the superscript digits), so that a file of it can't be made: by what comes before its first dot, spaces at its end left
// out ("con.wav", "COM1 .flac"). Asked on every system, as a project goes from one to another. And a name for a file made
// from text anyone wrote (an archive's entry): juce::File::createLegalFileName(), and, for a reserved one, with "_" after
// it ("CON_"); dots alone, a step along a path, each a "_" ("..": "__", and ".. ", which Windows reads as ".."); a "~" at its
// start, where a path from a home folder begins elsewhere than on Windows, a "_" too ("~Lead": "_Lead"); and without the
// trailing dots and spaces Windows drops ("Loop. ": "Loop").
bool isReservedFileName (const juce::String& name);
juce::String makeUsableFileName (const juce::String& name);
} // namespace phazite
