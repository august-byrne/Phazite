// SPDX-License-Identifier: AGPL-3.0-or-later
// The strings table's support (src/text/Text.h), through a table of the tests' own (tests/strings/tests.json, made into
// PhaziteText/tests.h as the build makes every area): a text as a constant a constexpr table takes, as a juce::String
// whole beyond ASCII, a sentence's parts put in by name, a plural's forms picked by its count, and lists joined with the
// table's words.
#include "PerformanceCounts.h"
#include "TestHelpers.h"

#include "devices/core/DeviceInfo.h"
#include "model/base/UnitText.h"
#include "model/base/Utf8.h"
#include "text/Text.h"
#include "ui/components/ValueText.h"
#include <PhaziteText/lists.h>
#include <PhaziteText/model-versions.h>
#include <PhaziteText/tests.h>
#include <PhaziteText/units.h>

#include <algorithm>
#include <array>
#include <limits>
#include <string_view>
#include <vector>

namespace words = phazite::text::tests;
using phazite::text::joinList;

namespace
{
// What a constexpr table of a device takes: views of the table's texts, made as the program compiles.
constexpr std::string_view names[] = { words::plain, words::group::inner };
static_assert (names[0] == "Plain");
static_assert (names[1] == "Inner");
static_assert (std::string_view (words::accented).size() == 14); // "Café → 90°" in UTF-8 bytes
static_assert (words::plain.getArea() == &words::area_ && words::area_.name == "tests");

juce::String asString (const phazite::text::Built& built)
{
    return built;
}
} // namespace

TEST_CASE ("A text of the table is a constant that a constexpr table takes, with its place in the table")
{
    CHECK (names[0] == std::string_view ("Plain"));

    // Each text has its own number in its area, below the area's count.
    const std::array texts { words::plain,       words::accented, words::folder_text, words::between_text, words::newer_one,
                             words::newer_other, words::gone_one, words::gone_other,  words::group::inner };
    std::vector<int> numbers;

    for (const auto& text : texts)
    {
        CHECK (text.getArea() == &words::area_);
        CHECK (text.getEntry() >= 0);
        CHECK (text.getEntry() < words::area_.count);
        numbers.push_back (text.getEntry());
    }

    std::sort (numbers.begin(), numbers.end());
    CHECK (std::adjacent_find (numbers.begin(), numbers.end()) == numbers.end());
    CHECK (words::area_.count == (int) texts.size());

    // An empty text made by default has no place.
    constexpr phazite::text::Text none;
    CHECK (none.isEmpty());
    CHECK (none.getArea() == nullptr);
    CHECK (none.getEntry() == -1);
}

TEST_CASE ("A text converts to a juce::String with its UTF-8 whole, beyond ASCII too")
{
    const juce::String plain = words::plain;
    CHECK (plain == "Plain");

    const juce::String accented = words::accented;
    CHECK (accented == juce::String::fromUTF8 ("Caf\xc3\xa9 \xe2\x86\x92 90\xc2\xb0"));
    CHECK (accented.length() == 10);

    // Where a juce::String is taken: a parameter, a comparison, a return.
    const auto takes = [] (const juce::String& text) { return text.length(); };
    CHECK (takes (words::group::inner) == 5);
    CHECK (juce::String ("Inner") == words::group::inner);
    const auto giveBack = []() -> juce::String { return words::plain; };
    CHECK (giveBack() == "Plain");
}

TEST_CASE ("A sentence puts each part in by its name, from a text, a juce::String, a view, a number or another sentence")
{
    CHECK (asString (words::folder (juce::String ("C:/Music"))) == "Phazite couldn't make the folder C:/Music.");
    CHECK (asString (words::folder (std::string_view ("D:/Songs"))) == "Phazite couldn't make the folder D:/Songs.");
    CHECK (asString (words::folder (words::plain)) == "Phazite couldn't make the folder Plain.");
    CHECK (asString (words::folder (42)) == "Phazite couldn't make the folder 42.");
    CHECK (asString (words::folder (words::folder (juce::String::fromUTF8 ("caf\xc3\xa9"))))
           == juce::String::fromUTF8 ("Phazite couldn't make the folder Phazite couldn't make the folder caf\xc3\xa9.."));

    // The parts in the order the text first names them, each put in wherever the text names it.
    CHECK (asString (words::between (juce::String ("A"), juce::String ("B"))) == "From A to B, A again");

    // Numbers of every size and sign, as whole numbers are written.
    CHECK (asString (words::folder ((size_t) 7)) == "Phazite couldn't make the folder 7.");
    CHECK (asString (words::folder (-3)) == "Phazite couldn't make the folder -3.");
    CHECK (asString (words::folder (std::numeric_limits<juce::int64>::min())) == "Phazite couldn't make the folder -9223372036854775808.");

    // A Built is a juce::String wherever one is taken.
    const juce::String made = words::folder (juce::String ("x"));
    CHECK (made == "Phazite couldn't make the folder x.");
    CHECK (words::folder (juce::String ("y")).view() == "Phazite couldn't make the folder y.");
}

TEST_CASE ("A plural picks its form by its count: one for 1, the other for 0, 2 and more")
{
    CHECK (asString (words::newer (0, juce::String ("Main"))) == "'Main' has 0 newer versions");
    CHECK (asString (words::newer (1, juce::String ("Main"))) == "'Main' has 1 newer version");
    CHECK (asString (words::newer (2, juce::String ("Main"))) == "'Main' has 2 newer versions");
    CHECK (asString (words::newer ((size_t) 21, words::plain)) == "'Plain' has 21 newer versions");

    // A plural whose words agree with the count without saying it.
    CHECK (asString (words::gone (1)) == "The track was deleted");
    CHECK (asString (words::gone (2)) == "The tracks were deleted");
    CHECK (asString (words::gone (0)) == "The tracks were deleted");

    // A form with nothing to put in is the table's own text, copied nowhere: an undo step named so ("Move Track") costs no
    // more than its name written as a literal did (tests/PerformanceGateTests.cpp counts a track's move).
    CHECK (words::gone (1).view().data() == words::gone_one.view().data());
    CHECK (words::gone (3).view().data() == words::gone_other.view().data());
    const auto allocations = phazite::test::countAllocations ([] { const auto made = words::gone (1); });

    if (allocations.has_value()) // where they are counted
        CHECK (*allocations == 0);

    CHECK (phazite::text::getPluralForm (1) == phazite::text::PluralForm::one);
    CHECK (phazite::text::getPluralForm (-1) == phazite::text::PluralForm::other);
}

TEST_CASE ("A table text beyond ASCII in a device's description reads whole where a control shows it and as it is typed")
{
    // A choice as a device's description holds it, a view of the table's text, through what a control shows and reads back:
    // juce::String (view.data(), view.size()) would read it as ASCII: an assertion in a debug build, and each byte past
    // ASCII shown as a character of its own.
    static constexpr std::string_view choices[] = { words::accented, words::plain };
    static constexpr std::string_view choiceIDs[] = { "Accented", "Plain" };
    constexpr phazite::devices::ParameterInfo parameter { .id = "shown",
                                                          .name = words::accented,
                                                          .maximum = 1.0f,
                                                          .unit = phazite::devices::Unit::choice,
                                                          .choices = choices,
                                                          .choiceIDs = choiceIDs };

    const auto shown = phazite::ui::formatParameterValue (parameter, 0.0f);
    CHECK (shown == juce::String::fromUTF8 ("Caf\xc3\xa9 \xe2\x86\x92 90\xc2\xb0"));
    CHECK (shown.getNumBytesAsUTF8() == words::accented.view().size());

    const auto typed = phazite::ui::parseParameterValue (parameter, juce::String::fromUTF8 ("caf\xc3\xa9 \xe2\x86\x92 90\xc2\xb0"));
    REQUIRE (typed.has_value());
    CHECK (juce::roundToInt (*typed) == 0); // the first choice

    CHECK (phazite::toString (words::accented.view()) == shown);
}

TEST_CASE ("Whole texts are shown as paragraphs, a blank line between, whatever each ends in; an empty one is left out")
{
    using phazite::text::joinParagraphs;
    CHECK (asString (joinParagraphs ({ juce::String ("Permission denied"), juce::String ("Save it elsewhere?") }))
           == "Permission denied\n\nSave it elsewhere?");
    CHECK (asString (joinParagraphs ({ juce::String ("It failed."), juce::String(), juce::String ("Try again?") }))
           == "It failed.\n\nTry again?");
    CHECK (asString (joinParagraphs ({ juce::String(), words::plain })) == "Plain");
    CHECK (asString (joinParagraphs (std::initializer_list<phazite::text::Part> {})) == "");
}

TEST_CASE ("A list is joined with the table's words, whatever holds its items")
{
    CHECK (asString (joinList (std::initializer_list<phazite::text::Part> {})) == "");
    CHECK (asString (joinList ({ words::plain })) == "Plain");
    CHECK (asString (joinList ({ juce::String ("Bass"), juce::String ("Drums") })) == "Bass and Drums");
    CHECK (asString (joinList ({ juce::String ("Bass"), juce::String ("Drums"), juce::String ("Keys") })) == "Bass, Drums and Keys");
    CHECK (asString (joinList ({ juce::String ("A"), juce::String ("B"), juce::String ("C"), juce::String ("D") })) == "A, B, C and D");

    juce::StringArray controllers;
    controllers.add ("Mod Wheel (CC 1)");
    controllers.add ("Sustain Pedal (CC 64)");
    controllers.add ("Pitch Bend");
    CHECK (asString (joinList (controllers)) == "Mod Wheel (CC 1), Sustain Pedal (CC 64) and Pitch Bend");

    // The words are the table's: the list's patterns, as a translator would change them.
    CHECK (std::string_view (phazite::text::lists::two_text) == "{{first}} and {{second}}");
}

TEST_CASE ("A list of any length reads as a sentence lists it, and a version's age counts its minutes, hours and days in words")
{
    juce::StringArray some;
    const auto listed = [&some] { return asString (joinList (some)); };

    CHECK (listed() == "");
    some.add ("Bass");
    CHECK (listed() == "Bass");
    some.add ("Drums, Left");
    CHECK (listed() == "Bass and Drums, Left");
    some.add ("Keys");
    CHECK (listed() == "Bass, Drums, Left and Keys");
    some.add ("Lead");
    CHECK (listed() == "Bass, Drums, Left, Keys and Lead");

    namespace ago = phazite::text::model::versions::ago;
    CHECK (juce::String (ago::justNow) == "just now");
    CHECK (juce::String (ago::minutes (1)) == "1 minute ago");
    CHECK (juce::String (ago::minutes (2)) == "2 minutes ago");
    CHECK (juce::String (ago::minutes (59)) == "59 minutes ago");
    CHECK (juce::String (ago::hours (1)) == "1 hour ago");
    CHECK (juce::String (ago::hours (23)) == "23 hours ago");
    CHECK (juce::String (ago::days (1)) == "1 day ago");
    CHECK (juce::String (ago::days (29)) == "29 days ago");
    CHECK (juce::String (ago::onDay (std::string_view ("12 Oct 2026"))) == "on 12 Oct 2026");
}

TEST_CASE ("A unit typed back is read in the table's words: the unit as shown, in any case, and its typed list")
{
    namespace units = ::phazite::text::units;

    // The shown unit without its value, in lower case, then the typed list's; longest first, so that "db" never takes
    // what "dbtp" would.
    CHECK (phazite::getUnitEndings (units::decibels_text) == juce::StringArray { "db" });
    CHECK (phazite::getUnitEndings (units::truePeak_text, units::truePeakTyped) == juce::StringArray { "dbtp", "db" });
    CHECK (phazite::getUnitEndings ({}, units::octavesTyped) == juce::StringArray { "octaves", "octave", "oct" });
    CHECK (phazite::getUnitEndings (units::degrees_text).contains (juce::String::fromUTF8 ("\xc2\xb0")));
    CHECK (phazite::getUnitEndings (units::semitones_text, units::semitonesTyped)
           == juce::StringArray { "semitones", "semitone", "semis", "semi", "st" });

    auto peak = juce::String ("-1.0 dbtp");
    CHECK (phazite::dropUnit (peak, units::truePeak_text, units::truePeakTyped));
    CHECK (peak == "-1.0");

    auto frequency = juce::String ("1.2 khz");
    CHECK (phazite::dropUnit (frequency, units::kilohertz_text, units::kilohertzTyped));
    CHECK (frequency == "1.2");

    auto plain = juce::String ("440");
    CHECK_FALSE (phazite::dropUnit (plain, units::hertz_text));
    CHECK (plain == "440");

    CHECK (phazite::isTypedWord ("center", units::pan::center, units::pan::centerTyped));
    CHECK (phazite::isTypedWord ("centre", units::pan::center, units::pan::centerTyped));
    CHECK_FALSE (phazite::isTypedWord ("left", units::pan::center, units::pan::centerTyped));

    // What a control shows is what it reads back.
    const phazite::devices::ParameterInfo cutoff { .id = "cutoff",
                                                   .name = "Cutoff",
                                                   .minimum = 20.0f,
                                                   .maximum = 20000.0f,
                                                   .defaultValue = 1000.0f,
                                                   .unit = phazite::devices::Unit::hertz,
                                                   .scale = phazite::devices::Scale::logarithmic };
    CHECK (phazite::ui::parseParameterValue (cutoff, phazite::ui::formatParameterValue (cutoff, 1200.0f)) == doctest::Approx (1200.0f));

    // Every typed list is lower case, as the typed text is when it is read.
    for (const auto typed : { units::truePeakTyped, units::loudnessTyped, units::kilohertzTyped, units::semitonesTyped, units::octavesTyped,
                              units::centsTyped, units::degreesTyped, units::infinity::belowTyped, units::pan::centerTyped,
                              units::pan::leftTyped, units::pan::rightTyped, units::toggle::onTyped, units::toggle::offTyped })
        CHECK (phazite::toString (typed.view()) == phazite::toString (typed.view()).toLowerCase());
}
