// SPDX-License-Identifier: AGPL-3.0-or-later
#include "WholeFile.h"
#include "MainThread.h"
#include "RealPath.h"

#include <PhaziteText/song-base.h>
#include <juce_core/juce_core.h>

#include <algorithm>
#include <memory>
#include <mutex>
#include <optional>
#include <utility>
#include <vector>

// Last, so that their macros can't change the headers above.
#if JUCE_WINDOWS
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #ifndef WIN32_LEAN_AND_MEAN
  #define WIN32_LEAN_AND_MEAN
 #endif
 #include <windows.h>
#endif

namespace phazite
{
namespace words = ::phazite::text::song::base;

namespace
{
    // Why a stream failed, in the operating system's words, without the line end Windows puts after them.
    juce::Result getFailure (const juce::FileOutputStream& stream)
    {
        return juce::Result::fail (stream.getStatus().getErrorMessage().trim());
    }

    // The tests' hook in force (WholeFileHook), taken under its lock, as writes come from any thread, and asked outside it.
    std::mutex hookLock;
    std::shared_ptr<const std::function<bool (const juce::File&)>> hookInForce;

    bool isLetThrough (const juce::File& file)
    {
        std::shared_ptr<const std::function<bool (const juce::File&)>> hook;

        {
            const std::scoped_lock lock (hookLock);
            hook = hookInForce;
        }

        return hook == nullptr || (*hook) (file);
    }

    // The folders held (holdFolder()), once for each hold.
    std::mutex heldLock;
    std::vector<juce::File> heldFolders;

    // The tests' hooks of a copy (setFileCopyRetryHook(), setFileCopyPieceHook()), taken under their lock, as copies are made
    // on any thread, and called outside it.
    std::mutex copyHooksLock;
    std::shared_ptr<const std::function<void (int)>> retryHook;
    std::shared_ptr<const std::function<void (const std::function<bool()>&)>> pieceHook;

    template <typename Hook>
    std::shared_ptr<const Hook> takeHook (const std::shared_ptr<const Hook>& hook)
    {
        const std::scoped_lock lock (copyHooksLock);
        return hook;
    }

    // Tries something again while it fails, for a second or so, as another program (an antivirus, the indexer, a backup
    // tool) may hold a file a moment just as it is made or changed: on Windows such a hold refuses what asks for more
    // sharing than it gives. Whether it worked in the end; it stops trying once shouldStop says so. Never on the message
    // thread, which no sleep may hold up: there, it tries once.
    bool tryAgainBriefly (const std::function<bool()>& attempt, const std::function<bool()>& shouldStop)
    {
        const auto mayWait = ! isMainThread();

        for (int tries = 1;; ++tries)
        {
            if (attempt())
                return true;

            if (! mayWait || tries > 50 || shouldStop())
                return false;

            if (const auto hook = takeHook (retryHook); hook != nullptr)
                (*hook) (tries);

            juce::Thread::sleep (20);
        }
    }

    // The copy (copyWholeFile()), what it made of it (made, once it opened it) left for the caller to delete where it failed.
    juce::Result copyFile (const juce::File& from, const juce::File& to, const std::function<bool()>& shouldStop,
                           std::atomic<juce::int64>* copied, bool& made)
    {
        std::unique_ptr<juce::FileInputStream> in;

        // One that went is no hold to wait out.
        tryAgainBriefly ([&] { return (in = std::make_unique<juce::FileInputStream> (from))->openedOk() || ! from.existsAsFile(); },
                         shouldStop);

        if (! in->openedOk())
            return juce::Result::fail (words::copies::couldntBeRead (in->getStatus().getErrorMessage().trim()));

        juce::int64 total = 0;

        {
            std::unique_ptr<juce::FileOutputStream> stream;

            if (! tryAgainBriefly ([&] { return (stream = std::make_unique<juce::FileOutputStream> (to))->openedOk(); }, shouldStop))
                return juce::Result::fail (words::copies::copyNotMade (stream->getStatus().getErrorMessage().trim()));

            made = true;
            auto& out = *stream;

            constexpr int pieceBytes = 1 << 20;
            juce::HeapBlock<char> piece (pieceBytes);

            for (;;)
            {
                if (shouldStop())
                    return juce::Result::fail (words::copies::cancelled);

                const auto read = in->read (piece, pieceBytes);

                if (read < 0)
                    return juce::Result::fail (words::copies::notReadToEnd (in->getStatus().getErrorMessage().trim()));

                if (read == 0)
                    break;

                if (! out.write (piece, (size_t) read))
                    return juce::Result::fail (words::copies::copyNotWritten (out.getStatus().getErrorMessage().trim()));

                if (copied != nullptr)
                    *copied += read;

                total += read;

                if (const auto hook = takeHook (pieceHook); hook != nullptr)
                    (*hook) (shouldStop);
            }

            out.flush();

            if (out.getStatus().failed())
                return juce::Result::fail (words::copies::copyNotWritten (out.getStatus().getErrorMessage().trim()));
        }

        // What was read, whole; and the file as long as what was read still: one written again meanwhile is no copy of it.
        if (to.getSize() != total)
            return juce::Result::fail (words::copies::copyHolds (to.getSize(), total));

        if (const auto now = from.getSize(); now != total)
            return juce::Result::fail (words::copies::changedWhileCopied (total, now));

        if (const auto changed = from.getLastModificationTime();
            changed != juce::Time() && ! tryAgainBriefly ([&] { return to.setLastModificationTime (changed); }, shouldStop))
            return juce::Result::fail (words::copies::timeNotSet);

        return juce::Result::ok();
    }
} // namespace

void holdFolder (const juce::File& folder, bool held)
{
    const std::scoped_lock lock (heldLock);

    if (held)
        heldFolders.push_back (folder);
    else if (const auto found = std::find (heldFolders.begin(), heldFolders.end(), folder); found != heldFolders.end())
        heldFolders.erase (found);
}

bool isInHeldFolder (const juce::File& file)
{
    const std::scoped_lock lock (heldLock);
    return std::any_of (heldFolders.begin(), heldFolders.end(), [&file] (const auto& folder) { return file.isAChildOf (folder); });
}

WholeFileHook::WholeFileHook (std::function<bool (const juce::File&)> asked)
{
    const std::scoped_lock lock (hookLock);
    jassert (hookInForce == nullptr); // one at a time
    hookInForce = std::make_shared<const std::function<bool (const juce::File&)>> (std::move (asked));
}

WholeFileHook::~WholeFileHook()
{
    const std::scoped_lock lock (hookLock);
    hookInForce = nullptr;
}

namespace
{
    // A name as a step from a folder, which is no full path whatever it starts with: juce::File takes the "./" off again.
    juce::String asStep (const juce::String& name)
    {
        jassert (! name.containsChar ('/'));
        return "./" + name;
    }
} // namespace

juce::File getFileIn (const juce::File& folder, const juce::String& name)
{
    return folder.getChildFile (asStep (name));
}

juce::File getNewFileIn (const juce::File& folder, const juce::String& stem, const juce::String& extension)
{
    return folder.getNonexistentChildFile (asStep (stem), extension, false);
}

juce::File getTemporaryFileBeside (const juce::File& file)
{
    return getNewFileIn (file.getParentDirectory(),
                         file.getFileNameWithoutExtension() + "_temp"
                             + juce::String::toHexString (juce::Random::getSystemRandom().nextInt()),
                         file.getFileExtension());
}

juce::Result writeWholeFile (const juce::File& file, const std::function<bool (juce::OutputStream&)>& write)
{
    jassert (! isInHeldFolder (file)); // a first save copies its folder (holdFolder())

    // Beside the file, so that taking its place is a rename on the same drive; deleted as this returns, unless it did.
    const juce::TemporaryFile temporary (file, getTemporaryFileBeside (file));
    juce::int64 size = 0;

    {
        juce::FileOutputStream out (temporary.getFile());

        if (out.failedToOpen())
            return getFailure (out);

        const auto written = write (out);
        out.flush(); // what the stream still holds, and to the disk what the operating system holds

        if (out.getStatus().failed())
            return getFailure (out);

        if (! written)
            return juce::Result::fail (words::writes::notAllWritten);

        size = out.getPosition();
    }

    // A write that took fewer bytes than it was given, without an error.
    if (temporary.getFile().getSize() != size)
        return juce::Result::fail (words::writes::notAllWritten);

    if (! isLetThrough (file))
        return juce::Result::fail (words::writes::notEnoughSpace); // as a full disk fails it, for a test

    if (! temporary.overwriteTargetFileWithTemporary())
        return juce::Result::fail (words::writes::notReplaced);

    return juce::Result::ok();
}

juce::Result writeWholeFile (const juce::File& file, const void* data, size_t size)
{
    return writeWholeFile (file, [data, size] (juce::OutputStream& out) { return size == 0 || out.write (data, size); });
}

bool moveFileOver (const juce::File& from, const juce::File& to)
{
#if JUCE_WINDOWS
    // A rename that replaces, which the file system makes one step. JUCE workaround W72 (docs/juce-workarounds.md).
    return MoveFileExW (from.getFullPathName().toWideCharPointer(), to.getFullPathName().toWideCharPointer(),
                        MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)
           != 0;
#else
    return from.replaceFileIn (to); // rename(), which replaces in one step
#endif
}

juce::Result copyWholeFile (const juce::File& from, const juce::File& to, const std::function<bool()>& shouldStop,
                            std::atomic<juce::int64>* copied)
{
    const auto stop = shouldStop != nullptr ? shouldStop : std::function<bool()> ([] { return false; });
    auto made = false;
    const auto result = copyFile (from, to, stop, copied, made);

    if (result.failed() && made)
        to.deleteFile();

    return result;
}

void setFileCopyRetryHook (std::function<void (int tries)> hook)
{
    const std::scoped_lock lock (copyHooksLock);
    retryHook = hook != nullptr ? std::make_shared<const std::function<void (int)>> (std::move (hook)) : nullptr;
}

void setFileCopyPieceHook (std::function<void (const std::function<bool()>& shouldStop)> hook)
{
    const std::scoped_lock lock (copyHooksLock);
    pieceHook = hook != nullptr ? std::make_shared<const std::function<void (const std::function<bool()>&)>> (std::move (hook)) : nullptr;
}

juce::File makeFileOfFullPath (const juce::String& path)
{
#if JUCE_WINDOWS
    const auto isSeparator = [] (juce::juce_wchar character) { return character == '\\' || character == '/'; };

    // From a root, with no drive and no server before it: on the current drive, as juce::File has it.
    if (isSeparator (path[0]) && ! isSeparator (path[1]))
        return juce::File (juce::File::getCurrentWorkingDirectory().getFullPathName().substring (0, 2) + path);
#endif

    return juce::File (path);
}

namespace
{
    // A text's character at a place, or 0 past its end (juce::String::operator[] asserts there).
    juce::juce_wchar charAt (const juce::String& text, int index)
    {
        return index < text.length() ? text[index] : 0;
    }

    // The tests' stand-in for the user's home folder (HomeFolderForTests), taken under its lock, as paths are written and read
    // on any thread; none for the computer's.
    std::mutex homeLock;
    juce::File homeForTests;

    // A home folder paths may be written from: a folder, and not a root (HOME=/ on Linux, as some services have it), from
    // which every full path would be written as one from the home folder, and read under another computer's.
    bool isUsableHome (const juce::File& home)
    {
        return home != juce::File() && ! home.isRoot() && home.isDirectory();
    }

    // The user's home folder, or none where it isn't one paths may be written from (isUsableHome()).
    juce::File findHomeFolder()
    {
        {
            const std::scoped_lock lock (homeLock);

            if (homeForTests != juce::File())
                return isUsableHome (homeForTests) ? homeForTests : juce::File();
        }

        static const auto home = []
        {
            const auto found = getRealPath (juce::File::getSpecialLocation (juce::File::userHomeDirectory));
            return isUsableHome (found) ? found : juce::File();
        }();

        return home;
    }

    constexpr const char* homePrefix = "~/";

    bool isSeparator (juce::juce_wchar character)
    {
        return character == '/' || character == '\\';
    }

    // Whether a path walked from a folder (walkPathWithin()) would leave it as JUCE makes a file of it: its first piece one
    // juce::File takes for a full path ("C:" and any character before a ':', as juce::File::isAbsolutePath() reads it; or
    // "~", another home on Linux).
    bool startsAsFullPath (const juce::String& walked)
    {
        return charAt (walked, 1) == ':' || walked.startsWithChar ('~');
    }

    // The home folder's part of a path from it ("~/" and the rest), walked (walkPathWithin()), and none where it isn't one:
    // the rest leaves the folder, or names nothing within it, or starts as a full path.
    std::optional<juce::String> walkHomePath (const juce::String& path)
    {
        // A first refusal, by its first characters: a rest from a root, a share, another home or a drive ("~///server",
        // "~/\\server", "~/~/", "~/C:/", "~/1:/"), which Phazite never writes.
        if (const auto rest = path.substring (2);
            ! path.startsWith (homePrefix) || isSeparator (charAt (rest, 0)) || charAt (rest, 0) == '~' || charAt (rest, 1) == ':')
            return std::nullopt;

        const auto walked = walkPathWithin (path.substring (2));

        if (! walked.has_value() || walked->isEmpty() || startsAsFullPath (*walked))
            return std::nullopt;

        return walked;
    }

    // A full path's root and the rest walked from it (walkPathWithin()), on any system's terms: "/" or "\" alone, or a drive's
    // letter, ':' and a separator ("C:/"). None for a network path ("//server", "\\?\"), a drive's path that names no root
    // ("C:Kick.wav"), or a rest that climbs above its root.
    std::optional<std::pair<juce::String, juce::String>> splitFullPath (const juce::String& path)
    {
        juce::String root;

        if (isSeparator (charAt (path, 0)) && ! isSeparator (charAt (path, 1)))
            root = path.substring (0, 1);
        else if (juce::CharacterFunctions::isLetter (charAt (path, 0)) && charAt (path, 1) == ':' && isSeparator (charAt (path, 2)))
            root = path.substring (0, 3);
        else
            return std::nullopt;

        if (const auto walked = walkPathWithin (path.substring (root.length())))
            return std::pair { root, *walked };

        return std::nullopt;
    }

    // Whether a text is one juce::File would take for a full path on any system: from a separator, or with a ':' second.
    bool looksFull (const juce::String& path)
    {
        return isSeparator (charAt (path, 0)) || charAt (path, 1) == ':';
    }

    // A file made of a full path from a file, as Phazite reads it: none where it is a network path (two separators first:
    // "\\server\share", "\\?\UNC\...", "\\.\pipe\..."), or no full path at all.
    juce::File keepIfLocal (const juce::File& file)
    {
        const auto full = file.getFullPathName();

        if (full.isEmpty() || (isSeparator (charAt (full, 0)) && isSeparator (charAt (full, 1))) || ! juce::File::isAbsolutePath (full))
            return {};

        return file;
    }
} // namespace

std::optional<juce::String> walkPathWithin (const juce::String& path)
{
    juce::StringArray pieces;
    juce::String piece;

    // Each piece between separators, either kind: none for an empty one ("a//b"), nor for ".", a step back for "..", which
    // may not climb above where the walk started; a piece of dots and spaces alone, which Windows may read as a step, is no
    // name.
    const auto take = [&pieces] (const juce::String& each)
    {
        if (each.isEmpty() || each == ".")
            return true;

        if (each == "..")
        {
            if (pieces.isEmpty())
                return false;

            pieces.remove (pieces.size() - 1);
            return true;
        }

        if (each.containsOnly (". "))
            return false;

        pieces.add (each);
        return true;
    };

    for (const auto character : path)
    {
        if (isSeparator (character))
        {
            if (! take (std::exchange (piece, {})))
                return std::nullopt;
        }
        else
        {
            piece += character;
        }
    }

    if (! take (piece))
        return std::nullopt;

    return pieces.joinIntoString ("/");
}

juce::String writeSongPath (const juce::File& file, const juce::File& projectFolder)
{
    if (projectFolder != juce::File() && file.isAChildOf (projectFolder))
        return file.getRelativePathFrom (projectFolder).replaceCharacter ('\\', '/');

    if (const auto home = findHomeFolder(); home != juce::File() && file.isAChildOf (home))
        if (const auto path = homePrefix + file.getRelativePathFrom (home).replaceCharacter ('\\', '/'); isHomePath (path))
            return path;

    return file.getFullPathName();
}

juce::File readSongPath (const juce::String& path, const juce::File& projectFolder)
{
    // Every path walked first, so that juce::File is handed one that stays where it starts, under its folder or its root: JUCE
    // takes away a ".." with the piece before it whatever that is, a drive or a root among them, and keeps empty pieces, so
    // that "~/a/../../../..//server/share" from a home folder of three pieces, or "C:/..//server/share", made a network path,
    // and one that climbs past the drive a relative path, which juce::File asserts against. JUCE workaround W66
    // (docs/juce-workarounds.md).
    if (path.isEmpty())
        return {};

    // From the home folder: within it, or none. Wherever that folder is, a share among them: it is this computer's own, as
    // the project's folder below is the one the user opened, so a path within either asks Windows no share it hasn't asked.
    if (path.startsWithChar ('~'))
    {
        const auto walked = walkHomePath (path);
        const auto home = findHomeFolder();

        if (! walked.has_value() || home == juce::File())
            return {};

        const auto file = home.getChildFile (*walked);
        return file.isAChildOf (home) ? file : juce::File();
    }

    // A full path: this system's, from its root; one of another system's (a drive on Linux) names none here.
    if (looksFull (path))
    {
        const auto full = splitFullPath (path);

        if (! full.has_value() || ! juce::File::isAbsolutePath (full->first))
            return {};

        return keepIfLocal (makeFileOfFullPath (full->first + full->second));
    }

    // Within the project's folder, or none, wherever the project is (on a share too: above).
    if (projectFolder == juce::File())
        return {};

    const auto walked = walkPathWithin (path);

    if (! walked.has_value() || walked->isEmpty() || startsAsFullPath (*walked))
        return {};

    const auto file = projectFolder.getChildFile (*walked);
    return file.isAChildOf (projectFolder) ? file : juce::File();
}

juce::File getHomeFolder()
{
    return findHomeFolder();
}

bool isHomePath (const juce::String& path)
{
    return walkHomePath (path).has_value();
}

bool isBrokenHomePath (const juce::String& path)
{
    return path.startsWithChar ('~') && ! isHomePath (path);
}

bool isFullPathWithin (const juce::String& path)
{
    return splitFullPath (path).has_value();
}

bool isWholePath (const juce::String& path)
{
    return (path.startsWithChar ('~') || looksFull (path)) && readSongPath (path) != juce::File();
}

HomeFolderForTests::HomeFolderForTests (const juce::File& folder)
{
    const std::scoped_lock lock (homeLock);
    jassert (homeForTests == juce::File()); // one at a time
    homeForTests = folder;
}

HomeFolderForTests::~HomeFolderForTests()
{
    const std::scoped_lock lock (homeLock);
    homeForTests = juce::File();
}
} // namespace phazite

namespace phazite
{
bool isReservedFileName (const juce::String& name)
{
    const auto stem = name.upToFirstOccurrenceOf (".", false, false).trimEnd().toUpperCase();

    if (stem == "CON" || stem == "PRN" || stem == "AUX" || stem == "NUL" || stem == "CONIN$" || stem == "CONOUT$")
        return true;

    if (stem.length() != 4 || ! (stem.startsWith ("COM") || stem.startsWith ("LPT")))
        return false;

    const auto last = stem[3];
    return juce::CharacterFunctions::isDigit (last) || last == (juce::juce_wchar) 0x00b9 || last == (juce::juce_wchar) 0x00b2
           || last == (juce::juce_wchar) 0x00b3;
}

juce::String makeUsableFileName (const juce::String& name)
{
    auto legal = juce::File::createLegalFileName (name);

    // Dots alone are a step along a path ("..": the folder above), not a name; with spaces too, as Windows drops a name's
    // trailing dots and spaces (".. " is ".." there).
    if (legal.containsChar ('.') && legal.containsOnly (". "))
        legal = legal.replaceCharacter ('.', '_');

    // On Linux and macOS a path that begins with "~" starts at a user's home folder, for juce::File too.
    if (legal.startsWithChar ('~'))
        legal = "_" + legal.substring (1);

    // A name's trailing dots and spaces left out on every system, as Windows leaves them out (but of spaces alone).
    if (const auto trimmed = legal.trimCharactersAtEnd (". "); trimmed.isNotEmpty())
        legal = trimmed;

    if (! isReservedFileName (legal))
        return legal;

    // After what comes before its first dot, which is what Windows looks at.
    const auto dot = legal.indexOfChar ('.');
    return dot < 0 ? legal.trimEnd() + "_" : legal.substring (0, dot).trimEnd() + "_" + legal.substring (dot);
}
} // namespace phazite
