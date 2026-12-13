// SPDX-License-Identifier: AGPL-3.0-or-later
// The generator of the design tokens' header (cmake/DesignTokens.cmake), run as the build runs it on small token files in
// a temporary folder: what it writes, that it leaves a header it would write the same untouched, and each mistake it refuses
// with the file, the token and the reason, which a designer reads in the build's output.
#include "GoldenFiles.h"
#include "TestHelpers.h"

#include <map>

using namespace phazite::test;

namespace
{
const char* const baseText = R"({
    "Space": {
        "$type": "dimension",
        "$extensions": { "phazite": { "cpp": "int" } },
        "s": { "$value": { "value": 8, "unit": "px" }, "$description": "Between controls, ending in a backslash\\" },
        "m": { "$value": "{Space.s}" }
    },
    "fadeMs": { "$type": "duration", "$value": { "value": 300, "unit": "ms" }, "$extensions": { "phazite": { "cpp": "double", "unit": "ms" } } },
    "holdSeconds": { "$type": "duration", "$value": { "value": 2, "unit": "s" }, "$extensions": { "phazite": { "cpp": "double", "unit": "s" } } }
}
)";

const char* const themeText = R"({
    "palette": { "$type": "color", "text": { "$value": { "colorSpace": "srgb", "components": [1, 1, 1], "hex": "#ffffff" } } },
    "family": { "$type": "color", "drive": { "$value": { "colorSpace": "srgb", "components": [1, 0, 0], "alpha": 0.5 } } },
    "change": { "$type": "color", "added": { "$value": "{palette.text}" } },
    "track": { "$type": "color", "skyBlue": { "$value": { "colorSpace": "srgb", "components": [0, 0, 1] } } }
}
)";

// In ui::ThemeName's order, as the generator reads them.
const char* const themeFiles[] { "dark", "light", "high-contrast", "porcelain-dark", "porcelain-light", "slate-dark", "slate-light" };

struct Run
{
    int exitCode = -1;
    juce::String output; // with every run of white space made one space, as CMake wraps its messages
};

// The eight token files, each as given or with one text in it replaced: by file name ("base", "dark"...), what to replace
// and what with.
struct Change
{
    juce::String file, from, to;
};

void writeTokens (const juce::File& folder, const Change& change = {})
{
    const auto write = [&] (const juce::String& name, juce::String text)
    {
        if (change.file == name)
        {
            REQUIRE (text.contains (change.from));
            text = text.replace (change.from, change.to);
        }

        REQUIRE (folder.getChildFile (name + ".tokens.json").replaceWithText (text, false, false, "\n"));
    };

    write ("base", baseText);

    for (const auto* theme : themeFiles)
        write (theme, themeText);
}

Run generate (const juce::File& folder, const juce::File& header)
{
    const auto script =
        getGoldenFolder().getParentDirectory().getParentDirectory().getChildFile ("cmake").getChildFile ("DesignTokens.cmake");
    REQUIRE (script.existsAsFile());

    juce::ChildProcess cmake;
    REQUIRE (cmake.start (
        juce::StringArray { PHAZITE_CMAKE_COMMAND, "-DTOKENS_DIR=" + folder.getFullPathName().replaceCharacter ('\\', '/'),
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
} // namespace

TEST_CASE ("The design tokens' generator writes each token as C++, and leaves a header it would write the same as it is")
{
    TemporaryFolder temporary;
    writeTokens (temporary.folder);
    const auto header = temporary.folder.getChildFile ("out").getChildFile ("PhaziteDesignTokens.h");

    const auto first = generate (temporary.folder, header);
    CAPTURE (first.output);
    REQUIRE (first.exitCode == 0);

    const auto text = header.loadFileAsString();
    CHECK (text.contains ("inline constexpr int s = 8;"));
    CHECK (text.contains ("inline constexpr int m = 8;")); // the alias, as the value it names
    CHECK (text.contains ("inline constexpr double fadeMs = 300.0;"));
    CHECK (text.contains ("inline constexpr double holdSeconds = 2.0;"));
    CHECK (text.contains (
        R"({ "text", &Palette::text, { 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff }, "" })"));
    CHECK (text.contains (
        R"({ "drive", DeviceFamily::drive, { 0x80ff0000, 0x80ff0000, 0x80ff0000, 0x80ff0000, 0x80ff0000, 0x80ff0000, 0x80ff0000 }, "" })"));
    CHECK (text.contains (
        R"({ "added", ChangeKind::added, { 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff }, "" })"));
    CHECK (text.contains (
        R"({ "skyBlue", TrackColourKey::skyBlue, { 0xff0000ff, 0xff0000ff, 0xff0000ff, 0xff0000ff, 0xff0000ff, 0xff0000ff, 0xff0000ff }, "" })"));
    CHECK (
        text.contains (R"(visit (TokenFacts { "Space::s", "dimension", "px", "Between controls, ending in a backslash\\" }, Space::s);)"));

    // A description that ends in a backslash loses it in the comment, where it would join the next line, the token's
    // declaration, to the comment. (The header is in the system's line endings: CMake's file(WRITE) writes CR LF on
    // Windows.)
    CHECK (text.replace ("\r\n", "\n").contains ("    // Between controls, ending in a backslash\n    inline constexpr int s = 8;\n"));

    // Written again only where its text changes, so that a token file saved as it was compiles nothing again.
    const auto written = juce::Time (2001, 0, 1, 0, 0);
    REQUIRE (header.setLastModificationTime (written));
    REQUIRE (generate (temporary.folder, header).exitCode == 0);
    CHECK (header.getLastModificationTime() == written);
}

TEST_CASE ("The design tokens' generator refuses each mistake, naming the file, the token and what is wrong")
{
    struct Mistake
    {
        Change change;
        const char* says;
    };

    // clang-format off
    const Mistake mistakes[] {
        { { "base", "\"s\": {", "\"s\" {" }, "base.tokens.json: it isn't JSON" },
        { { "base", "{", "[" }, "base.tokens.json: it isn't JSON" },
        { { "base", "\"$type\": \"dimension\",", "" }, "base.tokens.json: Space.m: it has no $type, and no group around it gives one." },
        { { "base", "\"dimension\"", "\"shadow\"" }, "base.tokens.json: Space.m: its $type is shadow" },
        { { "base", "\"unit\": \"px\"", "\"unit\": \"rem\"" }, "base.tokens.json: Space.s: a dimension's unit is px, not \"rem\"." },
        { { "base", "\"value\": 300, \"unit\": \"ms\"", "\"value\": 0.3, \"unit\": \"s\"" },
          "base.tokens.json: fadeMs: a duration's unit is ms, the unit its C++ name holds (\"$extensions\": { \"phazite\": { \"unit\": \"ms\" } }), not \"s\"." },
        { { "base", "\"value\": 300, \"unit\": \"ms\"", "\"value\": 300, \"unit\": \"min\"" }, "base.tokens.json: fadeMs: a duration's unit is ms, the unit its C++ name holds" },
        { { "base", "\"cpp\": \"double\", \"unit\": \"ms\"", "\"cpp\": \"double\"" }, "base.tokens.json: fadeMs: a duration says the unit its C++ name holds, ms or s" },
        { { "base", "{ \"value\": 2, \"unit\": \"s\" }", "\"{fadeMs}\"" }, "base.tokens.json: holdSeconds: its C++ name holds s, but its alias {fadeMs} holds ms." },
        { { "base", "\"cpp\": \"int\"", "\"cpp\": \"long\"" }, "base.tokens.json: Space.m: its C++ type" },
        { { "base", "\"value\": 8,", "\"value\": 8.5," }, "base.tokens.json: Space.m: its C++ type is int, which holds whole numbers, not 8.5 (the value of Space.s" },
        { { "base", "\"value\": 8,", "\"value\": \"8\"," }, "base.tokens.json: Space.s: a dimension's $value is a number and its unit" },
        { { "base", "\"s\": {", "\"9s\": {" }, "base.tokens.json: Space.9s: \"9s\" can't be a name in C++" },
        { { "base", "\"s\": {", "\"default\": {" }, "base.tokens.json: Space.default: \"default\" is a word of C++ and can't be a name" },
        { { "base", "\"s\": {", "\"_Small\": {" }, "base.tokens.json: Space._Small: \"_Small\" is kept by C++ for itself" },
        { { "base", "\"Space\": {", "\"Sp__ace\": {" }, "base.tokens.json: Sp__ace: \"Sp__ace\" is kept by C++ for itself" },
        { { "base", "{Space.s}", "{Space.l}" }, "base.tokens.json: Space.m: its alias {Space.l} names no token in this file." },
        { { "base", "\"m\": { \"$value\": \"{Space.s}\" }", "\"m\": { \"$value\": \"{Space.n}\" }, \"n\": { \"$value\": \"{Space.m}\" }" },
          "base.tokens.json: Space.m: its alias goes round: Space.m -> Space.n -> Space.m." },
        { { "base", "{Space.s}", "{fadeMs}" }, "base.tokens.json: Space.m: it is a dimension, but its alias {fadeMs} is a duration." },
        { { "base", "\"value\": 8, \"unit\": \"px\" }", "\"value\": 8, \"unit\": \"px\" }, \"l\": { \"$value\": 1 }" },
          "base.tokens.json: Space.s: a token holds nothing but its own $ properties, and l is in it" },
        { { "dark", "\"srgb\", \"components\": [1, 0, 0]", "\"display-p3\", \"components\": [1, 0, 0]" }, "dark.tokens.json: family.drive: a colour's colorSpace is \"srgb\"" },
        { { "dark", "[1, 0, 0]", "[1.5, 0, 0]" }, "dark.tokens.json: family.drive: a colour's components are three numbers from 0 to 1" },
        { { "dark", "[1, 0, 0]", "[1, 0]" }, "dark.tokens.json: family.drive: a colour's components are three numbers from 0 to 1" },
        { { "dark", "\"alpha\": 0.5", "\"alpha\": 2" }, "dark.tokens.json: family.drive: a colour's alpha is a number from 0 (clear) to 1 (opaque)." },
        { { "dark", "\"#ffffff\"", "\"#fffffe\"" }, "dark.tokens.json: palette.text: its hex, #fffffe, isn't the colour its components give, #ffffff" },
        { { "dark", "{palette.text}", "{change.added}" }, "dark.tokens.json: change.added: its alias goes round: change.added -> change.added." },
        { { "light", "\"drive\"", "\"motion\"" }, "dark.tokens.json: family.drive: light.tokens.json has no family.drive: every theme has the same colours." },
        { { "dark", "\"track\"", "\"tracks\"" }, "dark.tokens.json: tracks.skyBlue: a theme file holds colours in its groups palette, family, change and track, and nothing else." },
    };
    // clang-format on

    TemporaryFolder temporary;

    for (const auto& mistake : mistakes)
    {
        CAPTURE (mistake.change.file);
        CAPTURE (mistake.change.from);
        CAPTURE (mistake.change.to);

        const auto folder = temporary.folder.getNonexistentChildFile ("tokens", {}, false);
        REQUIRE (folder.createDirectory());
        writeTokens (folder, mistake.change);
        const auto header = folder.getChildFile ("PhaziteDesignTokens.h");

        const auto run = generate (folder, header);
        CAPTURE (run.output);
        CHECK (run.exitCode != 0);
        CHECK (run.output.contains (juce::String ("Phazite's design tokens: ") + mistake.says));
        CHECK_FALSE (header.exists()); // nothing half written, which the build would compile
    }
}

TEST_CASE ("The design tokens' generator reads a token file that begins with a UTF-8 byte order mark, as the gallery does")
{
    TemporaryFolder temporary;
    writeTokens (temporary.folder);
    const auto header = temporary.folder.getChildFile ("PhaziteDesignTokens.h");
    REQUIRE (generate (temporary.folder, header).exitCode == 0);
    const auto withoutMark = header.loadFileAsString();
    REQUIRE (header.deleteFile());

    // Some editors write the mark first: juce::File::loadFileAsString(), which the gallery reads a theme's file with, passes
    // over it, and the build reads the same tokens.
    for (const auto* name : { "base", "dark" })
    {
        const auto file = temporary.folder.getChildFile (juce::String (name) + ".tokens.json");
        const auto text = file.loadFileAsString();
        juce::MemoryBlock bytes;
        bytes.append ("\xef\xbb\xbf", 3);
        bytes.append (text.toRawUTF8(), text.getNumBytesAsUTF8());
        REQUIRE (file.replaceWithData (bytes.getData(), bytes.getSize()));
    }

    const auto run = generate (temporary.folder, header);
    CAPTURE (run.output);
    REQUIRE (run.exitCode == 0);
    CHECK (header.loadFileAsString() == withoutMark);
}
