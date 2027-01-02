// SPDX-License-Identifier: AGPL-3.0-or-later
// A file written whole or not at all (src/song/base/WholeFile.h): what the project file and the versions' files are
// written with; and a file copied so.
#include "TestHelpers.h"
#include "song/base/WholeFile.h"

#include <atomic>
#include <functional>

namespace
{
using phazite::test::TemporaryFolder;

juce::StringArray getFileNames (const juce::File& folder)
{
    juce::StringArray names;

    for (const auto& file : folder.findChildFiles (juce::File::findFilesAndDirectories, false)) // hidden ones too
        names.add (file.getFileName());

    names.sort (false);
    return names;
}
} // namespace

TEST_CASE ("A file is written whole: a new one made and an old one replaced, with nothing left beside it")
{
    TemporaryFolder temp;
    const auto file = temp.folder.getChildFile ("Song.phazite");

    const juce::String first ("the first");
    REQUIRE (phazite::writeWholeFile (file, first.toRawUTF8(), first.getNumBytesAsUTF8()).wasOk());
    CHECK (file.loadFileAsString() == first);

    // Through a stream, as text is written; and longer than the stream's buffer, which goes to the file in pieces.
    juce::String second;

    for (int i = 0; i < 20000; ++i)
        second << "line " << i << "\n";

    REQUIRE (
        phazite::writeWholeFile (file, [&second] (juce::OutputStream& out) { return out.writeText (second, false, false, "\n"); }).wasOk());
    CHECK (file.loadFileAsString() == second);

    // Nothing at all is a file too.
    REQUIRE (phazite::writeWholeFile (file, nullptr, 0).wasOk());
    CHECK (file.existsAsFile());
    CHECK (file.getSize() == 0);

    CHECK (getFileNames (temp.folder) == juce::StringArray { "Song.phazite" });
}

// What writes it says it failed, here. That the stream's own failure (a full disk) and a file shorter on the disk than what
// was written fail it the same way isn't tested: no test fills a disk.
TEST_CASE ("A write that fails midway leaves the file as it was, says so, and leaves nothing beside it")
{
    TemporaryFolder temp;
    const auto file = temp.folder.getChildFile ("Song.phazite");
    const juce::String saved ("what was saved before");
    REQUIRE (file.replaceWithText (saved));

    // As a disk that fills up: some of it written, then a write that doesn't work.
    const auto result = phazite::writeWholeFile (file,
                                                 [] (juce::OutputStream& out)
                                                 {
                                                     out << "half of what";
                                                     return false;
                                                 });

    CHECK (result.failed());
    CHECK (result.getErrorMessage().isNotEmpty());
    CHECK (file.loadFileAsString() == saved);
    CHECK (getFileNames (temp.folder) == juce::StringArray { "Song.phazite" });

    // And none is made where there was none.
    const auto other = temp.folder.getChildFile ("Other.phazite");
    CHECK (phazite::writeWholeFile (other, [] (juce::OutputStream&) { return false; }).failed());
    CHECK_FALSE (other.exists());
    CHECK (getFileNames (temp.folder) == juce::StringArray { "Song.phazite" });
}

TEST_CASE ("A file that can't be written beside, or can't be replaced, fails and leaves what is there")
{
    TemporaryFolder temp;
    const juce::String text ("a song");

    // A folder that isn't there, and a file where the folder goes.
    const auto missing = temp.folder.getChildFile ("Gone").getChildFile ("Song.phazite");
    CHECK (phazite::writeWholeFile (missing, text.toRawUTF8(), text.getNumBytesAsUTF8()).failed());
    CHECK_FALSE (missing.getParentDirectory().exists());

    const auto notAFolder = temp.folder.getChildFile ("File");
    REQUIRE (notAFolder.replaceWithText ("in the way"));
    CHECK (phazite::writeWholeFile (notAFolder.getChildFile ("Song.phazite"), text.toRawUTF8(), text.getNumBytesAsUTF8()).failed());
    CHECK (notAFolder.loadFileAsString() == "in the way");

    // A folder of the file's name, which a file can't take the place of.
    const auto folder = temp.folder.getChildFile ("Song.phazite");
    REQUIRE (folder.createDirectory().wasOk());
    REQUIRE (folder.getChildFile ("Kept").replaceWithText ("kept"));
    CHECK (phazite::writeWholeFile (folder, text.toRawUTF8(), text.getNumBytesAsUTF8()).failed());
    CHECK (folder.isDirectory());
    CHECK (folder.getChildFile ("Kept").existsAsFile());
    CHECK (getFileNames (temp.folder) == juce::StringArray { "File", "Song.phazite" });
}

TEST_CASE ("A file is copied whole, a piece at a time, with its time of change; stopped between pieces, it leaves nothing")
{
    TemporaryFolder temp;
    const auto from = temp.folder.getChildFile ("Bounce.wav");
    juce::MemoryBlock bytes ((size_t) (3 << 20) + 12345);

    for (size_t i = 0; i < bytes.getSize(); ++i)
        bytes[i] = (char) (i * 7);

    REQUIRE (from.replaceWithData (bytes.getData(), bytes.getSize()));
    REQUIRE (from.setLastModificationTime (juce::Time (2026, 10, 1, 12, 0)));

    // Whole: what it copied counted, its time of change kept.
    const auto copy = temp.folder.getChildFile ("Copy.wav");
    std::atomic<juce::int64> copied { 0 };
    REQUIRE (phazite::copyWholeFile (from, copy, nullptr, &copied).wasOk());
    juce::MemoryBlock read;
    REQUIRE (copy.loadFileAsData (read));
    CHECK (read == bytes);
    CHECK (copied.load() == (juce::int64) bytes.getSize());
    CHECK (copy.getLastModificationTime() == from.getLastModificationTime());

    // Stopped once its first piece is written (asked between pieces, before the first too): it ends there, part of the way,
    // says so, and leaves no part of the copy.
    const auto stopped = temp.folder.getChildFile ("Stopped.wav");
    auto asked = 0;
    juce::int64 writtenWhenStopped = -1;
    phazite::setFileCopyPieceHook ([&stopped, &writtenWhenStopped] (const std::function<bool()>&)
                                   { writtenWhenStopped = stopped.getSize(); });
    const juce::ScopeGuard noHook { [] { phazite::setFileCopyPieceHook (nullptr); } };
    const auto result = phazite::copyWholeFile (from, stopped, [&asked] { return ++asked > 1; });
    CHECK (result.failed());
    CHECK (result.getErrorMessage().contains ("canceled"));
    CHECK (asked == 2);
    CHECK (writtenWhenStopped > 0);
    CHECK (writtenWhenStopped < (juce::int64) bytes.getSize());
    CHECK_FALSE (stopped.exists());

    // One it can't make (a folder that isn't there) fails, and makes nothing; nor does a file that isn't there.
    CHECK (phazite::copyWholeFile (from, temp.folder.getChildFile ("Gone").getChildFile ("Copy.wav"), nullptr).failed());
    CHECK (phazite::copyWholeFile (temp.folder.getChildFile ("None.wav"), temp.folder.getChildFile ("Of None.wav"), nullptr).failed());
    CHECK (getFileNames (temp.folder) == juce::StringArray { "Bounce.wav", "Copy.wav" });
}

TEST_CASE ("A file named after another is in its folder whatever its name begins with, and a whole file written there stays there")
{
    // Known bug 315: on Linux and macOS a name that begins with "~" is a user's home folder to getChildFile(), whichever
    // folder it is asked of. (On Windows it never was: there this says that the names are joined as they were.)
    TemporaryFolder temp;
    const auto folder = temp.folder.getFullPathName() + juce::File::getSeparatorString();

    for (const juce::String name : { "~Song", "~", ".Song", "..Song", "Song", "Song (2)" })
    {
        CAPTURE (name);
        const auto file = phazite::getFileIn (temp.folder, name + ".wav");
        CHECK (file.getFullPathName() == folder + name + ".wav");
        CHECK (phazite::getNewFileIn (temp.folder, name, ".wav") == file); // none there yet
        CHECK (phazite::getTemporaryFileBeside (file).getFullPathName().startsWith (folder + name + "_temp"));

        REQUIRE (phazite::writeWholeFile (file, "whole", 5).wasOk());
        CHECK (file.loadFileAsString() == "whole");
        CHECK (getFileNames (temp.folder) == juce::StringArray { name + ".wav" });

        const auto another = phazite::getNewFileIn (temp.folder, name, ".wav");
        CHECK (another != file);
        CHECK (another.getParentDirectory() == temp.folder);
        CHECK_FALSE (another.exists());
        REQUIRE (file.deleteFile());
    }
}

TEST_CASE ("A path as a song holds it names a file under the user's home folder from there, ~/, and reads it back there")
{
    // People post their projects in public, and a full path under the home folder names the user ("C:\Users\<name>\...").
    TemporaryFolder temp;
    const auto home = temp.folder.getChildFile ("Home of someone");
    const auto project = temp.folder.getChildFile ("Projects").getChildFile ("Song");
    REQUIRE (home.createDirectory().wasOk());
    const phazite::HomeFolderForTests standIn (home);

    // Within the project's folder: relative to it, though it is under the home folder too.
    const auto inProject = home.getChildFile ("Projects").getChildFile ("Song").getChildFile ("Audio").getChildFile ("Take 1.wav");
    CHECK (phazite::writeSongPath (inProject, inProject.getParentDirectory().getParentDirectory()) == "Audio/Take 1.wav");
    CHECK (phazite::writeSongPath (project.getChildFile ("Audio/Kick.wav"), project) == "Audio/Kick.wav");
    CHECK (phazite::readSongPath ("Audio/Kick.wav", project) == project.getChildFile ("Audio/Kick.wav"));

    // Under the home folder: from it, with / whatever the system, and nothing of the home folder's own path.
    const auto music = home.getChildFile ("Music").getChildFile ("Drums").getChildFile ("Kick.wav");
    const auto written = phazite::writeSongPath (music, project);
    CHECK (written == "~/Music/Drums/Kick.wav");
    CHECK_FALSE (written.contains (home.getFileName()));
    CHECK (phazite::writeSongPath (music) == "~/Music/Drums/Kick.wav"); // a plug-in's, with no project
    CHECK (phazite::readSongPath (written, project) == music);
    CHECK (phazite::readSongPath (written) == music);
    CHECK (phazite::isHomePath (written));
    CHECK (phazite::isWholePath (written));

    // Elsewhere: its full path, as it is, read back as itself.
    const auto elsewhere = temp.folder.getChildFile ("Samples").getChildFile ("Snare.wav");
    CHECK (phazite::writeSongPath (elsewhere, project) == elsewhere.getFullPathName());
    CHECK (phazite::readSongPath (elsewhere.getFullPathName(), project) == elsewhere);
    CHECK_FALSE (phazite::isHomePath (elsewhere.getFullPathName()));
    CHECK (phazite::isWholePath (elsewhere.getFullPathName()));

    // One that climbs out of the home folder names none, as no such path is written from it; nor does "~/" alone; a relative
    // one without a project names none, and none names none.
    CHECK (phazite::readSongPath ("~/../Samples/Snare.wav") == juce::File());
    CHECK_FALSE (phazite::isHomePath ("~/../Samples/Snare.wav"));
    CHECK (phazite::isBrokenHomePath ("~/../Samples/Snare.wav"));
    CHECK (phazite::readSongPath ("~/Music/../Samples/Vox.wav") == home.getChildFile ("Samples").getChildFile ("Vox.wav"));
    CHECK (phazite::readSongPath ("~/") == juce::File());
    CHECK_FALSE (phazite::isHomePath ("~/"));
    CHECK (phazite::readSongPath ("Audio/Kick.wav") == juce::File());
    CHECK (phazite::readSongPath ({}, project) == juce::File());
    CHECK_FALSE (phazite::isWholePath ("Audio/Kick.wav"));
    CHECK_FALSE (phazite::isHomePath ("~Music/Kick.wav"));
}

TEST_CASE ("No path is written or read from the home folder where the home folder is a root, or no folder at all")
{
    // HOME=/ (a service's, on Linux) would write every full path as one from the home folder ("~/usr/..."), which another
    // computer reads under its own home folder.
    TemporaryFolder temp;
    auto root = temp.folder;

    while (! root.isRoot())
        root = root.getParentDirectory();

    const auto file = temp.folder.getChildFile ("Samples").getChildFile ("Kick.wav");

    for (const auto& home : { root, temp.folder.getChildFile ("No folder") })
    {
        INFO (home.getFullPathName().toStdString());
        const phazite::HomeFolderForTests standIn (home);
        CHECK (phazite::writeSongPath (file) == file.getFullPathName());
        CHECK (phazite::readSongPath ("~/Samples/Kick.wav") == juce::File());
    }
}

TEST_CASE ("A path's pieces are walked from where it starts, never above it")
{
    // What every path from a file goes through before juce::File sees it (JUCE workaround W66).
    using phazite::walkPathWithin;
    CHECK (walkPathWithin ("Audio/./Takes/../Kick.wav") == std::optional<juce::String> ("Audio/Kick.wav"));
    CHECK (walkPathWithin ("Audio//Takes\\Kick.wav") == std::optional<juce::String> ("Audio/Takes/Kick.wav"));
    CHECK (walkPathWithin ("//server/share") == std::optional<juce::String> ("server/share")); // its root is the caller's to judge
    CHECK (walkPathWithin ("Audio/..") == std::optional<juce::String> (""));
    CHECK (walkPathWithin ("") == std::optional<juce::String> (""));
    CHECK (walkPathWithin ("x.wav:stream") == std::optional<juce::String> ("x.wav:stream"));
    CHECK_FALSE (walkPathWithin ("..").has_value());
    CHECK_FALSE (walkPathWithin ("Audio/../../Kick.wav").has_value());
    CHECK_FALSE (walkPathWithin ("a/../../../..///server/share/x.wav").has_value());
    CHECK_FALSE (walkPathWithin ("Audio/.../Kick.wav").has_value()); // dots alone, which Windows may read as a step
    CHECK_FALSE (walkPathWithin ("Audio/.. /Kick.wav").has_value());
    CHECK_FALSE (walkPathWithin ("Audio/ /Kick.wav").has_value());
}

TEST_CASE ("A path from a file is judged by where it leads: no climb past a folder or a root reaches a share, another drive or "
           "a relative path")
{
    // "~/a/../../../..///server/share/x.wav" from a home folder of three pieces comes out of juce::File::getChildFile() as
    // "\\server\share\x.wav" (JUCE's removeEllipsis() takes a drive or a root away with a ".." and keeps empty pieces), and
    // one more ".." leaves a relative path, which juce::File asserts against: a path is walked before a file is made of it.
    TemporaryFolder temp;
    const auto home = temp.folder.getChildFile ("Home");
    const auto project = temp.folder.getChildFile ("Projects").getChildFile ("Song");
    REQUIRE (home.createDirectory().wasOk());
    REQUIRE (project.createDirectory().wasOk());
    const phazite::HomeFolderForTests standIn (home);

    const auto isNetwork = [] (const juce::File& file)
    {
        const auto full = file.getFullPathName();
        return full.length() >= 2 && (full[0] == '/' || full[0] == '\\') && (full[1] == '/' || full[1] == '\\');
    };

    // The home folder's depth, in pieces, and the climbs around it: as many ".." as reach its root, one fewer and one more,
    // and every count between, as one file can hold them all.
    juce::StringArray pieces;
    pieces.addTokens (home.getFullPathName(), "/\\", {});
    pieces.removeEmptyStrings();
    const auto climbs = pieces.size() + 1; // "a" and each piece of the home folder's

    for (int count = 1; count <= climbs + 1; ++count)
    {
        juce::String up;

        for (int i = 0; i < count; ++i)
            up << "../";

        for (const juce::String tail : { "//server/share/x.wav", "//?/UNC/server/share/x.wav", "//./pipe/x", "D:/x.wav", "C:/x.wav" })
        {
            const auto text = "~/a/" + up + tail;
            INFO (text.toStdString());
            const auto file = phazite::readSongPath (text, project);
            CHECK_FALSE (isNetwork (file));
            CHECK ((file == juce::File() || file.isAChildOf (home)));

            if (count >= 2) // past "a": out of the home folder, so no path from it
            {
                CHECK (file == juce::File());
                CHECK_FALSE (phazite::isHomePath (text));
                CHECK (phazite::isBrokenHomePath (text));
            }

            // As a full path from a root, and as a path within the project.
            for (const auto& other : { "/" + up + tail, "C:/" + up + tail, up + tail, "Audio/" + up + tail })
            {
                INFO (other.toStdString());
                const auto otherFile = phazite::readSongPath (other, project);
                CHECK_FALSE (isNetwork (otherFile));
                CHECK ((otherFile == juce::File() || otherFile.isAChildOf (project)));
            }
        }
    }

    // Full paths that climb above their root, network paths in every spelling, a drive's path with no root: none.
    for (const juce::String text : { "C:/..///server/share/x.wav", "/..///server/share/x.wav", "//server/share/x.wav",
                                     "\\\\server\\share\\x.wav", "//?/UNC/server/share/x.wav", "//./pipe/x", "C:x.wav" })
    {
        INFO (text.toStdString());
        CHECK (phazite::readSongPath (text, project) == juce::File());
        CHECK_FALSE (phazite::isFullPathWithin (text));
        CHECK_FALSE (phazite::isWholePath (text));
    }

    CHECK (phazite::isFullPathWithin ("C:/Samples/Kick.wav"));
    CHECK (phazite::isFullPathWithin ("/usr/share/sounds/Kick.wav"));
    CHECK (phazite::readSongPath (temp.folder.getChildFile ("Samples").getFullPathName() + "/../Samples/Kick.wav")
           == temp.folder.getChildFile ("Samples").getChildFile ("Kick.wav"));

    // From the home folder: a ':' second in its rest, as juce::File takes for a drive ("1:" too), "~" alone or "~/" alone.
    for (const juce::String text : { "~/1:/x.wav", "~/C:/x.wav", "~/~/x.wav", "~x.wav", "~", "~/" })
    {
        INFO (text.toStdString());
        CHECK (phazite::readSongPath (text, project) == juce::File());
        CHECK_FALSE (phazite::isHomePath (text));
        CHECK (phazite::isBrokenHomePath (text));
    }

    // Within the project: by where it leads, as before.
    CHECK (phazite::readSongPath ("Audio/../Audio/Kick.wav", project) == project.getChildFile ("Audio").getChildFile ("Kick.wav"));
    CHECK (phazite::readSongPath ("../outside.wav", project) == juce::File());
    CHECK (phazite::readSongPath ("Audio/../../outside.wav", project) == juce::File());
}

#if JUCE_WINDOWS
TEST_CASE ("A path within a project's folder on a network share is read from there; a full path to a share still isn't")
{
    // The project's folder is the one the user opened, a share's too: a path within it asks Windows no share it hasn't
    // asked already. Nothing here asks the file system, so no share is needed.
    const juce::File project ("\\\\server\\share\\Projects\\Song");
    CHECK (phazite::readSongPath ("Audio/Kick.wav", project) == project.getChildFile ("Audio").getChildFile ("Kick.wav"));
    CHECK (phazite::readSongPath ("Audio/../Audio/Kick.wav", project) == project.getChildFile ("Audio").getChildFile ("Kick.wav"));
    CHECK (phazite::readSongPath ("../Kick.wav", project) == juce::File());
    CHECK (phazite::readSongPath ("Audio/../../Kick.wav", project) == juce::File());

    // A full one to a share, even to that one, is none: it is what someone else's file could name.
    CHECK (phazite::readSongPath ("\\\\server\\share\\Projects\\Song\\Audio\\Kick.wav", project) == juce::File());
    CHECK (phazite::readSongPath ("//server/share/Projects/Song/Audio/Kick.wav", project) == juce::File());

    // And "\\?\" with a local folder, a network path by its spelling: within the project, read from there.
    const TemporaryFolder temp;
    const juce::File local ("\\\\?\\" + temp.folder.getFullPathName());
    CHECK (phazite::readSongPath ("Audio/Kick.wav", local) == local.getChildFile ("Audio").getChildFile ("Kick.wav"));

    // The home folder there too (a home folder on a share, as some offices have them).
    const auto home = local.getChildFile ("Home");
    REQUIRE (home.createDirectory().wasOk());
    const phazite::HomeFolderForTests standIn (home);
    CHECK (phazite::readSongPath ("~/Music/Kick.wav") == home.getChildFile ("Music").getChildFile ("Kick.wav"));
}
#endif
