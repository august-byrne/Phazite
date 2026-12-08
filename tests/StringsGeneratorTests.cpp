// SPDX-License-Identifier: AGPL-3.0-or-later
// The generator of the strings table's headers (cmake/Strings.cmake), run as the build runs it on a small file in a
// temporary folder: what it writes, that it leaves a header it would write the same untouched, and each mistake it refuses
// with the file, the key and the reason, which a writer reads in the build's output.
#include "GoldenFiles.h"
#include "TestHelpers.h"

using namespace phazite::test;

namespace
{
const char* const goodText = R"({
  "save": "Save",
  "save_note": "A button, ending in a backslash\\",
  "accented": "Café",
  "couldntOpen": "Couldn't open {{file}}: {{reason}}",
  "moved_one": "Moved {{count}} note to {{lane}}",
  "moved_other": "Moved {{count}} notes to {{lane}}",
  "track": {
    "add": "Add Track"
  }
}
)";

struct Run
{
    int exitCode = -1;
    juce::String output; // with every run of white space made one space, as CMake wraps its messages
};

Run generate (const juce::File& input, const juce::File& header, const juce::String& area = "test-area")
{
    const auto script = getGoldenFolder().getParentDirectory().getParentDirectory().getChildFile ("cmake").getChildFile ("Strings.cmake");
    REQUIRE (script.existsAsFile());

    juce::ChildProcess cmake;
    REQUIRE (cmake.start (
        juce::StringArray { PHAZITE_CMAKE_COMMAND, "-DAREA=" + area, "-DINPUT=" + input.getFullPathName().replaceCharacter ('\\', '/'),
                            "-DOUTPUT=" + header.getFullPathName().replaceCharacter ('\\', '/'), "-P", script.getFullPathName() },
        juce::ChildProcess::wantStdOut | juce::ChildProcess::wantStdErr));
    Run run;
    run.output = cmake.readAllProcessOutput(); // until it has ended
    REQUIRE (cmake.waitForProcessToFinish (phazite::test::hangTimeout));
    run.exitCode = (int) cmake.getExitCode();
    auto words = juce::StringArray::fromTokens (run.output, " \t\r\n", "");
    words.removeEmptyStrings();
    run.output = words.joinIntoString (" ");
    return run;
}

void write (const juce::File& file, const juce::String& text)
{
    REQUIRE (file.replaceWithText (text, false, false, "\n"));
}
} // namespace

TEST_CASE ("The strings' generator writes each text as C++, and leaves a header it would write the same as it is")
{
    TemporaryFolder temporary;
    const auto input = temporary.folder.getChildFile ("test-area.json");
    write (input, juce::CharPointer_UTF8 (goodText));
    const auto header = temporary.folder.getChildFile ("test-area.h");

    const auto first = generate (input, header);
    CAPTURE (first.output);
    REQUIRE (first.exitCode == 0);

    // The keys in the order CMake's reader lists them, its names' order, each text numbered in it.
    const auto text = header.loadFileAsString().replace ("\r\n", "\n");
    CHECK (text.contains ("namespace phazite::text::test::area\n{\ninline constexpr ::phazite::text::Area area_ { \"test-area\", 6 };"));
    CHECK (text.contains ("// Caf\xc3\xa9\ninline constexpr ::phazite::text::Text accented { \"Caf\\303\\251\", 5, &area_, 0 };"));
    CHECK (text.contains (
        "inline constexpr ::phazite::text::Text couldntOpen_text { \"Couldn't open {{file}}: {{reason}}\", 34, &area_, 1 };\n"
        "inline ::phazite::text::Built couldntOpen (::phazite::text::Part file, ::phazite::text::Part reason)\n"
        "{\n    return ::phazite::text::fill (couldntOpen_text, { { \"file\", file }, { \"reason\", reason } });\n}"));
    CHECK (text.contains ("inline constexpr ::phazite::text::Text moved_one { \"Moved {{count}} note to {{lane}}\", 32, &area_, 2 };"));
    CHECK (text.contains ("inline constexpr ::phazite::text::Text moved_other { \"Moved {{count}} notes to {{lane}}\", 33, &area_, 3 };\n"
                          "inline ::phazite::text::Built moved (::phazite::text::Count count, ::phazite::text::Part lane)\n"));
    CHECK (text.contains ("{ { \"count\", count }, { \"lane\", lane } }"));

    // A note is a comment above its text; one that ends in a backslash loses it there, where it would join the next line,
    // the text's declaration, to the comment.
    CHECK (text.contains (
        "// A button, ending in a backslash(backslash)\n// Save\ninline constexpr ::phazite::text::Text save { \"Save\", 4, &area_, 4 };"));
    CHECK (text.contains ("namespace track\n{\n// Add Track\ninline constexpr ::phazite::text::Text add { \"Add Track\", 9, &area_, 5 };"));

    // Written again only where its text changes, so that a file saved as it was compiles nothing again.
    const auto written = juce::Time (2001, 0, 1, 0, 0);
    REQUIRE (header.setLastModificationTime (written));
    REQUIRE (generate (input, header).exitCode == 0);
    CHECK (header.getLastModificationTime() == written);

    // A file that begins with a UTF-8 byte order mark, which some editors write, reads the same.
    write (input, juce::String::fromUTF8 ("\xef\xbb\xbf") + juce::String (juce::CharPointer_UTF8 (goodText)));
    REQUIRE (generate (input, header).exitCode == 0);
    CHECK (header.getLastModificationTime() == written);
}

TEST_CASE ("The strings' generator refuses each mistake, naming the file, the key and what is wrong")
{
    struct Mistake
    {
        const char* from;
        const char* to;
        const char* says;
    };

    // clang-format off
    const Mistake mistakes[] {
        { "\"save\": \"Save\"", "\"save\" \"Save\"", "test-area.json: it isn't JSON" },
        { "\"save\": \"Save\",", "\"save\": \"Save\", // a button", "test-area.json: it has a comment, which JSON doesn't allow" },
        { "\"add\": \"Add Track\"", "\"add\": \"Add Track\",", "test-area.json: track: a comma after its last member" },
        { "\"add\": \"Add Track\"", "\"add\": \"Add Track\", \"add\": \"Add\"", "test-area.json: track.add: this key is there twice in its group." },
        { "\"save\": \"Save\"", "\"Save\": \"Save\"", "test-area.json: Save: the key \"Save\" isn't a C++ name in camelCase" },
        { "\"save\": \"Save\"", "\"save as\": \"Save\"", "isn't a C++ name in camelCase" },
        { "\"add\": \"Add Track\"", "\"add_track\": \"Add Track\"", "test-area.json: track.add_track: a key is a C++ name in camelCase, with _one, _other or _note at its end alone." },
        { "\"add\": \"Add Track\"", "\"default\": \"Add Track\"", "test-area.json: track.default: the key \"default\" is one of C++'s words or a system header's macro" },
        { "\"add\": \"Add Track\"", "\"near\": \"Add Track\"", "test-area.json: track.near: the key \"near\" is one of C++'s words or a system header's macro" },
        { "\"save\": \"Save\"", "\"save\": \"Save\", \"moved\": \"Moved\"", "test-area.json: moved: two keys make this one name in C++" },
        { "\"moved_one\": \"Moved {{count}} note to {{lane}}\",", "", "test-area.json: moved_one: the plural moved has its _other form but not its _one." },
        { "\"moved_other\": \"Moved {{count}} notes to {{lane}}\",", "", "test-area.json: moved_other: the plural moved has its _one form but not its _other." },
        { "notes to {{lane}}", "notes", "test-area.json: moved: {{lane}} is in one of the plural's forms but not in the other." },
        { "\"Save\"", "\"\"", "test-area.json: save: an empty text" },
        { "\"Save\"", "\"Save\\nAll\"", "test-area.json: save: a control character" },
        { "\"Save\"", "\"Save\\tAll\"", "test-area.json: save: a control character" },
        { "{{file}}:", "{{file:", "test-area.json: couldntOpen: a {{ or a }} that isn't a part's" },
        { "{{file}}:", "{{file}} }}:", "test-area.json: couldntOpen: a {{ or a }} that isn't a part's" },
        { "{{reason}}", "{{reason, lowercase}}", "test-area.json: couldntOpen: a part with a format after a comma" },
        { "{{reason}}", "$t(reasons.unknown)", "test-area.json: couldntOpen: $t(), i18next's text inside a text" },
        { "{{reason}}", "{{save}}", "test-area.json: couldntOpen: the part {{save}} is named as a text in its group or around it" },
        { "{{reason}}", "{{re ason}}", "test-area.json: couldntOpen: a part's name is a C++ name in camelCase" },
        { "{{reason}}", "{{new}}", "test-area.json: couldntOpen: the part \"new\" is one of C++'s words" },
        { "\"save_note\"", "\"open_note\"", "test-area.json: open_note: a note without its text: no open beside it." },
        { "\"Save\"", "5", "test-area.json: save: a value is a text (a string) or a group of texts (an object), not a NUMBER." },
        { "\"Save\"", "[ \"Save\" ]", "test-area.json: save: a value is a text (a string) or a group of texts (an object), not a ARRAY." },
        { "\"Add Track\"", "{ \"name\": \"Add Track\", \"name\": \"Add\" }", "test-area.json: track.add.name: this key is there twice in its group." },
        { "\"accented\": ", "\"count\": ", "test-area.json: moved: the text count is in the plural's group or around it, where its function's count would hide it in C++" },
        { "\"add\": \"Add Track\"", "\"count\": \"Count\", \"add_one\": \"Add Track\", \"add_other\": \"Add {{count}} Tracks\"", "test-area.json: track.add: the text count is in the plural's group or around it" },
    };
    // clang-format on

    TemporaryFolder temporary;

    for (const auto& mistake : mistakes)
    {
        CAPTURE (mistake.from);
        CAPTURE (mistake.to);

        const auto folder = temporary.folder.getNonexistentChildFile ("strings", {}, false);
        REQUIRE (folder.createDirectory());
        const auto text = juce::String (juce::CharPointer_UTF8 (goodText));
        REQUIRE (text.contains (mistake.from));
        const auto input = folder.getChildFile ("test-area.json");
        write (input, text.replace (mistake.from, mistake.to));
        const auto header = folder.getChildFile ("test-area.h");

        const auto run = generate (input, header);
        CAPTURE (run.output);
        CHECK (run.exitCode != 0);
        CHECK (run.output.contains ("Phazite's strings: "));
        CHECK (run.output.contains (mistake.says));
        CHECK_FALSE (header.exists()); // nothing half written, which the build would compile
    }

    // A plural's {{count}} may be in its other form alone, as English says one thing without its number ("Delete Note",
    // "Delete 3 Notes"); every part of its one form is in its other (above).
    {
        const auto plural = temporary.folder.getChildFile ("plural.json");
        write (plural, "{\n  \"remove_one\": \"Delete Note\",\n  \"remove_other\": \"Delete {{count}} Notes\"\n}\n");
        const auto header = temporary.folder.getChildFile ("plural.h");
        const auto run = generate (plural, header);
        CAPTURE (run.output);
        CHECK (run.exitCode == 0);
        CHECK (header.loadFileAsString()
                   .replace ("\r\n", "\n")
                   .contains ("inline ::phazite::text::Built remove (::phazite::text::Count count)\n"));
    }

    // Its one form may leave out another part too ("its header"), which its function takes for the other form.
    {
        const auto plural = temporary.folder.getChildFile ("plural.json");
        write (plural, "{\n  \"headers_one\": \"{{count}} track; its header is here\",\n"
                       "  \"headers_other\": \"{{count}} tracks; the headers of the {{shown}} in view are here\"\n}\n");
        const auto header = temporary.folder.getChildFile ("plural.h");
        const auto run = generate (plural, header);
        CAPTURE (run.output);
        CHECK (run.exitCode == 0);
        CHECK (header.loadFileAsString()
                   .replace ("\r\n", "\n")
                   .contains ("inline ::phazite::text::Built headers (::phazite::text::Count count, ::phazite::text::Part shown)\n"));
    }

    // An area's name is words of small letters and digits joined by hyphens, each a name C++ can take.
    const auto input = temporary.folder.getChildFile ("good.json");
    write (input, juce::CharPointer_UTF8 (goodText));

    for (const auto* area : { "Test", "test_area", "test--area", "test-new" })
    {
        CAPTURE (area);
        const auto run = generate (input, temporary.folder.getChildFile ("good.h"), area);
        CAPTURE (run.output);
        CHECK (run.exitCode != 0);
        CHECK (run.output.contains ("Phazite's strings: "));
    }
}
