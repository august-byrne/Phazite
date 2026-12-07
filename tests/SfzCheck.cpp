// SPDX-License-Identifier: AGPL-3.0-or-later
#include "SfzCheck.h"

#include <cmath>
#include <cstdint>
#include <initializer_list>
#include <optional>
#include <set>
#include <string_view>
#include <type_traits>
#include <vector>

#if JUCE_LINUX || JUCE_MAC || JUCE_BSD
    #include <sys/stat.h>
    #include <sys/types.h>
#endif

namespace phazite::test
{
namespace
{
    template <typename Number>
    bool isWithin (Number value, Number least, Number most)
    {
        if constexpr (std::is_floating_point_v<Number>)
            if (! std::isfinite (value))
                return false;

        return value >= least && value <= most;
    }

    // A name a list may hold: [a-z0-9_], 1 to sfz::mostListedNameBytes of them, alone, after '#', or between '<' and '>'.
    bool isListableName (std::string_view name)
    {
        if (name.size() >= 2 && name.front() == '<' && name.back() == '>')
            name = name.substr (1, name.size() - 2);
        else if (! name.empty() && name.front() == '#')
            name.remove_prefix (1);

        if (name.empty() || name.size() > sfz::mostListedNameBytes)
            return false;

        for (const auto c : name)
            if (! ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_'))
                return false;

        return true;
    }

    // A text the window may show as it is: valid UTF-8, no control character, no bidirectional or invisible control.
    bool isShowable (std::string_view text)
    {
        std::size_t i = 0;

        while (i < text.size())
        {
            const auto first = (std::uint32_t) (unsigned char) text[i];
            std::uint32_t point = first;
            std::size_t extra = 0;

            if (first >= 0xc2 && first <= 0xdf)
            {
                extra = 1;
                point = first & 0x1fu;
            }
            else if (first >= 0xe0 && first <= 0xef)
            {
                extra = 2;
                point = first & 0x0fu;
            }
            else if (first >= 0xf0 && first <= 0xf4)
            {
                extra = 3;
                point = first & 0x07u;
            }
            else if (first >= 0x80)
            {
                return false;
            }

            if (text.size() - i <= extra)
                return false;

            for (std::size_t k = 1; k <= extra; ++k)
            {
                const auto next = (std::uint32_t) (unsigned char) text[i + k];

                if ((next & 0xc0u) != 0x80u)
                    return false;

                point = (point << 6) | (next & 0x3fu);
            }

            if (point < 0x20 || (point >= 0x7f && point <= 0x9f) || point == 0xad || point == 0x34f || point == 0x61c || point == 0x180e
                || (point >= 0x200b && point <= 0x200f) || point == 0x2028 || point == 0x2029 || (point >= 0x202a && point <= 0x202e)
                || (point >= 0x2060 && point <= 0x2069) || (point >= 0xfe00 && point <= 0xfe0f) || point == 0xfeff
                || (point >= 0xfff9 && point <= 0xfffb) || (point >= 0xe0000 && point <= 0xe007f) || (point >= 0xe0100 && point <= 0xe01ef))
                return false;

            i += extra + 1;
        }

        return true;
    }

    void checkList (const std::vector<sfz::Counted>& list, int others, const sfz::Limits& limits, const std::string& what,
                    std::string& problems)
    {
        if ((int) list.size() > limits.mostNames)
            problems += what + ": more names than the limit\n";

        if (others < 0)
            problems += what + ": others below 0\n";

        std::size_t bytes = 0;

        for (std::size_t i = 0; i < list.size(); ++i)
        {
            bytes += list[i].name.size();

            if (! isListableName (list[i].name))
                problems += what + ": a name the list may not hold, of " + std::to_string (list[i].name.size()) + " bytes\n";

            if (list[i].count <= 0)
                problems += what + ": " + list[i].name + " counted " + std::to_string (list[i].count) + " times\n";

            if (i > 0 && ! (list[i - 1].name < list[i].name))
                problems += what + ": " + list[i].name + " out of order or twice\n";
        }

        if (bytes > limits.mostNameBytes)
            problems += what + ": more names' bytes than the limit\n";
    }
} // namespace

std::string checkSfzInstrument (const sfz::Instrument& instrument, const sfz::Limits& limits)
{
    std::string problems;

    for (const auto* shown : { &instrument.problemFile, &instrument.problemInclude })
        if (shown->size() > sfz::mostShownBytes || ! isShowable (*shown))
            problems += "problem: a path it names isn't one to show as it is\n";

    if (instrument.problem != sfz::Problem::none)
    {
        if (! instrument.regions.empty() || ! instrument.samples.empty() || ! instrument.unread.empty() || ! instrument.readAtStart.empty()
            || instrument.leftOut.total() != 0)
            problems += "problem: an instrument with a problem holds more than its problem\n";

        return problems;
    }

    if ((int) instrument.regions.size() > limits.mostRegions)
        problems += "limits: more regions than the limit\n";

    if ((int) instrument.samples.size() > limits.mostSamples)
        problems += "limits: more sound files than the limit\n";

    std::set<std::string> paths;

    for (const auto& path : instrument.samples)
    {
        if (sfz::normalisePath (path) != std::optional<std::string> (path))
            problems += "path: " + path + " isn't a path the reader allows, as it is\n";

        if (! paths.insert (path).second)
            problems += "path: " + path + " twice\n";
    }

    std::vector<bool> named (instrument.samples.size(), false);

    for (std::size_t i = 0; i < instrument.regions.size(); ++i)
    {
        const auto& region = instrument.regions[i];
        const auto where = "region " + std::to_string (i) + ": ";

        if (region.sample < 0 || region.sample >= (int) instrument.samples.size())
        {
            problems += where + "sound file index " + std::to_string (region.sample) + " out of range\n";
        }
        else
        {
            named[(std::size_t) region.sample] = true;
        }

        if (! isWithin (region.loKey, 0, 127) || ! isWithin (region.hiKey, 0, 127) || region.loKey > region.hiKey)
            problems += where + "keys " + std::to_string (region.loKey) + " to " + std::to_string (region.hiKey) + "\n";

        if (! isWithin (region.loVelocity, 1, 127) || ! isWithin (region.hiVelocity, 1, 127) || region.loVelocity > region.hiVelocity)
            problems += where + "velocities out of range\n";

        if (! isWithin (region.root, 0, 127) || (region.rootFromFile && region.root != 60))
            problems += where + "root out of range\n";

        if (! isWithin (region.keyTrack, -sfz::mostKeyTrack, sfz::mostKeyTrack) || ! isWithin (region.tune, -sfz::mostTune, sfz::mostTune))
            problems += where + "pitch out of range\n";

        if (! isWithin (region.volume, sfz::leastVolume, sfz::mostVolume) || ! isWithin (region.pan, -1.0, 1.0)
            || ! isWithin (region.velocityTrack, 0.0, 100.0))
            problems += where + "level out of range\n";

        if (! isWithin (region.start, std::int64_t (0), sfz::mostSample)
            || (region.end.has_value() && (*region.end <= region.start || *region.end > sfz::mostSample + 1)))
            problems += where + "start or end out of range\n";

        if ((region.loopStart.has_value() && ! isWithin (*region.loopStart, std::int64_t (0), sfz::mostSample))
            || (region.loopEnd.has_value() && ! isWithin (*region.loopEnd, std::int64_t (1), sfz::mostSample + 1)))
            problems += where + "loop out of range\n";

        const auto& envelope = region.envelope;

        for (const auto time : { envelope.delay, envelope.attack, envelope.hold, envelope.decay, envelope.release })
            if (! isWithin (time, 0.0, sfz::mostSeconds))
                problems += where + "envelope's time out of range\n";

        if (! isWithin (envelope.sustain, 0.0, 100.0) || ! isWithin (region.releaseDecay, 0.0, sfz::mostReleaseDecay))
            problems += where + "envelope's level out of range\n";

        if (! isWithin (region.sequenceLength, 1, sfz::mostSequence) || ! isWithin (region.sequencePosition, 1, region.sequenceLength))
            problems += where + "sequence out of range\n";

        if (! isWithin (region.loRandom, 0.0, 1.0) || ! isWithin (region.hiRandom, 0.0, 1.0) || region.loRandom >= region.hiRandom)
            problems += where + "random range out of range\n";

        constexpr std::int64_t leastGroup = -2147483648LL, mostGroup = 2147483647LL;

        if ((region.group.has_value() && ! isWithin (*region.group, leastGroup, mostGroup))
            || (region.offBy.has_value() && ! isWithin (*region.offBy, leastGroup, mostGroup)))
            problems += where + "group out of range\n";
    }

    for (std::size_t i = 0; i < named.size(); ++i)
        if (! named[i])
            problems += "path: " + instrument.samples[i] + " named by no region\n";

    const auto& leftOut = instrument.leftOut;

    for (const auto count : { leftOut.noSample, leftOut.generated, leftOut.pathRefused, leftOut.trigger, leftOut.emptyRange,
                              leftOut.keyswitch, leftOut.controller, leftOut.beyondLimits })
        if (count < 0)
            problems += "left out: a count below 0\n";

    checkList (instrument.unread, instrument.unreadOthers, limits, "unread", problems);
    checkList (instrument.readAtStart, instrument.readAtStartOthers, limits, "read at start", problems);
    return problems;
}

bool makeFifo ([[maybe_unused]] const juce::File& file)
{
#if JUCE_LINUX || JUCE_MAC || JUCE_BSD
    return mkfifo (file.getFullPathName().toRawUTF8(), 0600) == 0;
#else
    return false;
#endif
}

sfz::Includes includesOf (const SfzText& text)
{
    return [files = text.files] (const std::string& path) -> std::optional<std::string>
    {
        if (const auto found = files.find (path); found != files.end())
            return found->second;

        return std::nullopt;
    };
}

SfzText getPianoLikeSfz()
{
    SfzText piano;
    piano.main = R"(// A grand piano, written for Phazite's tests: five layers by velocity, each including one file of regions named
// through a variable, and the strings that ring while the pedal is down.
<control>
default_path=../Samples/
set_cc64=0
set_hdcc72=0.35
set_hdcc99=1
label_cc72=Release

#define $RELEASE 2

<global>
ampeg_attack=0.001
ampeg_release=0
ampeg_release_oncc72=$RELEASE
amp_veltrack=100
amp_veltrack_oncc99=-100
note_polyphony=8
sustain_cc=64

<curve>
curve_index=7
v000=0
v127=1

#define $DYN pp
<group> lovel=1 hivel=40 off_mode=normal off_time=0.2
#include "Regions/notes.sfzh"

#define $DYN p
<group> lovel=41 hivel=70 off_mode=normal off_time=0.2
#include "Regions/notes.sfzh"

#define $DYN mf
<group> lovel=71 hivel=95 off_mode=normal off_time=0.2 cutoff=8000
#include "Regions/notes.sfzh"

#define $DYN f
<group> lovel=96 hivel=115 off_mode=normal off_time=0.2
#include "Regions/notes.sfzh"

#define $DYN ff
<group> lovel=116 hivel=127 off_mode=normal off_time=0.2
#include "Regions/notes.sfzh"

// The strings ringing while the pedal is down, an octave below the keys.
#define $DYN res
<group> locc64=65 group_volume=-11 transpose=-12
#include "Regions/notes.sfzh"
)";

    piano.files["Regions/notes.sfzh"] = R"(<region> sample=$DYN/A0.wav key=21
<region> sample=$DYN/C1.wav lokey=22 hikey=26 pitch_keycenter=c1
<region> sample=$DYN/E1 soft.wav lokey=27 hikey=30 pitch_keycenter=28
)";

    return piano;
}

std::vector<SfzText> getSfzTestTexts()
{
    std::vector<SfzText> texts { getPianoLikeSfz() };

    texts.push_back ({ R"(/* A drum kit, written for Phazite's tests: keyswitches, round robins, random hats, a hat that
   cuts another, a release sound, and a sound the player would make itself. */
<control> default_path=Kit\
<global> sw_lokey=24 sw_hikey=26 sw_default=24
<group> sw_last=24 group=1
<region> sample=Kick 1.wav key=36 seq_length=2 seq_position=1
<region> sample=Kick 2.wav key=36 seq_length=2 seq_position=2
<group> sw_last=25
<region> sample=Brush Kick.wav key=36
<group> group=2 off_by=3
<region> sample=Hat Open.wav key=46 lorand=0 hirand=0.5
<region> sample=Hat Open 2.wav key=46 lorand=0.5 hirand=1
<group> group=3
<region> sample=Hat Closed.wav key=42 trigger=attack
<region> sample=Hat Closed Release.wav key=42 trigger=release rt_decay=6
<region> sample=*noise key=50
)",
                       {} });

    texts.push_back ({ "<region> sample=All.wav lokey=c#2 hikey=Eb3 lovel=0 hivel=100 pitch_keycenter=d2 pitch_keytrack=50 tune=-20 "
                       "transpose=2\r\n"
                       "volume=-6 pan=-50 amp_veltrack=30 offset=100 end=999 loopmode=loop_sustain loopstart=200 loopend=899\r\n"
                       "ampeg_delay=0.1 ampeg_attack=0.2 ampeg_hold=0.3 ampeg_decay=0.4 ampeg_sustain=50 ampeg_release=0.6\r\n"
                       "trigger=release_key rt_decay=3 seq_length=4 seq_position=2 lorand=0.25 hirand=0.5 group=3 off_by=4\r\n",
                       {} });

    texts.push_back ({ "<region> sample=Pi\xe9no.wav key=61\n", {} });
    return texts;
}
} // namespace phazite::test
