// SPDX-License-Identifier: AGPL-3.0-or-later
// A file written whole or not at all: what the project file, the autosave and the versions' files are written with, so
// that a write that fails (a full disk, a drive that went) never leaves a file cut short where a whole one was, and never
// passes for one that worked; and a file copied so, which a first save's copy of the project and a bounce's copy of its
// file into the cache are made with.
#pragma once

#include <juce_core/juce_core.h>

#include <atomic>
#include <functional>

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

// A file copied into a new one, whole or not at all: a piece (a megabyte) at a time, so that the copy stops between pieces
// once shouldStop says so; with its time of change kept (a frozen track's file is known by it); what it copied added to
// `copied`, if given. What it made of the copy is deleted if it was stopped (the result says the copy was cancelled) or
// anything couldn't be read or written (the result says what, a full disk among them); one written again while it was
// copied is no copy of it either. A file another program holds a moment (an antivirus, the indexer, a backup tool, as it
// is made or changed) is tried again for a second or so, but on the message thread, which no wait may hold up. Any thread.
juce::Result copyWholeFile (const juce::File& from, const juce::File& to, const std::function<bool()>& shouldStop,
                            std::atomic<juce::int64>* copied = nullptr);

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

// Whether Windows keeps a file's name for a device (CON, PRN, AUX, NUL, COM0 to COM9, LPT0 to LPT9, in any case, and with
// the superscript digits), so that a file of it can't be made: by what comes before its first dot, spaces at its end left
// out ("con.wav", "COM1 .flac"). Asked on every system, as a project goes from one to another. And a name for a file made
// from text anyone wrote (an archive's entry): juce::File::createLegalFileName(), and, for a reserved one, with "_" after
// it ("CON_"); dots alone, a step along a path, each a "_" ("..": "__", and ".. ", which Windows reads as ".."); and
// without the trailing dots and spaces Windows drops ("Loop. ": "Loop").
bool isReservedFileName (const juce::String& name);
juce::String makeUsableFileName (const juce::String& name);
} // namespace phazite
