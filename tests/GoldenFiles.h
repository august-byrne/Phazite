// SPDX-License-Identifier: AGPL-3.0-or-later
// Golden files: what Phazite makes (saved projects, the levels of renders, and what the model's commands are and do),
// compared with files committed in tests/golden, so that a change to what Phazite saves or plays, to its commands, or to
// how it opens projects saved by earlier versions, fails a test that lists each difference. A refactoring must leave
// them as they are. A change meant to alter them regenerates them: run the golden tests (--test-suite=golden) with the
// environment variable PHAZITE_UPDATE_GOLDEN=1, never in CI, and read git diff tests/golden in full (CLAUDE.md).
//
// Saved projects are compared after normaliseProject(), which leaves out only what changes from run to run or from one
// machine to another:
//   N1  linkID values (shared by a clip and its aliases) become link-1, link-2... in document order
//   N2  backslashes in 'source' paths become '/', and the project folder's absolute path becomes $PROJECT
//   N3  decimal numbers are written with 7 significant digits (std::chars_format::general), -0 as 0; never the
//       values of id, colour, name, source and linkID
//   N4  each element's children are sorted, stably, by tag: only siblings with different tags change places, so the
//       order of tracks, clips, devices, notes and points within them is always compared
//   N5  attributes are sorted by name
//   N6  an empty element (no attributes, no children) goes only if its tag is in getDroppableEmptyTags(): any other
//       empty element appearing or vanishing is a difference
//   N7  the song's versionsBranch and versionsBase (where it stands in the project's versions, ids made anew in each run)
//       become $BRANCH and $VERSION
#pragma once

#include "TestHelpers.h"
#include "UiTestHelpers.h"
#include "model/base/Song.h"

#include <cstddef>
#include <functional>
#include <map>
#include <memory>

namespace phazite
{
struct SongState;
}

namespace phazite::test
{
// <repository>/tests/golden: found at run time from the test executable, which every preset builds under
// build/<preset>/ in the source tree, so that no path is compiled in.
juce::File getGoldenFolder();

// True if the environment variable PHAZITE_UPDATE_GOLDEN is 1: golden files that don't match are rewritten instead
// of failing. Fails the test if the environment variable CI is set too: golden files are never updated in CI.
bool isUpdatingGoldenFiles();

// <temp>/PhaziteGoldenActual, in the system's temporary folder (getSystemTemporaryFolder()), which outlasts the run:
// where the golden tests write what Phazite made, to compare with a golden file that doesn't match it. Other users may
// own it (on Linux, every user shares the temporary folder), so a copy that can't be written there is reported instead
// of failing the test.
juce::File getActualFolder();

// Delivers the messages and runs the timers that are due for some milliseconds by the wall clock, as the app's message loop
// would: for a test where time itself passing is what it is about (a drag's auto-repeat timers, JUCE's, while the mouse
// rests), and for the benchmarks. Never as a wait for something to happen: the message thread's work is
// dispatchPendingMessages() (UiTestHelpers.h), another thread's is a condition (dispatchMessagesUntil()), and a timeout
// Phazite reads from the clock is reached by holding the clock and moving it on (HeldClock, TestHelpers.h).
void settle (int milliseconds = 250);

// An XML file, which must be a document.
std::unique_ptr<juce::XmlElement> readXml (const juce::File&);

//==============================================================================
// The tags of empty elements that may come or go between a save and the next one of the reopened project: none, so
// that a read that adds an empty element of Phazite's (PHAZITE, PIANOROLL, LASTKEY) shows.
const juce::StringArray& getDroppableEmptyTags();

// A saved project without what varies between runs and machines (N1 to N6 above). projectFolder is the folder of the
// project the save belongs to, whose path becomes $PROJECT.
std::unique_ptr<juce::XmlElement> normaliseProject (const juce::XmlElement& saved, const juce::File& projectFolder,
                                                    const juce::StringArray& droppableEmptyTags = getDroppableEmptyTags());

// A saved project file, read and normalised (its folder is the project's).
std::unique_ptr<juce::XmlElement> readNormalisedProject (const juce::File& projectFile);

//==============================================================================
struct XmlComparison
{
    bool actualMayAdd = false; // attributes and children only the actual one has aren't differences
    int maxDifferences = 40;   // the most lines findDifferences() returns
};

// The differences between two normalised projects, one per line, at most maxDifferences, each with its path:
//   PHAZITE/TRACKS/TRACK#1015/TRACK#1004@height: expected "96", got "64"
//   PHAZITE/PIANOROLL: missing
// An element in a path is TAG#id if it has an id, otherwise TAG[n] among its siblings of that tag without one, or
// just TAG if it is the only one. Children are matched by those keys; two values are the same if their texts are, or
// if both are decimal numbers (N3) that differ by at most a millionth of the larger.
juce::StringArray findDifferences (const juce::XmlElement& expected, const juce::XmlElement& actual, XmlComparison = {});

// Shortens a list of more than maxDifferences differences (at least one) to that many lines: the first ones, and a line
// saying that more weren't listed, which a failure report counts as "more than ... differences".
void limitDifferences (juce::StringArray& differences, int maxDifferences);

// The lines in which a golden text and Phazite's differ, by number, at most maxDifferences (limitDifferences()):
//   line 31: expected "track.pin | ...", got "track.collapse | ..."
// Lines are compared exactly; a line one text has and the other hasn't is missing or unexpected.
juce::StringArray compareLines (const juce::String& expected, const juce::String& actual, int maxDifferences);

// A normalised project as a golden file: an XML header, a comment saying what it is and how to regenerate it, and each
// attribute on a line of its own, with "\n" line ends and one at the end.
juce::String toGoldenText (const juce::XmlElement& normalised, const juce::String& about);

//==============================================================================
// Checks (one CHECK) that two normalised saves are the same project, listing the differences if not. "what" says how
// the actual one came about: "reopened and saved".
void checkSameProject (const juce::String& what, const juce::XmlElement& expected, const juce::XmlElement& actual, XmlComparison = {});

// Checks (one CHECK) that a normalised project matches the golden file tests/golden/<relativePath>, listing the
// differences and where Phazite's output went if not. Phazite's output is always written to
// <temp>/PhaziteGoldenActual/<relativePath>, or the report says it couldn't be. While updating, a golden file that is
// missing or differs is rewritten.
void checkProjectGolden (const juce::String& relativePath, const juce::XmlElement& normalised, const juce::String& about);

// The same for a golden text file: compareTexts lists the differences between the golden text and Phazite's (both with
// "\n" line ends).
void checkGoldenText (const juce::String& relativePath, const juce::String& actualText,
                      const std::function<juce::StringArray (const juce::String& expected, const juce::String& actual)>& compareTexts);

//==============================================================================
// No personal data in saved projects (docs/design.md, section 22).

// The values in an XML document (attribute values and text, at every depth) that hold one of the names as a whole
// word, ignoring case, in document order, each with its path as findDifferences() writes it:
//   PHAZITE@savedBy: "Tim Smith"
//   PHAZITE/TRACKS/TRACK#1003/CLIP#1010@file: "C:\Users\tim\Music\Tone.wav"
// Values are read from the XML, so a letter that JUCE writes as a character reference (every letter outside ASCII,
// such as &#233;) counts as itself. Tags and attribute names aren't searched: they are Phazite's own.
// A whole word has no letter or digit just before or after it, so "tim" counts between path separators and before an
// apostrophe, but not in TIMESIGNATURE, savedTime or "Timeline".
juce::StringArray findValuesNaming (const juce::XmlElement&, const juce::StringArray& names);

// Checks (one CHECK) that no value in a save names the person running the tests, listing each value that does (as
// findValuesNaming() finds them). The names are their full name and their login name (part of their home folder's
// path), trimmed, of 3 or more characters: a shorter one is too likely to be a word of the project itself, such as
// "it" in a section's tip. "what" says which save it is: "The first save". Pass the save as written, not normalised:
// normaliseProject() replaces the project folder's path, which can hold the login name.
void checkNoUserName (const juce::String& what, const juce::XmlElement& save);

//==============================================================================
// One of the built-in devices that the device list offers (phazite::getDeviceTypes()), by its type, such as
// phazite::devices::Reverb::typeID, made as the browser makes it (TestDeviceValues.h): put on a channel after its devices, as
// a track's instrument in place of the one it had, or on a new return track with a send to it from a track, in the
// caller's step. Its ID, or the return's, REQUIRE'd valid.
DeviceID addBuiltInDevice (Song&, TrackID channel, const char* typeID);
DeviceID setBuiltInInstrument (Song&, TrackID, const char* typeID);
TrackID addReturnWithBuiltInEffect (Song&, TrackID sender, const char* typeID);

//==============================================================================
// A song as the versions' golden numbers pin it (tests/golden/versions/): its project file's text normalised as a saved
// project is (N1 to N7 above, with soundsFolder as the project's folder, and "$SOUNDS/" where the song names a file in it,
// from the home folder or in full, whichever separator follows: a run's own temporary folder), by the first 16 digits of its
// SHA-256 and its length in bytes.
struct SongFingerprint
{
    juce::String sha256;
    std::size_t length = 0;
};

SongFingerprint takeSongFingerprint (const SongState&, const juce::File& soundsFolder);

// While one lives, the normalised text of every song takeSongFingerprint() takes, whole, by its SHA-256's 16 digits: what
// checkGoldenText() shows of a fingerprint that doesn't match its golden file, so that a run on another system says what of
// the song differs. One at a time.
struct FingerprintTexts
{
    FingerprintTexts();
    ~FingerprintTexts();
    FingerprintTexts (const FingerprintTexts&) = delete;
    FingerprintTexts& operator= (const FingerprintTexts&) = delete;

    std::map<juce::String, juce::String> texts;
};

// checkGoldenText() of a golden file of fingerprints. Where it doesn't match, each text is written beside Phazite's output
// (<relativePath>.texts/<sha256>.xml), and the report shows the whole text of each fingerprint on the first differing line
// that the golden line hasn't (none where the two lines hold the same fingerprints: an order or a label differs).
void checkGoldenText (const juce::String& relativePath, const juce::String& actualText,
                      const std::function<juce::StringArray (const juce::String& expected, const juce::String& actual)>& compareTexts,
                      const FingerprintTexts&);
} // namespace phazite::test
