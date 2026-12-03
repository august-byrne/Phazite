// SPDX-License-Identifier: AGPL-3.0-or-later
// A file written whole or not at all (src/model/base/WholeFile.h): what the project file and the versions' files are
// written with; and a file copied so.
#include "TestHelpers.h"
#include "model/base/WholeFile.h"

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
    CHECK (result.getErrorMessage().contains ("cancelled"));
    CHECK (asked == 2);
    CHECK (writtenWhenStopped > 0);
    CHECK (writtenWhenStopped < (juce::int64) bytes.getSize());
    CHECK_FALSE (stopped.exists());

    // One it can't make (a folder that isn't there) fails, and makes nothing; nor does a file that isn't there.
    CHECK (phazite::copyWholeFile (from, temp.folder.getChildFile ("Gone").getChildFile ("Copy.wav"), nullptr).failed());
    CHECK (phazite::copyWholeFile (temp.folder.getChildFile ("None.wav"), temp.folder.getChildFile ("Of None.wav"), nullptr).failed());
    CHECK (getFileNames (temp.folder) == juce::StringArray { "Bounce.wav", "Copy.wav" });
}
