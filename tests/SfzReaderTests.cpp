// SPDX-License-Identifier: AGPL-3.0-or-later
// The reader of SFZ files (model/devices/Sfz.h): each field of a region from each opcode and alias, the levels a region
// takes its opcodes from, the text's forms, #define and #include, the paths it takes and refuses, controllers read once at
// their starting values, keyswitches, the regions it leaves out and why, what it didn't read, its limits, and that it
// reads in time linear in the text. Every instrument read is checked (SfzCheck.h). The texts are written for the tests.
#include "PerformanceCounts.h"
#include "RealPaths.h"
#include "SfzCheck.h"
#include "TestHelpers.h"
#include "model/devices/Sfz.h"

#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace
{
namespace sfz = phazite::sfz;
using Files = std::map<std::string, std::string>;

sfz::Instrument readSfz (std::string_view text, const Files& files = {}, const sfz::Limits& limits = {})
{
    const sfz::Includes includes = [&files] (const std::string& path) -> std::optional<std::string>
    {
        if (const auto found = files.find (path); found != files.end())
            return found->second;

        return std::nullopt;
    };

    auto instrument = sfz::read (text, includes, limits);
    CHECK (phazite::test::checkSfzInstrument (instrument, limits) == "");
    return instrument;
}

int countOf (const std::vector<sfz::Counted>& list, std::string_view name)
{
    for (const auto& counted : list)
        if (counted.name == name)
            return counted.count;

    return 0;
}

std::vector<std::string> namesOf (const std::vector<sfz::Counted>& list)
{
    std::vector<std::string> names;

    for (const auto& counted : list)
        names.push_back (counted.name + " " + std::to_string (counted.count));

    return names;
}

const std::string& getSample (const sfz::Instrument& instrument, std::size_t region)
{
    return instrument.samples.at ((std::size_t) instrument.regions.at (region).sample);
}
} // namespace

TEST_CASE ("A region with only its sound file has SFZ's defaults")
{
    const auto instrument = readSfz ("<region> sample=Piano.wav");

    REQUIRE (instrument.regions.size() == 1);
    CHECK (instrument.samples == std::vector<std::string> { "Piano.wav" });
    CHECK (instrument.unread.empty());
    CHECK (instrument.readAtStart.empty());
    CHECK (instrument.leftOut.total() == 0);

    const auto& region = instrument.regions[0];
    CHECK (region.sample == 0);
    CHECK (region.loKey == 0);
    CHECK (region.hiKey == 127);
    CHECK (region.loVelocity == 1);
    CHECK (region.hiVelocity == 127);
    CHECK (region.root == 60);
    CHECK (! region.rootFromFile);
    CHECK (region.keyTrack == doctest::Approx (100.0));
    CHECK (region.tune == doctest::Approx (0.0));
    CHECK (region.volume == doctest::Approx (0.0));
    CHECK (region.pan == doctest::Approx (0.0));
    CHECK (region.velocityTrack == doctest::Approx (100.0));
    CHECK (region.start == 0);
    CHECK (! region.end.has_value());
    CHECK (! region.loopMode.has_value());
    CHECK (! region.loopStart.has_value());
    CHECK (! region.loopEnd.has_value());
    CHECK (region.envelope.delay == doctest::Approx (0.0));
    CHECK (region.envelope.attack == doctest::Approx (0.0));
    CHECK (region.envelope.hold == doctest::Approx (0.0));
    CHECK (region.envelope.decay == doctest::Approx (0.0));
    CHECK (region.envelope.sustain == doctest::Approx (100.0));
    CHECK (region.envelope.release == doctest::Approx (0.001));
    CHECK (region.trigger == sfz::Trigger::attack);
    CHECK (region.releaseDecay == doctest::Approx (0.0));
    CHECK (region.sequenceLength == 1);
    CHECK (region.sequencePosition == 1);
    CHECK (region.loRandom == doctest::Approx (0.0));
    CHECK (region.hiRandom == doctest::Approx (1.0));
    CHECK (! region.group.has_value());
    CHECK (! region.offBy.has_value());
    CHECK (region.pedal == sfz::Pedal::either);
}

TEST_CASE ("Every opcode Phazite reads fills its field of the region, in SFZ's units made the region's")
{
    const auto instrument =
        readSfz ("<region> sample=All.wav lokey=37 hikey=51 lovel=10 hivel=100 pitch_keycenter=38 pitch_keytrack=50 tune=-20 transpose=2 "
                 "volume=-6 pan=-50 amp_veltrack=30 offset=100 end=999 loop_mode=loop_continuous loop_start=200 loop_end=899 "
                 "ampeg_delay=0.1 ampeg_attack=0.2 ampeg_hold=0.3 ampeg_decay=0.4 ampeg_sustain=50 ampeg_release=0.6 "
                 "trigger=release rt_decay=3 seq_length=4 seq_position=2 lorand=0.25 hirand=0.5 group=3 off_by=4");

    REQUIRE (instrument.regions.size() == 1);
    CHECK (instrument.unread.empty());

    const auto& region = instrument.regions[0];
    CHECK (region.loKey == 37);
    CHECK (region.hiKey == 51);
    CHECK (region.loVelocity == 10);
    CHECK (region.hiVelocity == 100);
    CHECK (region.root == 38);
    CHECK (region.keyTrack == doctest::Approx (50.0));
    CHECK (region.tune == doctest::Approx (180.0)); // -20 cents, and two semitones
    CHECK (region.volume == doctest::Approx (-6.0));
    CHECK (region.pan == doctest::Approx (-0.5));
    CHECK (region.velocityTrack == doctest::Approx (30.0));
    CHECK (region.start == 100);
    CHECK (region.end == std::optional<std::int64_t> (1000)); // one past the last sample played, 999
    CHECK (region.loopMode == std::optional (sfz::LoopMode::continuous));
    CHECK (region.loopStart == std::optional<std::int64_t> (200));
    CHECK (region.loopEnd == std::optional<std::int64_t> (900)); // one past the loop's last sample, 899
    CHECK (region.envelope.delay == doctest::Approx (0.1));
    CHECK (region.envelope.attack == doctest::Approx (0.2));
    CHECK (region.envelope.hold == doctest::Approx (0.3));
    CHECK (region.envelope.decay == doctest::Approx (0.4));
    CHECK (region.envelope.sustain == doctest::Approx (50.0));
    CHECK (region.envelope.release == doctest::Approx (0.6));
    CHECK (region.trigger == sfz::Trigger::release);
    CHECK (region.releaseDecay == doctest::Approx (3.0));
    CHECK (region.sequenceLength == 4);
    CHECK (region.sequencePosition == 2);
    CHECK (region.loRandom == doctest::Approx (0.25));
    CHECK (region.hiRandom == doctest::Approx (0.5));
    CHECK (region.group == std::optional<std::int64_t> (3));
    CHECK (region.offBy == std::optional<std::int64_t> (4));

    SUBCASE ("The aliases read as the opcodes they stand for")
    {
        const auto aliased = readSfz ("<region> sample=a.wav loopmode=loop_sustain loopstart=10 loopend=19 trigger=release_key");

        REQUIRE (aliased.regions.size() == 1);
        CHECK (aliased.unread.empty());
        CHECK (aliased.regions[0].loopMode == std::optional (sfz::LoopMode::sustain));
        CHECK (aliased.regions[0].loopStart == std::optional<std::int64_t> (10));
        CHECK (aliased.regions[0].loopEnd == std::optional<std::int64_t> (20));
        CHECK (aliased.regions[0].trigger == sfz::Trigger::release);
    }

    SUBCASE ("Each loop mode by its word, and a word Phazite doesn't know left unread")
    {
        const auto modes = readSfz ("<region> sample=a.wav loop_mode=no_loop <region> sample=a.wav loop_mode=one_shot "
                                    "<region> sample=a.wav loop_mode=LOOP_CONTINUOUS <region> sample=a.wav loop_mode=loop_sustain "
                                    "<region> sample=a.wav loop_mode=ping_pong");

        REQUIRE (modes.regions.size() == 5);
        CHECK (modes.regions[0].loopMode == std::optional (sfz::LoopMode::none));
        CHECK (modes.regions[1].loopMode == std::optional (sfz::LoopMode::oneShot));
        CHECK (modes.regions[2].loopMode == std::optional (sfz::LoopMode::continuous));
        CHECK (modes.regions[3].loopMode == std::optional (sfz::LoopMode::sustain));
        CHECK (! modes.regions[4].loopMode.has_value());
        CHECK (countOf (modes.unread, "loop_mode") == 1);
    }

    SUBCASE ("key sets both ends and the root; a root from the file is flagged and 60 until the file is read")
    {
        const auto keyed = readSfz ("<region> sample=a.wav pitch_keycenter=50 key=64 <region> sample=a.wav pitch_keycenter=sample");

        REQUIRE (keyed.regions.size() == 2);
        CHECK (keyed.regions[0].loKey == 64);
        CHECK (keyed.regions[0].hiKey == 64);
        CHECK (keyed.regions[0].root == 64);
        CHECK (keyed.regions[1].rootFromFile);
        CHECK (keyed.regions[1].root == 60);
    }

    SUBCASE ("An explicit group=0 is told apart from no group, and off_by=0 is kept")
    {
        const auto grouped = readSfz ("<region> sample=a.wav group=0 off_by=0 <region> sample=a.wav group=-5");

        REQUIRE (grouped.regions.size() == 2);
        CHECK (grouped.regions[0].group == std::optional<std::int64_t> (0));
        CHECK (grouped.regions[0].offBy == std::optional<std::int64_t> (0));
        CHECK (grouped.regions[1].group == std::optional<std::int64_t> (-5));
    }

    SUBCASE ("The volumes of the levels ARIA gives add to the region's")
    {
        const auto levels =
            readSfz ("<global> global_volume=-1 <master> master_volume=-2 <group> group_volume=-3 <region> sample=a.wav volume=-4");

        REQUIRE (levels.regions.size() == 1);
        CHECK (levels.regions[0].volume == doctest::Approx (-10.0));
        CHECK (levels.unread.empty());
    }

    SUBCASE ("Values past their ranges are kept within them, and a velocity of 0 is 1")
    {
        const auto clamped = readSfz ("<region> sample=a.wav lokey=-5 hikey=300 lovel=0 hivel=200 pan=-300 volume=90 ampeg_attack=1000 "
                                      "ampeg_sustain=150 pitch_keytrack=5000 seq_length=1000 lorand=-1 hirand=7 rt_decay=1000");

        REQUIRE (clamped.regions.size() == 1);
        const auto& kept = clamped.regions[0];
        CHECK (kept.loKey == 0);
        CHECK (kept.hiKey == 127);
        CHECK (kept.loVelocity == 1);
        CHECK (kept.hiVelocity == 127);
        CHECK (kept.pan == doctest::Approx (-1.0));
        CHECK (kept.volume == doctest::Approx (sfz::mostVolume));
        CHECK (kept.envelope.attack == doctest::Approx (sfz::mostSeconds));
        CHECK (kept.envelope.sustain == doctest::Approx (100.0));
        CHECK (kept.keyTrack == doctest::Approx (sfz::mostKeyTrack));
        CHECK (kept.sequenceLength == sfz::mostSequence);
        CHECK (kept.loRandom == doctest::Approx (0.0));
        CHECK (kept.hiRandom == doctest::Approx (1.0));
        CHECK (kept.releaseDecay == doctest::Approx (sfz::mostReleaseDecay));
        CHECK (clamped.unread.empty());
    }

    SUBCASE ("A value that isn't a number drops its opcode, which is counted")
    {
        const auto words = readSfz ("<region> sample=a.wav volume=loud tune=12cents pan= lokey=h4 ampeg_release=1e99999999999");

        REQUIRE (words.regions.size() == 1);
        CHECK (words.regions[0].volume == doctest::Approx (0.0));
        CHECK (words.regions[0].envelope.release == doctest::Approx (0.001));
        CHECK (namesOf (words.unread) == std::vector<std::string> { "ampeg_release 1", "lokey 1", "pan 1", "tune 1", "volume 1" });
    }

    SUBCASE ("A negative velocity track is none, and counted, as the Sampler doesn't play velocity upside down")
    {
        const auto upsideDown = readSfz ("<region> sample=a.wav amp_veltrack=-50");

        REQUIRE (upsideDown.regions.size() == 1);
        CHECK (upsideDown.regions[0].velocityTrack == doctest::Approx (0.0));
        CHECK (countOf (upsideDown.unread, "amp_veltrack") == 1);
    }
}

TEST_CASE ("Keys are read as numbers or as note names, middle C being c4")
{
    CHECK (sfz::readKey ("60") == std::optional (60));
    CHECK (sfz::readKey ("c4") == std::optional (60));
    CHECK (sfz::readKey ("C4") == std::optional (60));
    CHECK (sfz::readKey ("c#4") == std::optional (61));
    CHECK (sfz::readKey ("db4") == std::optional (61));
    CHECK (sfz::readKey ("Bb3") == std::optional (58));
    CHECK (sfz::readKey ("b3") == std::optional (59));
    CHECK (sfz::readKey ("a0") == std::optional (21));
    CHECK (sfz::readKey ("c-1") == std::optional (0));
    CHECK (sfz::readKey ("g9") == std::optional (127));
    CHECK (sfz::readKey ("-1") == std::optional (-1));
    CHECK (! sfz::readKey ("h4").has_value());
    CHECK (! sfz::readKey ("c").has_value());
    CHECK (! sfz::readKey ("c100").has_value());
    CHECK (! sfz::readKey ("c4x").has_value());
    CHECK (! sfz::readKey ("").has_value());

    const auto instrument = readSfz ("<region> sample=a.wav lokey=c#2 hikey=Eb3 pitch_keycenter=d2");
    REQUIRE (instrument.regions.size() == 1);
    CHECK (instrument.regions[0].loKey == 37);
    CHECK (instrument.regions[0].hiKey == 51);
    CHECK (instrument.regions[0].root == 38);

    SUBCASE ("<control>'s note_offset and octave_offset move, as sfizz does, the keys a text gave, the root and the keyswitches")
    {
        const auto moved = readSfz ("<control> note_offset=2 octave_offset=-1 <region> sample=a.wav lokey=60 hikey=70 pitch_keycenter=65 "
                                    "<region> sample=a.wav pitch_keycenter=sample <region> sample=a.wav lokey=0 hikey=127 "
                                    "<region> sample=a.wav <region> sample=a.wav hikey=5");

        REQUIRE (moved.regions.size() == 5);
        CHECK (moved.regions[0].loKey == 50);
        CHECK (moved.regions[0].hiKey == 60);
        CHECK (moved.regions[0].root == 55);
        CHECK (moved.regions[1].root == 60); // the file's, not yet read
        CHECK (moved.regions[1].loKey == 0); // no keys given: every key, unmoved
        CHECK (moved.regions[1].hiKey == 127);
        CHECK (moved.regions[2].loKey == 0); // 0 to 127 given is the same: unmoved
        CHECK (moved.regions[2].hiKey == 127);
        CHECK (moved.regions[3].root == 50); // the default root moves
        CHECK (moved.regions[4].loKey == 0); // 0 to 5 moved down 10, each end kept within the keys
        CHECK (moved.regions[4].hiKey == 0);

        const auto high = readSfz ("<control> note_offset=127 <region> sample=a.wav lokey=10");
        REQUIRE (high.regions.size() == 1);
        CHECK (high.regions[0].loKey == 127);
        CHECK (high.regions[0].hiKey == 127);

        // A keyswitch moves with the keys, sw_default by the offsets as it is read: here before note_offset is.
        const auto switched = readSfz ("<global> sw_default=24 <control> note_offset=12 <group> sw_last=24 <region> sample=a.wav "
                                       "<group> sw_last=12 <region> sample=b.wav");
        REQUIRE (switched.regions.size() == 1);
        CHECK (getSample (switched, 0) == "b.wav");

        const auto both = readSfz ("<control> note_offset=12 <global> sw_default=24 <group> sw_last=24 <region> sample=a.wav");
        REQUIRE (both.regions.size() == 1);
    }
}

TEST_CASE ("An opcode holds for the levels under its own until that level begins again")
{
    const auto instrument = readSfz (R"(
<global> volume=-1 tune=5
<master> pan=10
<group> lovel=64
<region> sample=a.wav
<region> sample=b.wav volume=-3
<group> hivel=90
<region> sample=c.wav
<master>
<region> sample=d.wav
<global>
<region> sample=e.wav
)");

    REQUIRE (instrument.regions.size() == 5);
    const auto& regions = instrument.regions;

    // Each from global, master and group.
    CHECK (regions[0].volume == doctest::Approx (-1.0));
    CHECK (regions[0].tune == doctest::Approx (5.0));
    CHECK (regions[0].pan == doctest::Approx (0.1));
    CHECK (regions[0].loVelocity == 64);

    // A region's own opcode over its levels'.
    CHECK (regions[1].volume == doctest::Approx (-3.0));
    CHECK (regions[1].loVelocity == 64);

    // A group begun again forgets the group before.
    CHECK (regions[2].loVelocity == 1);
    CHECK (regions[2].hiVelocity == 90);
    CHECK (regions[2].pan == doctest::Approx (0.1));

    // A master begun again forgets the master and the group before, not the global.
    CHECK (regions[3].pan == doctest::Approx (0.0));
    CHECK (regions[3].hiVelocity == 127);
    CHECK (regions[3].volume == doctest::Approx (-1.0));

    // A global begun again forgets everything.
    CHECK (regions[4].volume == doctest::Approx (0.0));
    CHECK (regions[4].tune == doctest::Approx (0.0));

    SUBCASE ("A level's opcodes reach the levels under it that follow it at once, and past a header skipped whole")
    {
        const auto direct = readSfz ("<global> volume=-1 <region> sample=a.wav <master> tune=7 <region> sample=b.wav "
                                     "<global> pan=20 <curve> v000=0 <group> <region> sample=c.wav");

        REQUIRE (direct.regions.size() == 3);
        CHECK (direct.regions[0].volume == doctest::Approx (-1.0));
        CHECK (direct.regions[1].volume == doctest::Approx (-1.0));
        CHECK (direct.regions[1].tune == doctest::Approx (7.0));
        CHECK (direct.regions[2].pan == doctest::Approx (0.2));
        CHECK (direct.regions[2].volume == doctest::Approx (0.0));
    }

    SUBCASE ("A sound file a group names is its regions'")
    {
        const auto grouped = readSfz ("<group> sample=Shared.wav <region> key=60 <region> key=61 sample=Own.wav");

        REQUIRE (grouped.regions.size() == 2);
        CHECK (getSample (grouped, 0) == "Shared.wav");
        CHECK (getSample (grouped, 1) == "Own.wav");
    }

    SUBCASE ("A region with no header before it, and opcodes before any header, which are counted")
    {
        const auto first = readSfz ("volume=-3 <region> sample=a.wav");

        REQUIRE (first.regions.size() == 1);
        CHECK (first.regions[0].volume == doctest::Approx (0.0));
        CHECK (namesOf (first.unread) == std::vector<std::string> { "volume 1" });
    }

    SUBCASE ("A region begun in an included file goes on after it, to the next header")
    {
        const auto goingOn = readSfz ("#include \"a.sfzh\"\nvolume=-5\n<region> sample=b.wav", { { "a.sfzh", "<region> sample=a.wav" } });

        REQUIRE (goingOn.regions.size() == 2);
        CHECK (goingOn.regions[0].volume == doctest::Approx (-5.0));
    }
}

TEST_CASE ("The text: values with spaces, comments, headers sharing lines, CRLF, a byte-order mark and Latin-1")
{
    SUBCASE ("A value runs to the white space before the next name=, so that paths hold spaces")
    {
        const auto spaced = readSfz ("<region> sample=My Piano C4.wav lokey=60   hikey=62  \n<region>sample=Two  Spaces .wav\tkey=c4");

        REQUIRE (spaced.regions.size() == 2);
        CHECK (getSample (spaced, 0) == "My Piano C4.wav");
        CHECK (spaced.regions[0].loKey == 60);
        CHECK (spaced.regions[0].hiKey == 62);
        CHECK (getSample (spaced, 1) == "Two  Spaces .wav");
        CHECK (spaced.regions[1].loKey == 60);
    }

    SUBCASE ("Comments of both kinds, on lines of their own and after values")
    {
        const auto commented = readSfz (R"(// <region> sample=Line.wav
/* <region> sample=Block.wav
   lokey=1 */
<region> sample=a.wav // the first
<region> sample=b.wav /* the second */ key=61
)");

        REQUIRE (commented.regions.size() == 2);
        CHECK (getSample (commented, 0) == "a.wav");
        CHECK (getSample (commented, 1) == "b.wav");
        CHECK (commented.regions[1].loKey == 61);
        CHECK (commented.unread.empty());
    }

    SUBCASE ("Headers and opcodes on one line, and a value ending at a header")
    {
        const auto shared = readSfz ("<group>volume=-2<region>sample=a.wav<region>sample=b.wav key=62");

        REQUIRE (shared.regions.size() == 2);
        CHECK (getSample (shared, 0) == "a.wav");
        CHECK (shared.regions[0].volume == doctest::Approx (-2.0));
        CHECK (shared.regions[1].loKey == 62);
    }

    SUBCASE ("CRLF, a byte-order mark and names in any case")
    {
        const auto windows = readSfz ("\xef\xbb\xbf<REGION> SAMPLE=a.wav\r\nLoKey=C4\r\n<Region> Sample=b.wav\r\n");

        REQUIRE (windows.regions.size() == 2);
        CHECK (getSample (windows, 0) == "a.wav");
        CHECK (windows.regions[0].loKey == 60);
        CHECK (getSample (windows, 1) == "b.wav");
    }

    SUBCASE ("A text that isn't UTF-8 is read as Windows-1252, whole, and one with a NUL byte isn't text")
    {
        const auto latin = readSfz ("<region> sample=Pi\xe9no.wav");

        REQUIRE (latin.regions.size() == 1);
        CHECK (getSample (latin, 0) == "Pi\xc3\xa9no.wav");

        // Its quotes, its dash and its euro sign, where Latin-1 has control characters.
        const auto windows = readSfz ("<region> sample=\x93Soft\x94 \x96 Pi\xe9no \x80.wav");
        REQUIRE (windows.regions.size() == 1);
        CHECK (getSample (windows, 0) == "\xe2\x80\x9cSoft\xe2\x80\x9d \xe2\x80\x93 Pi\xc3\xa9no \xe2\x82\xac.wav");

        // The five bytes Windows-1252 leaves undefined stay control characters, which no path takes.
        const auto undefined = readSfz ("<region> sample=a\x81.wav <region> sample=b\x9d.wav <region> sample=\xe9.wav");
        CHECK (undefined.regions.size() == 1);
        CHECK (undefined.leftOut.pathRefused == 2);

        const auto utf8 = readSfz ("<region> sample=Kl\xc3\xa4ng.wav");
        REQUIRE (utf8.regions.size() == 1);
        CHECK (getSample (utf8, 0) == "Kl\xc3\xa4ng.wav");

        CHECK (readSfz (std::string ("<region> sample=a.wav\0", 22)).problem == sfz::Problem::notText);
        CHECK (readSfz (std::string ("\xff\xfe<\0r\0", 6)).problem == sfz::Problem::notText);
    }

    SUBCASE ("An empty text is an instrument of nothing")
    {
        const auto empty = readSfz ("");

        CHECK (empty.problem == sfz::Problem::none);
        CHECK (empty.regions.empty());
        CHECK (empty.leftOut.total() == 0);
        CHECK (readSfz ("  \n// nothing\n").regions.empty());
    }

    SUBCASE ("What is nothing of SFZ's is passed over; a word without its '=' is counted, and the rest of its line skipped, as "
             "sfizz does")
    {
        const auto stray = readSfz ("<region> sample=a.wav\n> = <reg ion>\n<region> sample=b.wav\nlokey =60 hikey=62\n"
                                    "<region> sample=c.wav\nlokey = 60\rhikey=50\n<region> sample=d.wav\nPan\n");

        REQUIRE (stray.regions.size() == 4);
        CHECK (stray.regions[1].loKey == 0); // neither lokey nor the hikey after it on its line
        CHECK (stray.regions[1].hiKey == 127);
        CHECK (stray.regions[2].hiKey == 50); // the line ends at a CR alone too
        CHECK (namesOf (stray.unread) == std::vector<std::string> { "lokey 2", "pan 1", "reg 1" });

        // Inside a value, a word without its '=' is the value's, as sfizz reads it.
        const auto inValue = readSfz ("<region> sample=a b =c.wav key=60");
        REQUIRE (inValue.regions.size() == 1);
        CHECK (getSample (inValue, 0) == "a b =c.wav");
    }

    SUBCASE ("Lines ended by a CR alone: a // comment ends there, and the lines are counted")
    {
        const auto mac = readSfz ("// a comment\r<region> sample=a.wav // the first\r<region> sample=b.wav\r");

        REQUIRE (mac.regions.size() == 2);
        CHECK (getSample (mac, 1) == "b.wav");

        const auto missing = readSfz ("<region> sample=a.wav\r/* two\rlines */\r\n#include \"Gone.sfzh\"");
        CHECK (missing.problem == sfz::Problem::fileMissing);
        CHECK (missing.problemLine == 4);
    }
}

TEST_CASE ("What the lists and the problem's paths hold is fit to show: names of [a-z0-9_], paths without controls")
{
    SUBCASE ("A name that, its variables put in, holds another character, or is longer than 64 bytes, is one of the others")
    {
        const auto named = readSfz ("#define $X \x1b[31m\xe2\x80\xae"
                                    "evil\n#define $L "
                                    + std::string (60, 'x') + "\n<region> sample=a.wav $X=1 a$X=2 $L=3 $Lyyyy=4 $Lyyyyy=5\n<"
                                    + std::string (65, 'h') + "> <" + std::string (64, 'h') + "> #" + std::string (65, 'd') + "\n");

        CHECK (namesOf (named.unread)
               == std::vector<std::string> { "<" + std::string (64, 'h') + "> 1", std::string (60, 'x') + " 1",
                                             std::string (60, 'x') + "yyyy 1" });
        CHECK (named.unreadOthers == 5);
        CHECK (named.regions.size() == 1);
    }

    SUBCASE ("A problem's paths lose their control characters and their bidirectional controls, and are cut to 256 bytes")
    {
        const auto refused = readSfz ("#include \"a\x01\xe2\x80\xae"
                                      "b\xe2\x80\x8f.sfzh\"");
        CHECK (refused.problem == sfz::Problem::includeRefused);
        CHECK (refused.problemInclude == "ab.sfzh");

        const auto longPath = readSfz ("#include \"" + std::string (300, 'p') + "\xc3\xa9.sfzh\"");
        CHECK (longPath.problem == sfz::Problem::fileMissing);
        CHECK (longPath.problemInclude == std::string (256, 'p'));

        // Each invisible character, as the reader makes it fit to show, and as the check sees it.
        for (const auto* hidden : { "\xc2\xad",           // U+00AD, the soft hyphen
                                    "\xcd\x8f",           // U+034F, the combining grapheme joiner
                                    "\xd8\x9c",           // U+061C, the Arabic letter mark
                                    "\xe1\xa0\x8e",       // U+180E, the Mongolian vowel separator
                                    "\xef\xb8\x80",       // U+FE00, the first variation selector
                                    "\xef\xb8\x8f",       // U+FE0F, the last of them
                                    "\xf3\xa0\x80\x80",   // U+E0000, the tag block's first
                                    "\xf3\xa0\x81\xbf",   // U+E007F, its last
                                    "\xf3\xa0\x84\x80",   // U+E0100, the supplementary variation selectors' first
                                    "\xf3\xa0\x87\xaf" }) // U+E01EF, their last
        {
            CAPTURE (std::string (hidden));
            CHECK (sfz::makeShowable (std::string ("a") + hidden + "b") == "ab");
            CHECK (readSfz (std::string ("#include \"a") + hidden + "b.sfzh\"").problemInclude == "ab.sfzh");

            sfz::Instrument shown;
            shown.problem = sfz::Problem::fileMissing;
            shown.problemFile = std::string ("a") + hidden;
            CHECK (phazite::test::checkSfzInstrument (shown) != "");
        }

        const auto cut = readSfz ("#include \"" + std::string (255, 'p') + "\xc3\xa9.sfzh\"");
        CHECK (cut.problemInclude == std::string (255, 'p')); // not half of a character
    }
}

TEST_CASE ("#define's variables are put into values, names and include paths, the longest name first, once")
{
    SUBCASE ("In values, in opcodes' names and in include paths")
    {
        const auto defined = readSfz (R"(#define $KEY 64
#define $CC 72
#define $FILE layer
<control> set_cc$CC=127
<global> ampeg_release_oncc$CC=1
#include "$FILE.sfzh"
)",
                                      { { "layer.sfzh", "<region> sample=$FILE 1.wav key=$KEY" } });

        REQUIRE (defined.regions.size() == 1);
        CHECK (getSample (defined, 0) == "layer 1.wav");
        CHECK (defined.regions[0].loKey == 64);
        CHECK (defined.regions[0].envelope.release == doctest::Approx (1.001));
        CHECK (namesOf (defined.readAtStart) == std::vector<std::string> { "ampeg_release_oncc72 1" });
    }

    SUBCASE ("The longest name that matches wins, and a value is put in as it was when it was defined")
    {
        const auto longest = readSfz (R"(#define $A one
#define $AB two
#define $C $B
#define $B three
#define $D $AB
<region> sample=$AB.wav
<region> sample=$ABC.wav
<region> sample=$A.wav
<region> sample=$C.wav
<region> sample=$D.wav
<region> sample=$Z.wav
)");

        REQUIRE (longest.regions.size() == 6);
        CHECK (getSample (longest, 0) == "two.wav");
        CHECK (getSample (longest, 1) == "twoC.wav");
        CHECK (getSample (longest, 2) == "one.wav");
        CHECK (getSample (longest, 3) == "$B.wav"); // not put in again: $B wasn't defined when $C was
        CHECK (getSample (longest, 4) == "two.wav");
        CHECK (getSample (longest, 5) == "$Z.wav");
    }

    SUBCASE ("A variable defined again takes its new value from there on")
    {
        const auto again = readSfz ("#define $N 1\n<region> sample=$N.wav\n#define $N 2\n<region> sample=$N.wav");

        REQUIRE (again.regions.size() == 2);
        CHECK (getSample (again, 0) == "1.wav");
        CHECK (getSample (again, 1) == "2.wav");
    }

    SUBCASE ("A #define without a $ name is counted, and a directive Phazite doesn't know")
    {
        const auto wrong = readSfz ("#define N 1\n#pragma once lokey=60\n<region> sample=a.wav");

        CHECK (namesOf (wrong.unread) == std::vector<std::string> { "#define 1", "#pragma 1" });
        CHECK (wrong.regions.size() == 1);
    }
}

TEST_CASE ("#include puts a file's text in its place, from the main file's folder, then the including file's")
{
    SUBCASE ("Nested includes, each relative to the main file's folder")
    {
        const auto nested =
            readSfz ("<group> volume=-1\n#include \"a.sfzh\"\n<region> sample=c.wav",
                     { { "a.sfzh", "<region> sample=a.wav\n#include \"Sub/b.sfzh\"" }, { "Sub/b.sfzh", "<region> sample=b.wav" } });

        REQUIRE (nested.regions.size() == 3);
        CHECK (getSample (nested, 0) == "a.wav");
        CHECK (getSample (nested, 1) == "b.wav");
        CHECK (getSample (nested, 2) == "c.wav");
        CHECK (nested.regions[2].volume == doctest::Approx (-1.0));
    }

    SUBCASE ("Tried from the including file's folder where the main file's has no such file")
    {
        const Files files { { "Sub/a.sfzh", "#include \"b.sfzh\"" }, { "Sub/b.sfzh", "<region> sample=Sub.wav" } };
        const auto beside = readSfz ("#include \"Sub/a.sfzh\"", files);

        REQUIRE (beside.regions.size() == 1);
        CHECK (getSample (beside, 0) == "Sub.wav");

        auto both = files;
        both["b.sfzh"] = "<region> sample=Main.wav";
        const auto first = readSfz ("#include \"Sub/a.sfzh\"", both);

        REQUIRE (first.regions.size() == 1);
        CHECK (getSample (first, 0) == "Main.wav");
    }

    SUBCASE ("A file included twice is read twice; one included in itself is a loop")
    {
        const auto twice = readSfz ("#include \"a.sfzh\"\n#include \"a.sfzh\"", { { "a.sfzh", "<region> sample=a.wav" } });
        CHECK (twice.regions.size() == 2);

        const auto self = readSfz ("#include \"a.sfzh\"", { { "a.sfzh", "<region> sample=a.wav\n#include \"a.sfzh\"" } });
        CHECK (self.problem == sfz::Problem::includeLoop);
        CHECK (self.problemFile == "a.sfzh");
        CHECK (self.problemLine == 2);
        CHECK (self.regions.empty());

        const auto loop =
            readSfz ("#include \"a.sfzh\"", { { "a.sfzh", "#include \"b.sfzh\"" }, { "b.sfzh", "\n\n#include \"./a.sfzh\"" } });
        CHECK (loop.problem == sfz::Problem::includeLoop);
        CHECK (loop.problemFile == "b.sfzh");
        CHECK (loop.problemLine == 3);
        CHECK (loop.problemInclude == "./a.sfzh");
    }

    SUBCASE ("A file that isn't there, with the line that included it")
    {
        const auto missing = readSfz ("<region> sample=a.wav\n/* two\nlines */\n#include \"Gone.sfzh\"");

        CHECK (missing.problem == sfz::Problem::fileMissing);
        CHECK (missing.problemLine == 4);
        CHECK (missing.problemFile == "");
        CHECK (missing.problemInclude == "Gone.sfzh");
        CHECK (missing.regions.empty());
    }

    SUBCASE ("An include without its quotes, or outside the instrument, is refused; one that isn't text too")
    {
        CHECK (readSfz ("#include a.sfzh").problem == sfz::Problem::includeRefused);
        CHECK (readSfz ("#include \"a.sfzh").problem == sfz::Problem::includeRefused);
        CHECK (readSfz ("#include \"/etc/a.sfzh\"").problem == sfz::Problem::includeRefused);
        CHECK (readSfz ("#include \"../../../a.sfzh\"", { { "../../../a.sfzh", "" } }).problem == sfz::Problem::includeRefused);
        CHECK (readSfz ("#include \"a.sfzh\"", { { "a.sfzh", std::string ("\0", 1) } }).problem == sfz::Problem::notText);
    }
}

TEST_CASE ("default_path goes before every sound file's path, with or without its separator")
{
    const auto instrument = readSfz (R"(<control> default_path=Samples
<region> sample=a.wav
<control> default_path=Samples\Piano\
<region> sample=b.wav
<control> default_path=../Samples/
<region> sample=c.wav
<control> default_path=../../Samples/../Other/
<region> sample=Sub\..\d.wav
<control> default_path=../../../
<region> sample=e.wav
)");

    REQUIRE (instrument.regions.size() == 4);
    CHECK (getSample (instrument, 0) == "Samples/a.wav");
    CHECK (getSample (instrument, 1) == "Samples/Piano/b.wav");
    CHECK (getSample (instrument, 2) == "../Samples/c.wav");
    CHECK (getSample (instrument, 3) == "../../Other/d.wav");
    CHECK (instrument.leftOut.pathRefused == 1);
}

TEST_CASE ("A path is taken only inside the instrument's tree, as the text writes it on any system")
{
    for (const auto* refused :
         { "/a.wav", "\\a.wav", "C:/a.wav", "c:a.wav", "C:\\Samples\\a.wav", "\\\\server\\share\\a.wav", "//server/share/a.wav", "~/a.wav",
           "~user/a.wav", "a.wav:stream", "a\x01.wav", "a\tb.wav", "a\x7f.wav",
           "\xc2\x85"
           "a.wav",
           "../../../a.wav", "a/../../../../b.wav", ".../a.wav", ". ./a.wav", "a/ ../b.wav", "a/", "a\\", "a/..", "a/.", ".", "..", "",
           // Names Windows keeps for devices, in any case, with or without an extension, as a folder too.
           "NUL", "nul.wav", "Con.sfzh", "aux.wav", "PRN", "com1.wav", "COM9", "lpt0.x.y", "COM\xc2\xb9.wav", "lpt\xc2\xb3", "conin$.wav",
           "CONOUT$", "Samples/nul/a.wav", "nul .wav",
           // Names ending in a dot or a space, which Windows takes as another name.
           "a.", "a.wav ", "Samples./a.wav", "Samples /a.wav" })
    {
        CAPTURE (refused);
        CHECK (! sfz::normalisePath (refused).has_value());
    }

    const std::pair<const char*, const char*> allowed[] {
        { "a.wav", "a.wav" },
        { "Samples\\Piano\\C4.wav", "Samples/Piano/C4.wav" },
        { "./a//b.wav", "a/b.wav" },
        { "Samples/./x/../a.wav", "Samples/a.wav" },
        { "../a.wav", "../a.wav" },
        { "..\\..\\a.wav", "../../a.wav" },
        { "a/../../../b.wav", "../../b.wav" },
        { "Piano~1.wav", "Piano~1.wav" },
        { "Piano C#4 (soft).wav", "Piano C#4 (soft).wav" },
        { "Kl\xc3\xa4ng/\xe9\x9f\xb3.wav", "Kl\xc3\xa4ng/\xe9\x9f\xb3.wav" },
        { "a.b/c.wav", "a.b/c.wav" },
        { "nullify.wav", "nullify.wav" },
        { "COM10.wav", "COM10.wav" },
        { "Console/aux1.wav", "Console/aux1.wav" },
        { "LPT.wav", "LPT.wav" },
        { "a .wav", "a .wav" },
    };

    for (const auto& path : allowed)
    {
        CAPTURE (path.first);
        CHECK (sfz::normalisePath (path.first) == std::optional<std::string> (path.second));
        CHECK (sfz::isAllowedPath (path.first));
    }

    const auto instrument = readSfz ("<region> sample=C:\\a.wav <region> sample=../../../a.wav <region> sample=ok.wav");
    CHECK (instrument.regions.size() == 1);
    CHECK (instrument.leftOut.pathRefused == 2);
}

TEST_CASE ("Controllers are read once at their starting values, as no controller but the pedal moves an instrument")
{
    SUBCASE ("A release on a controller at a fine starting value: two seconds at 0.35 is 0.7 s")
    {
        const auto fine = readSfz ("<control> set_hdcc72=0.35 <global> ampeg_release=0 ampeg_release_oncc72=2 <region> sample=a.wav");

        REQUIRE (fine.regions.size() == 1);
        CHECK (fine.regions[0].envelope.release == doctest::Approx (0.7));
        CHECK (namesOf (fine.readAtStart) == std::vector<std::string> { "ampeg_release_oncc72 1" });
        CHECK (fine.unread.empty());
    }

    SUBCASE ("The same at a 7-bit starting value: 64 of 127")
    {
        const auto coarse = readSfz ("<control> set_cc72=64 <region> sample=a.wav ampeg_release=0.5 ampeg_release_oncc72=2");

        REQUIRE (coarse.regions.size() == 1);
        CHECK (coarse.regions[0].envelope.release == doctest::Approx (0.5 + 2.0 * 64.0 / 127.0));
    }

    SUBCASE ("Velocity's amount taken off by a controller: all of it at set_hdcc99=1, under 1 % at set_cc99=1")
    {
        const auto fine = readSfz ("<control> set_hdcc99=1 <region> sample=a.wav amp_veltrack=100 amp_veltrack_oncc99=-100");
        const auto coarse = readSfz ("<control> set_cc99=1 <region> sample=a.wav amp_veltrack=100 amp_veltrack_oncc99=-100");

        REQUIRE (fine.regions.size() == 1);
        REQUIRE (coarse.regions.size() == 1);
        CHECK (fine.regions[0].velocityTrack == doctest::Approx (0.0));
        CHECK (coarse.regions[0].velocityTrack == doctest::Approx (100.0 - 100.0 / 127.0));
    }

    SUBCASE ("The controllers' defaults: 7 at 100, 10 at 64, 11 at 127, the rest at 0; and SFZ 1's forms")
    {
        const auto defaults = readSfz ("<region> sample=a.wav volume_oncc7=-12.7 pan_oncc10=127 tune_oncc11=127 gain_oncc1=50 "
                                       "offset_cc11=1000 ampeg_attackcc11=1 ampeg_hold_cc11=2 pitch_oncc7=127");

        REQUIRE (defaults.regions.size() == 1);
        const auto& region = defaults.regions[0];
        CHECK (region.volume == doctest::Approx (-10.0));
        CHECK (region.pan == doctest::Approx (127.0 * 0.5 / 100.0)); // controller 10 at one half exactly
        CHECK (region.tune == doctest::Approx (227.0));
        CHECK (region.start == 1000);
        CHECK (region.envelope.attack == doctest::Approx (1.0));
        CHECK (region.envelope.hold == doctest::Approx (2.0));
        CHECK (defaults.readAtStart.size() == 8);
        CHECK (defaults.unread.empty());
    }

    SUBCASE ("An amount on what Phazite doesn't read, or on a source that isn't a controller, isn't read")
    {
        const auto other = readSfz ("<region> sample=a.wav cutoff_oncc74=1200 volume_oncc131=6 amp_veltrack_curvecc1=2 volumecc7=3");

        REQUIRE (other.regions.size() == 1);
        CHECK (other.regions[0].volume == doctest::Approx (0.0));
        CHECK (other.readAtStart.empty());
        CHECK (namesOf (other.unread)
               == std::vector<std::string> { "amp_veltrack_curvecc1 1", "cutoff_oncc74 1", "volume_oncc131 1", "volumecc7 1" });
    }

    SUBCASE ("An amount's curve: 0 linear, 1 bipolar (2v - 1); another curve's amount isn't applied, and both are unread")
    {
        const auto curved = readSfz ("<region> sample=a.wav pan_oncc10=100 pan_curvecc10=1\n"
                                     "<region> sample=a.wav pan_curvecc10=1 pan_oncc10=100 volume_oncc11=-6 volume_curvecc11=0\n"
                                     "<region> sample=a.wav pan_oncc10=100\n"
                                     "<region> sample=a.wav tune_oncc11=100 tune_curvecc11=4\n"
                                     "<region> sample=a.wav tune_curvecc11=5 tune_oncc11=100\n"
                                     "<control> set_cc10=127\n"
                                     "<region> sample=a.wav pan_oncc10=100 pan_curvecc10=1\n");

        REQUIRE (curved.regions.size() == 6);
        CHECK (curved.regions[0].pan == doctest::Approx (0.0)); // the middle, as players have it
        CHECK (curved.regions[1].pan == doctest::Approx (0.0));
        CHECK (curved.regions[1].volume == doctest::Approx (-6.0));
        CHECK (curved.regions[2].pan == doctest::Approx (0.5));
        CHECK (curved.regions[3].tune == doctest::Approx (0.0));
        CHECK (curved.regions[4].tune == doctest::Approx (0.0));
        CHECK (curved.regions[5].pan == doctest::Approx (1.0));
        CHECK (namesOf (curved.unread) == std::vector<std::string> { "tune_curvecc11 2", "tune_oncc11 2" });
        CHECK (namesOf (curved.readAtStart)
               == std::vector<std::string> { "pan_curvecc10 3", "pan_oncc10 4", "volume_curvecc11 1", "volume_oncc11 1" });
    }

    SUBCASE ("A curve given twice takes its amount back from what was read once, and a level above's amount stays read")
    {
        const auto twice = readSfz ("<global> pan_oncc10=100\n"
                                    "<group> pan_oncc10=50 pan_curvecc10=2 pan_curvecc10=2 <region> sample=a.wav\n"
                                    "<group> <region> sample=b.wav\n");

        REQUIRE (twice.regions.size() == 2);
        CHECK (twice.regions[0].pan == doctest::Approx (0.0));
        CHECK (twice.regions[1].pan == doctest::Approx (0.5));
        CHECK (namesOf (twice.readAtStart) == std::vector<std::string> { "pan_oncc10 1" });
        CHECK (namesOf (twice.unread) == std::vector<std::string> { "pan_curvecc10 2", "pan_oncc10 1" });
    }

    SUBCASE ("A region's amounts and curves, with its levels', are at most 64, and its controllers' ranges 64: past them, unread")
    {
        std::string text = "<global>";

        for (auto i = 0; i < 64; ++i)
            text += " volume_oncc" + std::to_string (i) + "=1";

        text += "\n<region> sample=a.wav pan_oncc1=1 volume_oncc0=-2";

        for (auto i = 0; i < 65; ++i)
            text += " locc" + std::to_string (i) + "=0";

        const auto capped = readSfz (text);
        REQUIRE (capped.regions.size() == 1);
        CHECK (countOf (capped.unread, "pan_oncc1") == 1);
        CHECK (countOf (capped.readAtStart, "volume_oncc0") == 2); // one already there is set again
        CHECK (countOf (capped.unread, "locc64") == 1);
        CHECK (capped.unread.size() == 2);
    }

    SUBCASE ("A region whose controller's range holds at its starting value plays; one whose range doesn't is left out")
    {
        const auto ranges = readSfz ("<control> set_cc1=40 set_hdcc2=0.5\n"
                                     "<region> sample=a.wav locc1=30 hicc1=50\n"
                                     "<region> sample=b.wav locc1=41\n"
                                     "<region> sample=c.wav lohdcc2=0.4 hihdcc2=0.6\n"
                                     "<region> sample=d.wav hihdcc2=0.49\n"
                                     "<region> sample=e.wav locc3=1\n"
                                     "<region> sample=f.wav hicc3=0\n");

        REQUIRE (ranges.regions.size() == 3);
        CHECK (getSample (ranges, 0) == "a.wav");
        CHECK (getSample (ranges, 1) == "c.wav");
        CHECK (getSample (ranges, 2) == "f.wav");
        CHECK (ranges.leftOut.controller == 3);
    }

    SUBCASE ("The pedal: a range wholly at or above 64 plays while it is down, wholly below while it is up")
    {
        const auto pedal = readSfz ("<region> sample=a.wav locc64=64\n"
                                    "<region> sample=b.wav locc64=65 hicc64=127\n"
                                    "<region> sample=c.wav hicc64=63\n"
                                    "<region> sample=d.wav locc64=0 hicc64=127\n"
                                    "<region> sample=e.wav lohdcc64=0.6\n"
                                    "<region> sample=f.wav locc64=0 hicc64=100\n"
                                    "<region> sample=g.wav locc64=30 hicc64=100\n"
                                    "<region> sample=h.wav locc64=100 hicc64=90\n");

        REQUIRE (pedal.regions.size() == 6);
        CHECK (pedal.regions[0].pedal == sfz::Pedal::down);
        CHECK (pedal.regions[1].pedal == sfz::Pedal::down);
        CHECK (pedal.regions[2].pedal == sfz::Pedal::up);
        CHECK (pedal.regions[3].pedal == sfz::Pedal::either);
        CHECK (pedal.regions[4].pedal == sfz::Pedal::down);
        CHECK (pedal.regions[5].pedal == sfz::Pedal::either); // 0 to 100 holds the pedal's starting value, up
        CHECK (pedal.leftOut.controller == 2);                // 30 to 100 doesn't; nor 100 to 90
    }

    SUBCASE ("As sfizz, a <control> begun again forgets default_path, and keeps the starting values and the offsets")
    {
        const auto twice = readSfz ("<control> default_path=A/ set_cc1=127 note_offset=1 <region> sample=a.wav locc1=100 key=60\n"
                                    "<control> <region> sample=b.wav locc1=100 key=60\n"
                                    "<control> set_cc1=0 <region> sample=c.wav locc1=100 <region> sample=d.wav");

        REQUIRE (twice.regions.size() == 3);
        CHECK (getSample (twice, 0) == "A/a.wav");
        CHECK (getSample (twice, 1) == "b.wav");
        CHECK (twice.regions[1].loKey == 61);
        CHECK (getSample (twice, 2) == "d.wav");
    }
}

TEST_CASE ("A region on a keyswitch plays only where the keyswitch is sw_default's")
{
    const auto instrument = readSfz (R"(<global> sw_lokey=24 sw_hikey=26 sw_default=c1
<group> sw_last=24 <region> sample=a.wav
<group> sw_last=25 <region> sample=b.wav
<group> sw_down=24 <region> sample=c.wav
<group> sw_up=26 <region> sample=d.wav
<group> sw_previous=24 <region> sample=e.wav
<group> <region> sample=f.wav
)");

    REQUIRE (instrument.regions.size() == 4);
    CHECK (getSample (instrument, 0) == "a.wav");
    CHECK (getSample (instrument, 1) == "c.wav");
    CHECK (getSample (instrument, 2) == "e.wav");
    CHECK (getSample (instrument, 3) == "f.wav");
    CHECK (instrument.leftOut.keyswitch == 2);
    CHECK (instrument.unread.empty());

    SUBCASE ("Without sw_default, the first sw_last met is the default, and sw_last is listed as read at its starting value")
    {
        const auto noDefault = readSfz ("<region> sample=a.wav sw_last=24 <region> sample=b.wav");
        CHECK (noDefault.regions.size() == 2);
        CHECK (noDefault.leftOut.keyswitch == 0);
        CHECK (namesOf (noDefault.readAtStart) == std::vector<std::string> { "sw_last 1" });

        const auto first = readSfz ("<group> sw_last=25 <region> sample=a.wav <group> sw_last=24 <region> sample=b.wav "
                                    "<group> sw_down=25 <region> sample=c.wav");
        REQUIRE (first.regions.size() == 2);
        CHECK (getSample (first, 0) == "a.wav");
        CHECK (getSample (first, 1) == "c.wav");
        CHECK (first.leftOut.keyswitch == 1);

        const auto swapped = readSfz ("<group> sw_last=24 <region> sample=b.wav <group> sw_last=25 <region> sample=a.wav");
        REQUIRE (swapped.regions.size() == 1);
        CHECK (getSample (swapped, 0) == "b.wav");

        // sw_default given after the regions it would choose among doesn't reach them: each is judged as it ends.
        const auto late = readSfz ("<group> sw_last=24 <region> sample=a.wav <group> sw_last=25 <region> sample=b.wav "
                                   "<global> sw_default=25 <group> sw_last=25 <region> sample=c.wav");
        REQUIRE (late.regions.size() == 2);
        CHECK (getSample (late, 0) == "a.wav");
        CHECK (getSample (late, 1) == "c.wav");
    }
}

TEST_CASE ("Every region left out is counted by why")
{
    const auto instrument = readSfz (R"(<region> key=60
<region> sample= key=60
<region> sample=*sine
<region> sample=*noise
<region> sample=/abs.wav
<region> sample=a.wav trigger=first
<region> sample=a.wav trigger=legato
<region> sample=a.wav on_locc20=64
<region> sample=a.wav start_hihdcc20=1
<region> sample=a.wav hikey=-1
<region> sample=a.wav key=-1
<region> sample=a.wav end=-1
<region> sample=a.wav offset=10 end=9
<region> sample=a.wav lokey=62 hikey=61
<region> sample=a.wav lovel=100 hivel=99
<region> sample=a.wav lorand=0.5 hirand=0.5
<region> sample=a.wav seq_length=2 seq_position=3
<global> sw_default=11
<region> sample=a.wav sw_last=10
<global>
<region> sample=a.wav end=0
<region> sample=a.wav locc1=1
<region> sample=a.wav offset=10 end=10
<region> sample=kept.wav
)");

    REQUIRE (instrument.regions.size() == 2);
    CHECK (instrument.regions[0].end == std::optional<std::int64_t> (11));
    CHECK (getSample (instrument, 1) == "kept.wav");

    const auto& leftOut = instrument.leftOut;
    CHECK (leftOut.noSample == 2);
    CHECK (leftOut.generated == 2);
    CHECK (leftOut.pathRefused == 1);
    CHECK (leftOut.trigger == 6);
    CHECK (leftOut.emptyRange == 7);
    CHECK (leftOut.keyswitch == 1);
    CHECK (leftOut.controller == 1);
    CHECK (leftOut.beyondLimits == 0);
    CHECK (leftOut.total() == 20);
}

TEST_CASE ("What Phazite doesn't read is listed by name with its count, sorted, and headers skipped whole")
{
    const auto instrument = readSfz (R"(<control> label_cc7=Volume hint_ram_based=1
<global> Cutoff=1000 fil_type=lpf_2p
<effect> type=reverb bus=fx1
<curve> curve_index=1 v000=0
<midi> anything=1
<sample> name=a.wav data=xyz
<group> cutoff=500 amp_velcurve_64=0.5 amp_velcurve_127=1 off_mode=normal
<region> sample=a.wav cutoff=800 eg01_time1=0.1
)");

    REQUIRE (instrument.regions.size() == 1);
    CHECK (namesOf (instrument.unread)
           == std::vector<std::string> { "<curve> 1", "<effect> 1", "<midi> 1", "<sample> 1", "amp_velcurve_127 1", "amp_velcurve_64 1",
                                         "cutoff 3", "eg01_time1 1", "fil_type 1", "hint_ram_based 1", "label_cc7 1", "off_mode 1" });
    CHECK (instrument.unreadOthers == 0);
}

TEST_CASE ("The reader stops at its limits, each at its edge")
{
    SUBCASE ("The main text's size")
    {
        const std::string text = "<region> sample=a.wav";
        sfz::Limits limits;
        limits.mostMainBytes = text.size();
        CHECK (readSfz (text, {}, limits).regions.size() == 1);

        limits.mostMainBytes = text.size() - 1;
        const auto large = readSfz (text, {}, limits);
        CHECK (large.problem == sfz::Problem::tooLarge);
        CHECK (large.regions.empty());
    }

    SUBCASE ("The text with what it includes, each time it is included")
    {
        const std::string text = "#include \"a.sfzh\"\n#include \"a.sfzh\"";
        const Files files { { "a.sfzh", "<region> sample=a.wav" } };
        sfz::Limits limits;
        // And the sound file's path, as joined to default_path (none here), once.
        limits.mostBytes = text.size() + 2 * files.at ("a.sfzh").size() + std::string ("a.wav").size();
        CHECK (readSfz (text, files, limits).regions.size() == 2);

        limits.mostBytes = text.size() + 2 * files.at ("a.sfzh").size() - 1;
        const auto large = readSfz (text, files, limits);
        CHECK (large.problem == sfz::Problem::tooLarge);
        CHECK (large.problemLine == 2);
        CHECK (large.problemInclude == "a.sfzh");
    }

    SUBCASE ("A text read as Windows-1252, the main one or an included one, counts what it grows by as bytes read")
    {
        const std::string text = "// " + std::string (100, '\x93'); // each a curly quote, 3 bytes
        CHECK (readSfz (text).bytesRead == text.size() + 200);

        sfz::Limits limits;
        limits.mostBytes = text.size() + 199;
        CHECK (readSfz (text, {}, limits).problem == sfz::Problem::tooLarge);
        limits.mostBytes = text.size() + 200;
        CHECK (readSfz (text, {}, limits).problem == sfz::Problem::none);

        const std::string including = "#include \"a.sfzh\"";
        const Files files { { "a.sfzh", "// " + std::string (100, '\x93') } };
        CHECK (readSfz (including, files).bytesRead == including.size() + 103 + 200);
    }

    SUBCASE ("Includes inside includes")
    {
        auto chain = [] (int depth)
        {
            Files files;

            for (auto i = 1; i <= depth; ++i)
                files["f" + std::to_string (i) + ".sfzh"] =
                    i < depth ? "#include \"f" + std::to_string (i + 1) + ".sfzh\"" : "<region> sample=a.wav";

            return files;
        };

        sfz::Limits limits;
        CHECK (readSfz ("#include \"f1.sfzh\"", chain (limits.mostIncludeDepth), limits).regions.size() == 1);

        const auto deep = readSfz ("#include \"f1.sfzh\"", chain (limits.mostIncludeDepth + 1), limits);
        CHECK (deep.problem == sfz::Problem::includesTooDeep);
        CHECK (deep.problemFile == "f16.sfzh");
        CHECK (deep.problemInclude == "f17.sfzh");
    }

    SUBCASE ("Regions, and sound files")
    {
        sfz::Limits limits;
        limits.mostRegions = 3;
        limits.mostSamples = 2;

        const auto many = readSfz ("<region> sample=a.wav <region> sample=b.wav <region> sample=c.wav <region> sample=a.wav "
                                   "<region> sample=b.wav <region> sample=*sine",
                                   {}, limits);

        // c.wav past the most sound files; then, the most regions made, every region begun after them, whatever it is.
        CHECK (many.regions.size() == 3);
        CHECK (many.samples == std::vector<std::string> { "a.wav", "b.wav" });
        CHECK (many.leftOut.beyondLimits == 3);
        CHECK (many.leftOut.generated == 0);
    }

    SUBCASE ("Variables, and a value's bytes once they are put in")
    {
        sfz::Limits limits;
        limits.mostVariables = 2;
        limits.mostValueBytes = 9;

        const auto bounded = readSfz ("#define $A a\n#define $B b\n#define $C c\n#define $A A\n"
                                      "<region> sample=$A$B$C.wav\n<region> sample=123456789\n<region> sample=$A234567890",
                                      {}, limits);

        CHECK (countOf (bounded.unread, "#define") == 1);
        REQUIRE (bounded.regions.size() == 2);
        CHECK (getSample (bounded, 0) == "Ab$C.wav");
        CHECK (getSample (bounded, 1) == "123456789");
        CHECK (countOf (bounded.unread, "sample") == 1); // ten bytes once $A is put in
        CHECK (bounded.leftOut.noSample == 1);
    }

    SUBCASE ("The names of what isn't read: their number and their bytes")
    {
        sfz::Limits limits;
        limits.mostNames = 2;
        limits.mostNameBytes = 10;

        const auto counted = readSfz ("<region> sample=a.wav abcde=1 fghij=1 abcde=2 k=1 l=1", {}, limits);
        CHECK (namesOf (counted.unread) == std::vector<std::string> { "abcde 2", "fghij 1" });
        CHECK (counted.unreadOthers == 2);

        limits.mostNames = 3;
        const auto byBytes = readSfz ("<region> sample=a.wav abcde=1 fghij=1 k=1", {}, limits);
        CHECK (namesOf (byBytes.unread) == std::vector<std::string> { "abcde 1", "fghij 1" });
        CHECK (byBytes.unreadOthers == 1);
    }
}

TEST_CASE ("A grand piano's instrument reads its layers, its pedal's strings, its release at its controller's value, and "
           "lists what Phazite doesn't read")
{
    const auto piano = phazite::test::getPianoLikeSfz();
    const auto instrument = sfz::read (piano.main, phazite::test::includesOf (piano));

    CHECK (phazite::test::checkSfzInstrument (instrument) == "");
    CHECK (instrument.problem == sfz::Problem::none);
    REQUIRE (instrument.regions.size() == 18);
    REQUIRE (instrument.samples.size() == 18);
    CHECK (instrument.leftOut.total() == 0);

    const std::vector<std::pair<int, int>> layers { { 1, 40 }, { 41, 70 }, { 71, 95 }, { 96, 115 }, { 116, 127 }, { 1, 127 } };
    const std::vector<std::string> folders { "pp", "p", "mf", "f", "ff", "res" };

    for (std::size_t layer = 0; layer < layers.size(); ++layer)
    {
        CAPTURE (layer);

        for (std::size_t note = 0; note < 3; ++note)
        {
            const auto& region = instrument.regions[layer * 3 + note];
            CHECK (region.loVelocity == layers[layer].first);
            CHECK (region.hiVelocity == layers[layer].second);
            CHECK (region.envelope.release == doctest::Approx (0.7));
            CHECK (region.envelope.attack == doctest::Approx (0.001));
            CHECK (region.velocityTrack == doctest::Approx (0.0));
            CHECK (region.pedal == (layer == 5 ? sfz::Pedal::down : sfz::Pedal::either));
            CHECK (region.volume == doctest::Approx (layer == 5 ? -11.0 : 0.0));
            CHECK (region.tune == doctest::Approx (layer == 5 ? -1200.0 : 0.0));
        }

        CHECK (getSample (instrument, layer * 3) == "../Samples/" + folders[layer] + "/A0.wav");
        CHECK (getSample (instrument, layer * 3 + 2) == "../Samples/" + folders[layer] + "/E1 soft.wav");
    }

    CHECK (instrument.regions[0].loKey == 21);
    CHECK (instrument.regions[0].hiKey == 21);
    CHECK (instrument.regions[0].root == 21);
    CHECK (instrument.regions[1].loKey == 22);
    CHECK (instrument.regions[1].hiKey == 26);
    CHECK (instrument.regions[1].root == 24);
    CHECK (instrument.regions[2].root == 28);

    CHECK (namesOf (instrument.unread)
           == std::vector<std::string> { "<curve> 1", "cutoff 1", "label_cc72 1", "note_polyphony 1", "off_mode 5", "off_time 5",
                                         "sustain_cc 1" });
    CHECK (namesOf (instrument.readAtStart) == std::vector<std::string> { "amp_veltrack_oncc99 1", "ampeg_release_oncc72 1" });
}

TEST_CASE ("The other test texts read as they are written")
{
    const auto texts = phazite::test::getSfzTestTexts();
    REQUIRE (texts.size() == 4);

    const auto kit = sfz::read (texts[1].main, phazite::test::includesOf (texts[1]));
    CHECK (phazite::test::checkSfzInstrument (kit) == "");
    REQUIRE (kit.regions.size() == 6);
    CHECK (getSample (kit, 0) == "Kit/Kick 1.wav");
    CHECK (kit.regions[1].sequencePosition == 2);
    CHECK (kit.regions[2].offBy == std::optional<std::int64_t> (3));
    CHECK (kit.regions[5].trigger == sfz::Trigger::release);
    CHECK (kit.leftOut.keyswitch == 1);
    CHECK (kit.leftOut.generated == 1);

    const auto all = sfz::read (texts[2].main, phazite::test::includesOf (texts[2]));
    CHECK (phazite::test::checkSfzInstrument (all) == "");
    REQUIRE (all.regions.size() == 1);
    CHECK (all.unread.empty());
    CHECK (all.regions[0].loVelocity == 1);
    CHECK (all.regions[0].loopMode == std::optional (sfz::LoopMode::sustain));

    const auto latin = sfz::read (texts[3].main, phazite::test::includesOf (texts[3]));
    REQUIRE (latin.regions.size() == 1);
    CHECK (getSample (latin, 0) == "Pi\xc3\xa9no.wav");
}

TEST_CASE ("An instrument on disk is read with the files it includes from its own folder")
{
    phazite::test::TemporaryFolder temporary;
    const auto programs = temporary.folder.getChildFile ("Piano/Programs");
    REQUIRE (programs.createDirectory());
    REQUIRE (programs.getChildFile ("Piano.sfz").replaceWithText ("<control> default_path=../Samples/\n#include \"Common/notes.sfzh\"\n"));
    REQUIRE (programs.getChildFile ("Common").createDirectory());
    REQUIRE (programs.getChildFile ("Common/notes.sfzh").replaceWithText ("<region> sample=C4.wav key=60\n"));

    const auto instrument = sfz::readFile (programs.getChildFile ("Piano.sfz"));
    CHECK (instrument.problem == sfz::Problem::none);
    REQUIRE (instrument.regions.size() == 1);
    CHECK (getSample (instrument, 0) == "../Samples/C4.wav");

    CHECK (sfz::readFile (programs.getChildFile ("Gone.sfz")).problem == sfz::Problem::fileMissing);

    sfz::Limits limits;
    limits.mostMainBytes = 10;
    CHECK (sfz::readFile (programs.getChildFile ("Piano.sfz"), limits).problem == sfz::Problem::tooLarge);

    SUBCASE ("Only a regular file is read, as the main file or an include")
    {
        REQUIRE (programs.getChildFile ("Folder.sfzh").createDirectory());
        CHECK (sfz::readFile (programs.getChildFile ("Folder.sfzh")).problem == sfz::Problem::fileMissing);

        REQUIRE (programs.getChildFile ("Into folder.sfz").replaceWithText ("#include \"Folder.sfzh\"\n"));
        CHECK (sfz::readFile (programs.getChildFile ("Into folder.sfz")).problem == sfz::Problem::fileMissing);
    }

    SUBCASE ("An include through a link or a junction is read only where it lands inside the instrument's tree")
    {
        // The tree is the main file's folder two levels up: Library/Piano/Programs/../.. is Library.
        const auto deep = temporary.folder.getChildFile ("Library/Piano/Programs");
        REQUIRE (deep.createDirectory());
        const auto outside = temporary.folder.getChildFile ("Outside");
        const auto inside = temporary.folder.getChildFile ("Library/Shared");
        REQUIRE (outside.createDirectory());
        REQUIRE (inside.createDirectory());
        REQUIRE (outside.getChildFile ("x.sfzh").replaceWithText ("<region> sample=Outside.wav\n"));
        REQUIRE (inside.getChildFile ("x.sfzh").replaceWithText ("<region> sample=Inside.wav\n"));

        const auto linked = phazite::test::linkFolder (deep.getChildFile ("Out"), phazite::test::asTheFileSystemSpells (outside))
                            && phazite::test::linkFolder (deep.getChildFile ("In"), phazite::test::asTheFileSystemSpells (inside));

        if (! linked)
        {
            MESSAGE ("skipped: this system made no link to a folder");
            return;
        }

        REQUIRE (deep.getChildFile ("Out.sfz").replaceWithText ("#include \"Out/x.sfzh\"\n"));
        REQUIRE (deep.getChildFile ("In.sfz").replaceWithText ("#include \"In/x.sfzh\"\n"));

        const auto out = sfz::readFile (deep.getChildFile ("Out.sfz"));
        CHECK (out.problem == sfz::Problem::fileMissing);
        CHECK (out.problemInclude == "Out/x.sfzh");

        const auto in = sfz::readFile (deep.getChildFile ("In.sfz"));
        CHECK (in.problem == sfz::Problem::none);
        REQUIRE (in.regions.size() == 1);
        CHECK (getSample (in, 0) == "Inside.wav");
    }

    SUBCASE ("A main file whose name isn't valid Unicode is read, and the reader throws nothing")
    {
#if JUCE_WINDOWS
        // An unpaired surrogate, which a Windows file name may hold and UTF-8 can't.
        const auto path =
            std::filesystem::path (programs.getFullPathName().toWideCharPointer()) / (std::wstring (L"Odd ") + wchar_t (0xd800) + L".sfz");

        {
            std::ofstream out (path, std::ios::binary);
            out << "<region> sample=a.wav\n";
        }

        const juce::File odd (juce::String (path.wstring().c_str()));

        if (! odd.existsAsFile())
        {
            MESSAGE ("skipped: JUCE doesn't name this file as Windows does");
            return;
        }

        sfz::Instrument oddRead;
        CHECK_NOTHROW (oddRead = sfz::readFile (odd));
        CHECK (oddRead.problem == sfz::Problem::none);
        CHECK (oddRead.regions.size() == 1);
#else
        MESSAGE ("skipped: a file name here is bytes, which the reader passes on as they are");
#endif
    }

    SUBCASE ("An include of a FIFO is not opened, so the reader doesn't wait for a writer that never comes")
    {
        const auto pipe = programs.getChildFile ("Pipe.sfzh");

        if (! phazite::test::makeFifo (pipe))
        {
            MESSAGE ("skipped: this system makes no FIFO");
            return;
        }

        REQUIRE (programs.getChildFile ("Pipe.sfz").replaceWithText ("#include \"Pipe.sfzh\"\n"));
        CHECK (sfz::readFile (programs.getChildFile ("Pipe.sfz")).problem == sfz::Problem::fileMissing);
        CHECK (sfz::readFile (pipe).problem == sfz::Problem::fileMissing);
    }
}

TEST_CASE ("An instrument on disk lists the files its text was read from, and its read stops between two of them once asked to")
{
    phazite::test::TemporaryFolder temporary;
    const auto folder = temporary.folder.getChildFile ("Kit");
    REQUIRE (folder.createDirectory());
    REQUIRE (folder.getChildFile ("Kit.sfz").replaceWithText ("#include \"a.sfzh\"\n#include \"b.sfzh\"\n#include \"a.sfzh\"\n"));
    REQUIRE (folder.getChildFile ("a.sfzh").replaceWithText ("<region> sample=a.wav\n"));
    REQUIRE (folder.getChildFile ("b.sfzh").replaceWithText ("<region> sample=b.wav\n"));

    // Each once, the main file first, where they lie (as the file system spells it: RealPaths.h).
    const auto read = sfz::readFile (folder.getChildFile ("Kit.sfz"));
    const auto real = phazite::test::asTheFileSystemSpells (folder);
    REQUIRE (read.problem == sfz::Problem::none);
    REQUIRE (read.files.size() == 3);
    CHECK (read.files[0] == real.getChildFile ("Kit.sfz"));
    CHECK (read.files[1] == real.getChildFile ("a.sfzh"));
    CHECK (read.files[2] == real.getChildFile ("b.sfzh"));
    CHECK (sfz::read ("<region> sample=a.wav", [] (const std::string&) { return std::nullopt; }).files.empty());

    // Asked to stop at its second include: it ends there, with nothing.
    auto asked = 0;
    const auto stopped = sfz::readFile (folder.getChildFile ("Kit.sfz"), {}, [&asked] { return ++asked >= 2; });
    CHECK (stopped.problem == sfz::Problem::stopped);
    CHECK (stopped.regions.empty());
    CHECK (stopped.files.empty());
    CHECK (asked == 2);
}

TEST_CASE ("A link on an instrument's way is read, never followed out of its tree: one that leads out and back in is refused")
{
    // The tree: Library. Library/Kit/Out leads out to Away, and Away/Back leads back in to Library/Samples. Each link names
    // its folder as the file system spells it (RealPaths.h), as a user's does: a link's target is judged by its names alone.
    phazite::test::TemporaryFolder temporary;
    const auto where = phazite::test::asTheFileSystemSpells (temporary.folder);
    const auto library = where.getChildFile ("Library");
    const auto kit = library.getChildFile ("Drums/Kit");
    const auto samples = library.getChildFile ("Samples");
    const auto away = where.getChildFile ("Away");
    REQUIRE (kit.createDirectory());
    REQUIRE (samples.createDirectory());
    REQUIRE (away.createDirectory());
    REQUIRE (samples.getChildFile ("hit.wav").replaceWithText ("not a sound, but a file"));
    REQUIRE (samples.getChildFile ("in.sfzh").replaceWithText ("<region> sample=hit.wav\n"));
    REQUIRE (kit.getChildFile ("Kit.sfz").replaceWithText ("#include \"Out/Back/in.sfzh\"\n"));

    if (! phazite::test::linkFolder (kit.getChildFile ("Out"), away) || ! phazite::test::linkFolder (away.getChildFile ("Back"), samples)
        || ! phazite::test::linkFolder (kit.getChildFile ("In"), samples))
    {
        MESSAGE ("skipped: this system made no link to a folder");
        return;
    }

    const auto main = kit.getChildFile ("Kit.sfz");
    CHECK_FALSE (sfz::findFileInTree (main, "Out/Back/hit.wav").has_value());
    CHECK (sfz::readFile (main).problem == sfz::Problem::fileMissing);

    // One that stays inside is followed as before, its target named where it lies.
    const auto inside = sfz::findFileInTree (main, "In/hit.wav");
    REQUIRE (inside.has_value());
    CHECK (*inside == samples.getChildFile ("hit.wav"));
    CHECK (sfz::findFileInTree (main, "../../Samples/hit.wav") == std::optional (samples.getChildFile ("hit.wav")));
}

TEST_CASE ("The reader's work grows in proportion to the regions it reads")
{
    auto makeText = [] (int regions)
    {
        std::string text =
            "#define $ROOT Samples\n#define $VOLUME -3\n<control> set_hdcc72=0.5\n<global> ampeg_release_oncc72=1 cutoff=100\n";

        for (auto i = 0; i < regions; ++i)
            text += "<region> sample=$ROOT/Sound " + std::to_string (i) + ".wav key=" + std::to_string (i % 128)
                    + " volume=$VOLUME locc1=0 off_time=1\n";

        return text;
    };

    sfz::Limits limits;
    limits.mostSamples = 16384;

    const auto small = makeText (4096), large = makeText (16384);
    sfz::Instrument instrument;

    const auto smallCount = phazite::test::countAllocations ([&] { instrument = sfz::read (small, {}, limits); });
    CHECK (instrument.regions.size() == 4096);

    const auto largeCount = phazite::test::countAllocations ([&] { instrument = sfz::read (large, {}, limits); });
    CHECK (instrument.regions.size() == 16384);
    CHECK (instrument.samples.size() == 16384);
    CHECK (countOf (instrument.unread, "off_time") == 16384);

    if (smallCount.has_value() && largeCount.has_value())
    {
        MESSAGE ("allocations: " << *smallCount << " for 4,096 regions, " << *largeCount << " for 16,384");
        CHECK (*largeCount <= 4 * *smallCount + 64);
    }
}

TEST_CASE ("The reader's work is at most a constant times the bytes it reads, for the worst texts found, at 256 KiB and 1 MiB")
{
    // The bytes a read may take, lowered from 32 MiB so that the texts that reach it take little time: the bound is a
    // byte's, the same at any limit.
    sfz::Limits limits;
    limits.mostBytes = 2u << 20;

    // Steps of work (Instrument::work) for each byte read (Instrument::bytesRead: the text, what it includes each time, and
    // what variables and default_path add), whatever the text, from the limits: at most 12 for scanning, expanding,
    // joining and counting names (the worst found of these takes 10.0: a region of amounts past the most, each opcode's
    // name expanded, lowered, looked up and counted), and for an opcode that adds to a level's list of controllers'
    // amounts or ranges, at most 3 × mostControllerEntries + 10 over its 8 bytes (`locc0=0 `, the shortest): the list
    // copied from the levels above, the binary search's 8 steps, the entries after it moved to make room, the sums or
    // verdicts worked out again for the next region, and 2 for the level's own. That is 38 a byte at the default 64
    // entries; the worst found takes 16.7 (groups without end, each copying the global's full lists and adding an entry at
    // their front).
    const std::uint64_t mostWorkPerByte = 12 + ((std::uint64_t) (3 * limits.mostControllerEntries) + 10 + 7) / 8;
    CHECK (mostWorkPerByte == 38);

    // A text of a head and units, each made by its number, to at least `bytes`.
    auto fill = [] (std::string text, std::size_t bytes, const std::function<std::string (int)>& unit)
    {
        for (auto i = 0; text.size() < bytes; ++i)
            text += unit (i);

        return text;
    };

    auto amounts = [] (int count, const std::string& form, const std::string& value = "1")
    {
        std::string text;

        for (auto i = 0; i < count; ++i)
            text += " " + form + std::to_string (i) + "=" + value;

        return text;
    };

    struct Worst
    {
        const char* name;
        std::function<std::string (std::size_t)> make;
        std::function<Files (std::size_t)> files = [] (std::size_t) { return Files(); };
    };

    const std::vector<Worst> worst {
        {
            "one fat group, then regions of 8 bytes",
            [&] (std::size_t bytes)
            {
                return fill ("<group> sample=" + std::string (4000, 's') + ".wav" + amounts (64, "volume_oncc") + amounts (64, "locc", "0")
                                 + "\n",
                             bytes, [] (int) { return std::string ("<region>"); });
            },
        },
        {
            "every amount a region may have, then regions that each add one",
            [&] (std::size_t bytes)
            {
                return fill ("<global> sample=a.wav" + amounts (63, "volume_oncc") + amounts (63, "locc", "0") + "\n", bytes,
                             [] (int) { return std::string ("<region> pan_oncc1=1 hicc70=1\n"); });
            },
        },
        {
            "groups without end, each copying the global's full lists and adding an entry at their front",
            [&] (std::size_t bytes)
            {
                std::string global = "<global>";

                for (auto i = 1; i < 64; ++i)
                    global += " pan_cc" + std::to_string (i) + "=0 locc" + std::to_string (i) + "=0";

                return fill (global + "\n", bytes, [] (int) { return std::string ("<group>gain_cc0=0 locc0=0\n"); });
            },
        },
        {
            "one region of amounts past the most",
            [&] (std::size_t bytes)
            { return fill ("<region> sample=a.wav", bytes, [] (int i) { return " pan_oncc" + std::to_string (i % 128) + "=1"; }); },
        },
        {
            "a variable of 4,000 bytes in every value",
            [&] (std::size_t bytes)
            {
                return fill ("#define $X " + std::string (4000, 'x') + "\n<region> sample=a.wav\n", bytes,
                             [] (int) { return std::string (" a=$X"); });
            },
        },
        {
            "a variable of 4,000 bytes as every opcode's name",
            [&] (std::size_t bytes)
            {
                return fill ("#define $N " + std::string (4000, 'n') + "\n<region> sample=a.wav\n", bytes,
                             [] (int) { return std::string (" $N=1"); });
            },
        },
        {
            "headers of 4,000 bytes",
            [&] (std::size_t bytes) { return fill ({}, bytes, [] (int) { return "<" + std::string (4000, 'h') + ">\n"; }); },
        },
        {
            "a default_path of 4,000 bytes before sound files each named once",
            [&] (std::size_t bytes)
            {
                return fill ("<control> default_path=" + std::string (4000, 'd') + "/\n", bytes,
                             [] (int i) { return "<region> sample=" + std::to_string (i) + "\n"; });
            },
        },
        { "a file included again and again",
          [&] (std::size_t bytes) { return fill ({}, bytes, [] (int) { return std::string ("#include \"a.sfzh\"\n"); }); },
          [] (std::size_t) { return Files { { "a.sfzh", "<region> sample=a.wav key=1\n" } }; } },
        { "a long include path, again and again", [&] (std::size_t bytes)
          { return fill ("#define $P " + std::string (4000, 'p') + "\n", bytes, [] (int) { return std::string ("#include \"$P\"\n"); }); },
          [] (std::size_t) { return Files { { std::string (4000, 'p'), "<region> sample=a.wav\n" } }; } },
        { "default_path changed between regions that share a long sound file's path",
          [&] (std::size_t bytes)
          {
              return fill ("<group> sample=" + std::string (4000, 's') + ".wav\n", bytes,
                           [] (int) { return std::string ("<control> default_path=x <region>\n<control> <region>\n"); });
          } },
        { "includes made from a file in a folder of a long name",
          [&] (std::size_t) { return "#define $P " + std::string (4000, 'p') + "\n#include \"$P/a.sfzh\"\n"; },
          [&] (std::size_t bytes)
          {
              const std::string folder (4000, 'p');
              return Files { { folder + "/a.sfzh", fill ({}, bytes, [] (int) { return std::string ("#include \"b.sfzh\"\n"); }) },
                             { folder + "/b.sfzh", "<region> sample=a.wav\n" } };
          } },
    };

    for (const auto& text : worst)
    {
        for (const std::size_t bytes : { std::size_t (256) << 10, std::size_t (1) << 20 })
        {
            CAPTURE (text.name);
            CAPTURE (bytes);
            const auto instrument = readSfz (text.make (bytes), text.files (bytes), limits);

            MESSAGE (std::string (text.name) << ", " << (bytes >> 10) << " KiB: " << instrument.bytesRead << " bytes read, "
                                             << instrument.work << " steps, "
                                             << (double) instrument.work / (double) std::max<std::size_t> (1, instrument.bytesRead)
                                             << " a byte; problem " << (int) instrument.problem << ", " << instrument.regions.size()
                                             << " regions");

            CHECK (instrument.bytesRead >= bytes);
            CHECK (instrument.bytesRead <= limits.mostBytes + 2 * limits.mostValueBytes);
            CHECK (instrument.work >= instrument.bytesRead);
            CHECK (instrument.work <= mostWorkPerByte * instrument.bytesRead);
        }
    }
}
