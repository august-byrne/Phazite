// SPDX-License-Identifier: AGPL-3.0-or-later
#include "model/devices/Sfz.h"

#include "model/base/Json.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <cwctype>
#include <filesystem>
#include <fstream>
#include <limits>
#include <memory>
#include <system_error>
#include <unordered_map>
#include <utility>

namespace phazite::sfz
{
namespace
{
    // The longest name a #define may give, without its '$': the names are kept in a tree of their characters, which this
    // bounds with the most variables.
    constexpr std::size_t mostVariableNameBytes = 128;

    // The controllers a region's opcodes may name: a MIDI controller's number. The numbers past it are ARIA's own sources
    // (velocity, the pitch wheel, aftertouch, random numbers...), which nothing has a starting value of.
    constexpr int mostController = 127;

    constexpr std::int64_t mostGroup = std::numeric_limits<std::int32_t>::max();
    constexpr std::int64_t leastGroup = std::numeric_limits<std::int32_t>::min();

    // The steps of a binary search over a list of at most Limits::mostControllerEntries, counted as one search's work.
    constexpr std::uint64_t searchSteps = 8;

    bool isSpace (char c) noexcept
    {
        return c == ' ' || c == '\t' || c == '\r' || c == '\f' || c == '\v';
    }

    bool isAsciiAlnum (char c) noexcept
    {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9');
    }

    bool isDigit (char c) noexcept
    {
        return c >= '0' && c <= '9';
    }

    // A character of a variable's name.
    bool isVariableChar (char c) noexcept
    {
        return isAsciiAlnum (c) || c == '_';
    }

    // A character of an opcode's name as the text writes it: with the variables that may make part of it.
    bool isNameChar (char c) noexcept
    {
        return isVariableChar (c) || c == '$';
    }

    char toLower (char c) noexcept
    {
        return c >= 'A' && c <= 'Z' ? (char) (c - 'A' + 'a') : c;
    }

    std::string toLower (std::string_view text)
    {
        std::string lower (text);

        for (auto& c : lower)
            c = toLower (c);

        return lower;
    }

    bool startsWith (std::string_view text, std::string_view start) noexcept
    {
        return text.substr (0, start.size()) == start;
    }

    bool endsWith (std::string_view text, std::string_view end) noexcept
    {
        return text.size() >= end.size() && text.substr (text.size() - end.size()) == end;
    }

    std::string_view trim (std::string_view text) noexcept
    {
        while (! text.empty() && (isSpace (text.front()) || text.front() == '\n'))
            text.remove_prefix (1);

        while (! text.empty() && (isSpace (text.back()) || text.back() == '\n'))
            text.remove_suffix (1);

        return text;
    }

    //==============================================================================
    // The text: UTF-8 (a byte-order mark dropped), or Windows-1252 where it isn't; none for one with a NUL byte.

    // The character that starts at `i`, and its bytes; false where no valid UTF-8 character starts there.
    bool readCharacter (std::string_view bytes, std::size_t i, std::uint32_t& point, std::size_t& length) noexcept
    {
        const auto first = (std::uint32_t) (unsigned char) bytes[i];

        if (first < 0x80)
        {
            point = first;
            length = 1;
            return true;
        }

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
        else
        {
            return false;
        }

        if (bytes.size() - i <= extra)
            return false;

        for (std::size_t k = 1; k <= extra; ++k)
        {
            const auto next = (std::uint32_t) (unsigned char) bytes[i + k];

            if ((next & 0xc0u) != 0x80u)
                return false;

            point = (point << 6) | (next & 0x3fu);
        }

        if ((extra == 2 && (point < 0x800 || (point >= 0xd800 && point <= 0xdfff)))
            || (extra == 3 && (point < 0x10000 || point > 0x10ffff)))
            return false;

        length = extra + 1;
        return true;
    }

    bool isValidUtf8 (std::string_view bytes) noexcept
    {
        std::size_t i = 0;

        while (i < bytes.size())
        {
            std::uint32_t point = 0;
            std::size_t length = 0;

            if (! readCharacter (bytes, i, point, length))
                return false;

            i += length;
        }

        return true;
    }

    void appendCharacter (std::string& text, std::uint32_t point)
    {
        if (point < 0x80)
        {
            text.push_back ((char) point);
        }
        else if (point < 0x800)
        {
            text.push_back ((char) (0xc0u | (point >> 6)));
            text.push_back ((char) (0x80u | (point & 0x3fu)));
        }
        else
        {
            text.push_back ((char) (0xe0u | (point >> 12)));
            text.push_back ((char) (0x80u | ((point >> 6) & 0x3fu)));
            text.push_back ((char) (0x80u | (point & 0x3fu)));
        }
    }

    // Windows-1252's characters for the bytes 0x80 to 0x9F; its five undefined bytes as Latin-1 has them, C1 controls.
    constexpr std::array<std::uint16_t, 32> windows1252 { 0x20ac, 0x0081, 0x201a, 0x0192, 0x201e, 0x2026, 0x2020, 0x2021,
                                                          0x02c6, 0x2030, 0x0160, 0x2039, 0x0152, 0x008d, 0x017d, 0x008f,
                                                          0x0090, 0x2018, 0x2019, 0x201c, 0x201d, 0x2022, 0x2013, 0x2014,
                                                          0x02dc, 0x2122, 0x0161, 0x203a, 0x0153, 0x009d, 0x017e, 0x0178 };

    std::optional<std::string> decodeText (std::string_view bytes)
    {
        if (startsWith (bytes, "\xef\xbb\xbf"))
            bytes.remove_prefix (3);

        if (bytes.find ('\0') != std::string_view::npos)
            return std::nullopt;

        if (isValidUtf8 (bytes))
            return std::string (bytes);

        std::string text;
        text.reserve (bytes.size()
                      + 2 * (std::size_t) std::count_if (bytes.begin(), bytes.end(), [] (char c) { return (unsigned char) c >= 0x80; }));

        for (const auto c : bytes)
        {
            const auto byte = (std::uint32_t) (unsigned char) c;

            if (byte >= 0x80 && byte <= 0x9f)
                appendCharacter (text, windows1252[byte - 0x80]);
            else
                appendCharacter (text, byte);
        }

        return text;
    }

    // Characters the window mustn't show as they are: controls, and the bidirectional and invisible ones (makeShowable()'s
    // list, in Sfz.h).
    bool isHiddenCharacter (std::uint32_t point) noexcept
    {
        return point < 0x20 || (point >= 0x7f && point <= 0x9f) || point == 0xad || point == 0x34f || point == 0x61c || point == 0x180e
               || (point >= 0x200b && point <= 0x200f) || point == 0x2028 || point == 0x2029 || (point >= 0x202a && point <= 0x202e)
               || (point >= 0x2060 && point <= 0x2069) || (point >= 0xfe00 && point <= 0xfe0f) || point == 0xfeff
               || (point >= 0xfff9 && point <= 0xfffb) || (point >= 0xe0000 && point <= 0xe007f) || (point >= 0xe0100 && point <= 0xe01ef);
    }

    //==============================================================================
    // Numbers and words.

    // A value that is a number and nothing else, as SFZ writes one: a sign, digits with a point among them, an exponent.
    bool isNumberText (std::string_view text) noexcept
    {
        std::size_t i = 0;

        if (i < text.size() && (text[i] == '-' || text[i] == '+'))
            ++i;

        auto digits = false;

        while (i < text.size() && isDigit (text[i]))
        {
            ++i;
            digits = true;
        }

        if (i < text.size() && text[i] == '.')
        {
            ++i;

            while (i < text.size() && isDigit (text[i]))
            {
                ++i;
                digits = true;
            }
        }

        if (! digits)
            return false;

        if (i < text.size() && (text[i] == 'e' || text[i] == 'E'))
        {
            ++i;

            if (i < text.size() && (text[i] == '-' || text[i] == '+'))
                ++i;

            if (i == text.size() || ! isDigit (text[i]))
                return false;

            while (i < text.size() && isDigit (text[i]))
                ++i;
        }

        return i == text.size();
    }

    // Phazite's own reader of numbers (Json.h), which never overflows as JUCE's does on a long exponent.
    std::optional<double> readNumber (std::string_view text)
    {
        if (! isNumberText (text))
            return std::nullopt;

        return readFiniteDouble (juce::String::fromUTF8 (text.data(), (int) text.size()));
    }

    std::optional<double> readWithin (std::string_view text, double least, double most)
    {
        if (const auto value = readNumber (text))
            return std::clamp (*value, least, most);

        return std::nullopt;
    }

    std::optional<std::int64_t> readWhole (std::string_view text, std::int64_t least, std::int64_t most)
    {
        if (const auto value = readWithin (text, (double) least, (double) most))
            return std::clamp ((std::int64_t) std::llround (*value), least, most);

        return std::nullopt;
    }

    // A key, kept within a range wide enough for every offset to land past the keys' ends where it should.
    std::optional<int> readKeyWithin (std::string_view text)
    {
        if (const auto key = readKey (text))
            return std::clamp (*key, -1000, 1000);

        return std::nullopt;
    }

    int clampKey (int key) noexcept
    {
        return std::clamp (key, 0, 127);
    }

    //==============================================================================
    // Paths.

    // A name Windows keeps for a device, with or without an extension (the name before the first dot, its spaces at the end
    // dropped), in any case.
    bool isDeviceName (std::string_view name)
    {
        name = name.substr (0, name.find ('.'));

        while (! name.empty() && name.back() == ' ')
            name.remove_suffix (1);

        const auto lower = toLower (name);

        if (lower == "con" || lower == "prn" || lower == "aux" || lower == "nul" || lower == "conin$" || lower == "conout$")
            return true;

        if (lower.size() < 4 || (! startsWith (lower, "com") && ! startsWith (lower, "lpt")))
            return false;

        const auto number = std::string_view (lower).substr (3);
        return (number.size() == 1 && isDigit (number[0])) || number == "\xc2\xb9" || number == "\xc2\xb2" || number == "\xc2\xb3";
    }

    // A sample's path that is absolute before default_path goes before it.
    bool isAbsoluteLike (std::string_view path) noexcept
    {
        return ! path.empty()
               && (path.front() == '/' || path.front() == '\\' || path.front() == '~' || path.find (':') != std::string_view::npos);
    }

    std::string joinPath (std::string_view folder, std::string_view path)
    {
        if (folder.empty())
            return std::string (path);

        std::string joined (folder);

        if (folder.back() != '/' && folder.back() != '\\')
            joined.push_back ('/');

        joined += path;
        return joined;
    }

    std::string getFolderOf (const std::string& path)
    {
        const auto slash = path.find_last_of ('/');
        return slash == std::string::npos ? std::string() : path.substr (0, slash);
    }

    //==============================================================================
    // The variables of #define, each name in a tree of its characters, so that the longest name a text's "$" starts is found
    // in one walk over the characters that follow it, never a walk over every name.
    class Variables
    {
    public:
        Variables (int mostNames, std::uint64_t& workCounted)
            : most (mostNames),
              work (workCounted)
        {
            nodes.push_back (-1);
        }

        // Sets a variable, or none past the most names (a name already given may always be given again).
        bool define (std::string_view name, std::string value)
        {
            work += name.size() + value.size();
            std::int32_t node = 0;
            auto made = false;

            for (const auto c : name)
            {
                const auto key = makeKey (node, c);

                if (const auto found = edges.find (key); found != edges.end())
                {
                    node = found->second;
                    continue;
                }

                if (! made && (int) values.size() >= most)
                    return false;

                made = true;
                nodes.push_back (-1);
                const auto next = (std::int32_t) nodes.size() - 1;
                edges.emplace (key, next);
                node = next;
            }

            if (nodes[(std::size_t) node] >= 0)
            {
                values[(std::size_t) nodes[(std::size_t) node]] = std::move (value);
                return true;
            }

            if ((int) values.size() >= most)
                return false;

            nodes[(std::size_t) node] = (std::int32_t) values.size();
            values.push_back (std::move (value));
            return true;
        }

        // The text with each "$name" that names a variable (the longest such name) put in as its value, once: what a value
        // brings isn't read for names again. False where it would be longer than `mostBytes`, with `into` as far as it got.
        bool expand (std::string_view text, std::string& into, std::size_t mostBytes) const
        {
            into.clear();
            std::size_t i = 0;

            while (i < text.size())
            {
                if (text[i] == '$' && ! values.empty())
                {
                    std::int32_t node = 0;
                    std::size_t at = i + 1, matchEnd = 0;
                    std::int32_t match = -1;

                    while (at < text.size() && isVariableChar (text[at]))
                    {
                        const auto found = edges.find (makeKey (node, text[at]));

                        if (found == edges.end())
                            break;

                        node = found->second;
                        ++at;

                        if (nodes[(std::size_t) node] >= 0)
                        {
                            match = nodes[(std::size_t) node];
                            matchEnd = at;
                        }
                    }

                    work += at - i;

                    if (match >= 0)
                    {
                        const auto& value = values[(std::size_t) match];
                        const auto room = mostBytes + 1 - std::min (mostBytes + 1, into.size());
                        into.append (value, 0, std::min (room, value.size()));
                        work += std::min (room, value.size());
                        i = matchEnd;

                        if (into.size() > mostBytes)
                            return false;

                        continue;
                    }
                }

                into.push_back (text[i]);
                ++work;
                ++i;

                if (into.size() > mostBytes)
                    return false;
            }

            return true;
        }

    private:
        static std::uint64_t makeKey (std::int32_t node, char c) noexcept
        {
            return ((std::uint64_t) (std::uint32_t) node << 8) | (std::uint64_t) (unsigned char) c;
        }

        int most;
        std::uint64_t& work;
        std::vector<std::int32_t> nodes; // each node's variable, or -1
        std::unordered_map<std::uint64_t, std::int32_t> edges;
        std::vector<std::string> values;
    };

    //==============================================================================
    // Names counted, sorted, within the limits; a name that isn't one to show (mostListedNameBytes) is one of the others.
    class NameCounts
    {
    public:
        NameCounts (int mostNamesGiven, std::size_t mostBytesGiven, std::uint64_t& workCounted)
            : mostNames (mostNamesGiven),
              mostBytes (mostBytesGiven),
              work (workCounted)
        {
        }

        void add (std::string_view name)
        {
            work += name.size();

            if (! isListable (name))
            {
                ++others;
                return;
            }

            work += 3 * name.size(); // made a key, hashed, compared
            key.assign (name);

            if (const auto found = counts.find (key); found != counts.end())
            {
                ++found->second;
            }
            else if ((int) counts.size() < mostNames && bytes + name.size() <= mostBytes)
            {
                counts.emplace (key, 1);
                bytes += name.size();
            }
            else
            {
                ++others;
            }
        }

        void addOther() noexcept { ++others; }

        // One count of a name given back, where it is listed.
        void takeBack (std::string_view name)
        {
            work += 3 * name.size();
            key.assign (name);

            if (const auto found = counts.find (key); found != counts.end() && --found->second == 0)
            {
                bytes -= found->first.size();
                counts.erase (found);
            }
        }

        // The names sorted, at the cost of a sort over at most Limits::mostNames: about 13 comparisons of each name's bytes.
        std::vector<Counted> take()
        {
            std::vector<Counted> list;
            list.reserve (counts.size());

            for (const auto& [name, count] : counts)
            {
                work += 14 * name.size();
                list.push_back ({ name, count });
            }

            std::sort (list.begin(), list.end(), [] (const Counted& a, const Counted& b) { return a.name < b.name; });
            return list;
        }

        int others = 0;

    private:
        static bool isListable (std::string_view name) noexcept
        {
            if (name.size() >= 2 && name.front() == '<' && name.back() == '>')
                name = name.substr (1, name.size() - 2);
            else if (! name.empty() && name.front() == '#')
                name.remove_prefix (1);

            if (name.empty() || name.size() > mostListedNameBytes)
                return false;

            return std::all_of (name.begin(), name.end(), [] (char c) { return (c >= 'a' && c <= 'z') || isDigit (c) || c == '_'; });
        }

        int mostNames;
        std::size_t mostBytes;
        std::uint64_t& work;
        std::size_t bytes = 0;
        std::string key;
        std::unordered_map<std::string, int> counts;
    };

    //==============================================================================
    // The opcodes Phazite reads.

    enum class Op
    {
        sample,
        lokey,
        hikey,
        key,
        lovel,
        hivel,
        pitchKeycenter,
        pitchKeytrack,
        tune,
        transpose,
        volume,
        globalVolume,
        masterVolume,
        groupVolume,
        pan,
        ampVeltrack,
        offset,
        end,
        loopMode,
        loopStart,
        loopEnd,
        ampegDelay,
        ampegAttack,
        ampegHold,
        ampegDecay,
        ampegSustain,
        ampegRelease,
        trigger,
        rtDecay,
        seqLength,
        seqPosition,
        lorand,
        hirand,
        group,
        offBy,
        switchLast,
        switchKey,  // sw_down, sw_up, sw_previous
        switchRead, // sw_lokey, sw_hikey: read, and nothing to do
        switchDefault
    };

    const std::unordered_map<std::string_view, Op>& getOps()
    {
        static const std::unordered_map<std::string_view, Op> ops {
            // not user text: the SFZ format's opcodes
            { "sample", Op::sample },
            { "lokey", Op::lokey },
            { "hikey", Op::hikey },
            { "key", Op::key },
            { "lovel", Op::lovel },
            { "hivel", Op::hivel },
            { "pitch_keycenter", Op::pitchKeycenter },
            { "pitch_keytrack", Op::pitchKeytrack },
            { "tune", Op::tune },
            { "transpose", Op::transpose },
            { "volume", Op::volume },
            { "global_volume", Op::globalVolume },
            { "master_volume", Op::masterVolume },
            { "group_volume", Op::groupVolume },
            { "pan", Op::pan },
            { "amp_veltrack", Op::ampVeltrack },
            { "offset", Op::offset },
            { "end", Op::end },
            { "loop_mode", Op::loopMode },
            { "loopmode", Op::loopMode },
            { "loop_start", Op::loopStart },
            { "loopstart", Op::loopStart },
            { "loop_end", Op::loopEnd },
            { "loopend", Op::loopEnd },
            { "ampeg_delay", Op::ampegDelay },
            { "ampeg_attack", Op::ampegAttack },
            { "ampeg_hold", Op::ampegHold },
            { "ampeg_decay", Op::ampegDecay },
            { "ampeg_sustain", Op::ampegSustain },
            { "ampeg_release", Op::ampegRelease },
            { "trigger", Op::trigger },
            { "rt_decay", Op::rtDecay },
            { "seq_length", Op::seqLength },
            { "seq_position", Op::seqPosition },
            { "lorand", Op::lorand },
            { "hirand", Op::hirand },
            { "group", Op::group },
            { "off_by", Op::offBy },
            { "sw_last", Op::switchLast },
            { "sw_down", Op::switchKey },
            { "sw_up", Op::switchKey },
            { "sw_previous", Op::switchKey },
            { "sw_lokey", Op::switchRead },
            { "sw_hikey", Op::switchRead },
            { "sw_default", Op::switchDefault },
        };

        return ops;
    }

    // The fields a controller's amount may move (`<opcode>_onccN`, `<opcode>_ccN`, and SFZ 1's `ampeg_<stage>ccN`), each
    // with the curve that shapes it (`<opcode>_curveccN`).
    enum class CcField
    {
        volume,
        pan,
        tune,
        velocityTrack,
        offset,
        delay,
        attack,
        hold,
        decay,
        sustain,
        release
    };

    constexpr std::size_t ccFieldCount = 11;

    struct CcName
    {
        std::string_view name;
        CcField field;
        bool ampeg; // has SFZ 1's form, `ampeg_<stage>ccN`
    };

    constexpr CcName ccNames[] {
        { "volume", CcField::volume, false },
        { "gain", CcField::volume, false },
        { "pan", CcField::pan, false },
        { "tune", CcField::tune, false },
        { "pitch", CcField::tune, false },
        { "amp_veltrack", CcField::velocityTrack, false },
        { "offset", CcField::offset, false },
        { "ampeg_delay", CcField::delay, true },
        { "ampeg_attack", CcField::attack, true },
        { "ampeg_hold", CcField::hold, true },
        { "ampeg_decay", CcField::decay, true },
        { "ampeg_sustain", CcField::sustain, true },
        { "ampeg_release", CcField::release, true },
    };

    // How an amount's name is written after its field's: `_onccN`, `_ccN`, or SFZ 1's `ccN`.
    constexpr std::string_view ccForms[] { "_oncc", "_cc", "cc" };

    std::optional<std::size_t> findCcName (std::string_view base, bool sfz1Form)
    {
        for (std::size_t i = 0; i < std::size (ccNames); ++i)
            if (ccNames[i].name == base && (ccNames[i].ampeg || ! sfz1Form))
                return i;

        return std::nullopt;
    }

    enum class TriggerRead
    {
        attack,
        release,
        notPlayed // first, legato
    };

    // An amount on one field from one controller, and its curve, as a level's opcodes set them.
    struct CcEntry
    {
        int key = 0; // the field × 256 + the controller
        double amount = 0.0;
        int curve = 0; // 0: linear, 1: bipolar; any other isn't drawn, and the amount isn't applied
        bool hasAmount = false;
        bool amountOwn = false;          // its amount set by the level whose list this is, and counted read at start there
        std::uint8_t name = 0, form = 0; // the amount's name as written: its ccNames index, and its ccForms index
    };

    // A level's amounts, sorted by key, with their sums for each field at the starting values of a version.
    struct CcEntries
    {
        std::vector<CcEntry> list;
        std::uint64_t version = 0; // that of the starting values `sums` were worked out at; 0 for none
        std::array<double, ccFieldCount> sums {};
    };

    // A controller's range a region plays within, each end from 0 to 1 (a 7-bit value over 127).
    struct Condition
    {
        int controller = 0;
        double low = 0.0, high = 1.0;
    };

    // A level's ranges, sorted by controller, with whether they hold at the starting values of a version.
    struct ConditionEntries
    {
        std::vector<Condition> list;
        std::uint64_t version = 0;
        bool holds = true;
        Pedal pedal = Pedal::either;
    };

    // What the opcodes of one level have set, which the levels under it start from: what may be large (the sound file's
    // path, the lists) is shared between the levels until one of them changes it, so that a region begun copies a fixed
    // size whatever its levels hold.
    struct Values
    {
        std::shared_ptr<const std::string> sample;
        int loKey = 0, hiKey = 127;
        int loVelocity = 1, hiVelocity = 127;
        int root = 60;
        bool rootFromFile = false;
        double keyTrack = 100.0;
        double tune = 0.0, transpose = 0.0;
        double volume = 0.0, globalVolume = 0.0, masterVolume = 0.0, groupVolume = 0.0;
        double pan = 0.0;
        double velocityTrack = 100.0;
        std::int64_t start = 0;
        std::optional<std::int64_t> end;
        std::optional<LoopMode> loopMode;
        std::optional<std::int64_t> loopStart, loopEnd;
        Envelope envelope;
        TriggerRead trigger = TriggerRead::attack;
        bool controllerTriggered = false;
        double releaseDecay = 0.0;
        int sequenceLength = 1, sequencePosition = 1;
        double loRandom = 0.0, hiRandom = 1.0;
        std::optional<std::int64_t> group, offBy;
        std::optional<int> switchKey;
        std::shared_ptr<CcEntries> amounts;
        std::shared_ptr<ConditionEntries> conditions;
    };

    // A name's stem and the number at its end ("ampeg_release_oncc72": "ampeg_release_oncc", 72); none for a name without one.
    std::pair<std::string_view, std::optional<int>> splitNumber (std::string_view name)
    {
        auto digits = name.size();

        while (digits > 0 && isDigit (name[digits - 1]))
            --digits;

        if (digits == name.size() || digits == 0)
            return { name, std::nullopt };

        const auto number = name.substr (digits);

        // Past any controller's number: one more than the most is as good as any.
        if (number.size() > 6)
            return { name.substr (0, digits), 1000000 };

        auto value = 0;

        for (const auto c : number)
            value = value * 10 + (c - '0');

        return { name.substr (0, digits), value };
    }

    // What a sound file's path came to, under one default_path: refused, or its path, and its index among the
    // instrument's sound files once a region made takes it.
    struct PathVerdict
    {
        bool refused = false;
        std::string path;
        int index = -1;      // -1 until a region takes it
        bool beyond = false; // past the most sound files
    };

    //==============================================================================
    class Reader
    {
    public:
        Reader (const Includes& includesGiven, const Limits& limitsGiven)
            : includes (includesGiven),
              limits (limitsGiven),
              variables (limitsGiven.mostVariables, work),
              unreadNames (limitsGiven.mostNames, limitsGiven.mostNameBytes, work),
              startNames (limitsGiven.mostNames, limitsGiven.mostNameBytes, work)
        {
            startValues.fill (0.0);
            startValues[7] = 100.0 / 127.0;
            startValues[10] = 0.5; // the middle exactly, where a bipolar curve gives none
            startValues[11] = 1.0;
        }

        Instrument run (std::string_view bytes)
        {
            bytesRead = bytes.size();

            if (bytes.size() > limits.mostMainBytes)
                return fail (Problem::tooLarge);

            work += bytes.size();
            auto text = decodeText (bytes);

            if (! text.has_value())
                return fail (Problem::notText);

            // What Windows-1252 grows to (up to three bytes a byte) is read as it is, and counted so.
            if (text->size() > bytes.size() && ! countBytes (text->size() - bytes.size()))
                return fail (Problem::tooLarge);

            work += text->size();
            frames.push_back ({ std::make_shared<const std::string> (std::move (*text)), 0, 1, {}, {}, nullptr });
            readFrames();

            if (problem == Problem::none && level == Level::region)
                endRegion();

            if (problem != Problem::none)
                return fail (problem);

            instrument.unread = unreadNames.take();
            instrument.unreadOthers = unreadNames.others;
            instrument.readAtStart = startNames.take();
            instrument.readAtStartOthers = startNames.others;
            instrument.bytesRead = bytesRead;
            instrument.work = work;
            return std::move (instrument);
        }

    private:
        enum class Level
        {
            none,
            control,
            global,
            master,
            group,
            region,
            skipped
        };

        struct Fetched
        {
            bool found = false, isText = false;
            std::size_t bytes = 0;
            std::shared_ptr<const std::string> text;
        };

        struct Frame
        {
            std::shared_ptr<const std::string> text;
            std::size_t at = 0;
            int line = 1;
            std::string path, folder; // relative to the main file's folder; empty for the main file
            const Fetched* source = nullptr;
        };

        Instrument fail (Problem why)
        {
            Instrument failed;
            failed.problem = why;
            failed.problemLine = problemLine;
            failed.problemFile = problemFile;
            failed.problemInclude = problemInclude;
            failed.bytesRead = bytesRead;
            failed.work = work;
            return failed;
        }

        void setProblem (Problem why, int line, const std::string& file, std::string_view include = {})
        {
            problem = why;
            problemLine = line;
            problemFile = makeShowable (file);
            problemInclude = makeShowable (include);
        }

        // Counts bytes the read adds to what it was given (a variable's value put in, a path joined to another) against
        // Limits::mostBytes; false, the read stopping, past it.
        bool countBytes (std::size_t added)
        {
            bytesRead += added;

            if (bytesRead <= limits.mostBytes)
                return true;

            if (problem == Problem::none)
            {
                if (frames.empty())
                    setProblem (Problem::tooLarge, 0, {});
                else
                    setProblem (Problem::tooLarge, frames.back().line, frames.back().path);
            }

            return false;
        }

        //==============================================================================
        void readFrames()
        {
            while (! frames.empty() && problem == Problem::none)
            {
                const auto index = frames.size() - 1;
                auto& frame = frames.back();
                const auto& text = *frame.text;

                if (frame.at >= text.size())
                {
                    frames.pop_back();
                    continue;
                }

                const auto before = frame.at;
                const auto c = text[frame.at];
                const auto next = frame.at + 1 < text.size() ? text[frame.at + 1] : '\0';

                if (c == '\n')
                {
                    ++frame.line;
                    ++frame.at;
                }
                else if (c == '\r')
                {
                    if (next != '\n')
                        ++frame.line; // a line ended by a CR alone

                    ++frame.at;
                }
                else if (isSpace (c))
                {
                    ++frame.at;
                }
                else if (c == '/' && next == '/')
                {
                    skipToLineEnd (frame);
                }
                else if (c == '/' && next == '*')
                {
                    skipBlockComment (frame);
                }
                else if (c == '<')
                {
                    readHeader (frame);
                }
                else if (c == '#')
                {
                    readDirective (frame); // may add a frame: `frame` is not used after it
                }
                else if (isNameChar (c))
                {
                    readOpcode (frame);
                }
                else
                {
                    ++frame.at; // what is nothing of SFZ's
                }

                work += std::max<std::size_t> (1, frames[index].at - before);
            }
        }

        static void skipToLineEnd (Frame& frame)
        {
            const auto& text = *frame.text;

            while (frame.at < text.size() && text[frame.at] != '\n' && text[frame.at] != '\r')
                ++frame.at;
        }

        static void skipBlockComment (Frame& frame)
        {
            const auto& text = *frame.text;
            frame.at += 2;

            while (frame.at < text.size())
            {
                const auto c = text[frame.at];

                if (c == '*' && frame.at + 1 < text.size() && text[frame.at + 1] == '/')
                {
                    frame.at += 2;
                    return;
                }

                if (c == '\n' || (c == '\r' && (frame.at + 1 == text.size() || text[frame.at + 1] != '\n')))
                    ++frame.line;

                ++frame.at;
            }
        }

        void readHeader (Frame& frame)
        {
            const auto& text = *frame.text;
            auto at = frame.at + 1;

            while (at < text.size() && isVariableChar (text[at]))
                ++at;

            if (at >= text.size() || text[at] != '>')
            {
                ++frame.at; // a '<' that begins no header
                return;
            }

            const auto name = toLower (std::string_view (text).substr (frame.at + 1, at - frame.at - 1));
            work += name.size();
            frame.at = at + 1;
            beginHeader (name);
        }

        void beginHeader (const std::string& name)
        {
            // The level that ends hands what it set to the levels under it, which start from it until it begins again.
            switch (level)
            {
                case Level::region:
                    endRegion();
                    break;
                case Level::global:
                    masterValues = globalValues;
                    groupValues = globalValues;
                    work += 2;
                    break;
                case Level::master:
                    groupValues = masterValues;
                    ++work;
                    break;
                case Level::none:
                case Level::control:
                case Level::group:
                case Level::skipped:
                    break;
            }

            if (name == "region")
            {
                level = Level::region;

                // Past the most regions, a region is counted and read no further, at a fixed cost.
                regionBeyond = (int) instrument.regions.size() >= limits.mostRegions;

                if (! regionBeyond)
                {
                    regionValues = groupValues;
                    ++work;
                }
            }
            else if (name == "group")
            {
                groupValues = masterValues;
                ++work;
                level = Level::group;
            }
            else if (name == "master")
            {
                masterValues = globalValues;
                groupValues = masterValues;
                work += 2;
                level = Level::master;
            }
            else if (name == "global")
            {
                globalValues = {};
                masterValues = globalValues;
                groupValues = globalValues;
                work += 3;
                level = Level::global;
            }
            else if (name == "control")
            {
                // As sfizz: a <control> begun again forgets default_path; the starting values and the offsets hold.
                if (! defaultPath.empty())
                    setDefaultPath ({});

                level = Level::control;
            }
            else
            {
                work += name.size();
                unreadNames.add ("<" + name + ">");
                level = Level::skipped;
            }
        }

        void setDefaultPath (std::string_view path)
        {
            work += path.size() + verdicts.size();
            defaultPath.assign (path);
            verdicts.clear();
            ++defaultVersion;
        }

        //==============================================================================
        void readDirective (Frame& frame)
        {
            const auto& text = *frame.text;
            auto at = frame.at + 1;

            while (at < text.size() && isAsciiAlnum (text[at]))
                ++at;

            const auto word = toLower (std::string_view (text).substr (frame.at + 1, at - frame.at - 1));
            frame.at = at;

            if (word == "define")
                readDefine (frame);
            else if (word == "include")
                readInclude (frame);
            else
            {
                // A directive Phazite doesn't know (#pragma, #if...): counted, and the rest of its line skipped, as sfizz does.
                unreadNames.add ("#" + word);
                skipToLineEnd (frame);
            }
        }

        // The rest of the line, to a comment.
        static std::string_view takeRestOfLine (Frame& frame)
        {
            const auto& text = *frame.text;
            const auto start = frame.at;

            while (frame.at < text.size() && text[frame.at] != '\n' && text[frame.at] != '\r'
                   && ! (text[frame.at] == '/' && frame.at + 1 < text.size() && (text[frame.at + 1] == '/' || text[frame.at + 1] == '*')))
                ++frame.at;

            return std::string_view (text).substr (start, frame.at - start);
        }

        void readDefine (Frame& frame)
        {
            auto line = trim (takeRestOfLine (frame));

            if (line.empty() || line.front() != '$')
            {
                unreadNames.add ("#define"); // not user text: the SFZ format's own word
                return;
            }

            std::size_t nameEnd = 1;

            while (nameEnd < line.size() && isVariableChar (line[nameEnd]))
                ++nameEnd;

            const auto name = line.substr (1, nameEnd - 1);

            if (name.empty() || name.size() > mostVariableNameBytes || ! expand (trim (line.substr (nameEnd))))
            {
                unreadNames.add ("#define"); // not user text: the SFZ format's own word
                return;
            }

            if (! variables.define (name, expanded))
                unreadNames.add ("#define"); // not user text: the SFZ format's own word
        }

        void readInclude (Frame& frame)
        {
            const auto& text = *frame.text;
            const auto line = frame.line;
            const auto from = frame.path;
            const auto fromFolder = frame.folder;

            while (frame.at < text.size() && (text[frame.at] == ' ' || text[frame.at] == '\t'))
                ++frame.at;

            if (frame.at >= text.size() || text[frame.at] != '"')
                return setProblem (Problem::includeRefused, line, from);

            const auto start = frame.at + 1;
            auto end = start;

            while (end < text.size() && text[end] != '"' && text[end] != '\n' && text[end] != '\r')
                ++end;

            if (end >= text.size() || text[end] != '"')
                return setProblem (Problem::includeRefused, line, from);

            frame.at = end + 1;

            if (! expand (std::string_view (text).substr (start, end - start)))
                return problem == Problem::none ? setProblem (Problem::includeRefused, line, from) : void();

            const auto include = expanded;

            if ((int) frames.size() > limits.mostIncludeDepth)
                return setProblem (Problem::includesTooDeep, line, from, include);

            // Relative to the main file's folder, then to the including file's: the joined path is counted as bytes read.
            std::vector<std::string> tries;
            work += 2 * include.size();

            if (auto path = normalisePath (include))
                tries.push_back (std::move (*path));

            if (! fromFolder.empty())
            {
                if (! countBytes (fromFolder.size()))
                    return;

                const auto joined = joinPath (fromFolder, include);
                work += 2 * joined.size();

                if (auto path = normalisePath (joined))
                    if (tries.empty() || tries.front() != *path)
                        tries.push_back (std::move (*path));
            }

            if (tries.empty())
                return setProblem (Problem::includeRefused, line, from, include);

            for (const auto& path : tries)
            {
                const auto& got = fetch (path);

                if (! got.found)
                    continue;

                work += frames.size();

                for (const auto& open : frames)
                    if (open.source == &got)
                        return setProblem (Problem::includeLoop, line, from, include);

                bytesRead += got.bytes;

                if (bytesRead > limits.mostBytes)
                    return setProblem (Problem::tooLarge, line, from, include);

                if (! got.isText)
                    return setProblem (Problem::notText, line, from, include);

                work += path.size();
                frames.push_back ({ got.text, 0, 1, path, getFolderOf (path), &got }); // `frame` is no more after this
                return;
            }

            setProblem (Problem::fileMissing, line, from, include);
        }

        const Fetched& fetch (const std::string& path)
        {
            work += path.size();

            if (const auto found = fetched.find (path); found != fetched.end())
                return found->second;

            Fetched got;

            if (includes)
            {
                if (auto bytes = includes (path))
                {
                    got.found = true;
                    got.bytes = bytes->size();
                    work += 2 * bytes->size();

                    if (auto text = decodeText (*bytes))
                    {
                        got.bytes = std::max (got.bytes, text->size()); // what Windows-1252 grows to, read as it is
                        got.isText = true;
                        got.text = std::make_shared<const std::string> (std::move (*text));
                    }
                }
            }

            return fetched.emplace (path, std::move (got)).first->second;
        }

        // `expanded` made the text with its variables put in, what they add counted as bytes read; false where it would be
        // longer than a value may be, or past the bytes the read may take (then with the problem set).
        bool expand (std::string_view text)
        {
            work += text.size();

            if (text.find ('$') == std::string_view::npos)
            {
                if (text.size() > limits.mostValueBytes)
                    return false;

                expanded.assign (text);
                work += text.size();
                return true;
            }

            const auto whole = variables.expand (text, expanded, limits.mostValueBytes);

            if (expanded.size() > text.size() && ! countBytes (expanded.size() - text.size()))
                return false;

            return whole;
        }

        //==============================================================================
        void readOpcode (Frame& frame)
        {
            const auto& text = *frame.text;
            const auto nameStart = frame.at;
            auto at = nameStart;

            while (at < text.size() && isNameChar (text[at]))
                ++at;

            const auto writtenName = std::string_view (text).substr (nameStart, at - nameStart);

            if (at >= text.size() || text[at] != '=')
            {
                // A word without its '=' right after it (`lokey =60`): counted, and the rest of its line skipped, as sfizz
                // does.
                work += writtenName.size();
                unreadNames.add (toLower (writtenName));
                frame.at = at;
                skipToLineEnd (frame);
                return;
            }

            // The value: to the line's end, a header's '<', a comment, or the white space before the next name= (which may
            // follow the '=' at once: an empty value).
            at = at + 1;
            auto valueStart = std::string::npos;
            auto valueEnd = at;

            while (at < text.size())
            {
                const auto c = text[at];

                if (c == '\n' || c == '\r' || c == '<')
                    break;

                if (c == '/' && at + 1 < text.size() && (text[at + 1] == '/' || text[at + 1] == '*'))
                    break;

                if (c == ' ' || c == '\t')
                {
                    auto word = at;

                    while (word < text.size() && (text[word] == ' ' || text[word] == '\t'))
                        ++word;

                    auto wordEnd = word;

                    while (wordEnd < text.size() && isNameChar (text[wordEnd]))
                        ++wordEnd;

                    work += wordEnd - word; // looked at, and looked at again as the value's where it is

                    if (wordEnd > word && wordEnd < text.size() && text[wordEnd] == '=')
                        break;

                    at = word;
                    continue;
                }

                if (valueStart == std::string::npos)
                    valueStart = at;

                ++at;
                valueEnd = at;
            }

            frame.at = at;

            if (valueStart == std::string::npos)
                valueStart = valueEnd;

            if (level == Level::region && regionBeyond)
                return; // past the most regions: read no further

            if (! expand (writtenName))
            {
                unreadNames.addOther();
                return;
            }

            const auto name = toLower (expanded);
            work += name.size();

            if (! expand (std::string_view (text).substr (valueStart, valueEnd - valueStart)))
            {
                unreadNames.add (name);
                return;
            }

            readOpcode (name, expanded);
        }

        void readOpcode (const std::string& name, std::string_view value)
        {
            switch (level)
            {
                case Level::none:
                    unreadNames.add (name);
                    return;
                case Level::skipped:
                    return;
                case Level::control:
                    if (! readControl (name, value))
                        unreadNames.add (name);
                    return;
                case Level::global:
                case Level::master:
                case Level::group:
                case Level::region:
                    readRegionOpcode (name, value);
                    return;
            }
        }

        Values& getValues()
        {
            switch (level)
            {
                case Level::global:
                    return globalValues;
                case Level::master:
                    return masterValues;
                case Level::group:
                    return groupValues;
                case Level::region:
                case Level::none:
                case Level::control:
                case Level::skipped:
                    break;
            }

            return regionValues;
        }

        int getKeyOffset() const noexcept { return noteOffset + 12 * octaveOffset; }

        bool readControl (const std::string& name, std::string_view value)
        {
            if (name == "default_path")
            {
                setDefaultPath (value);
                return true;
            }

            if (name == "note_offset")
            {
                if (const auto offset = readWhole (value, -127, 127))
                {
                    noteOffset = (int) *offset;
                    return true;
                }

                return false;
            }

            if (name == "octave_offset")
            {
                if (const auto offset = readWhole (value, -10, 10))
                {
                    octaveOffset = (int) *offset;
                    return true;
                }

                return false;
            }

            const auto [stem, number] = splitNumber (name);

            if (! number.has_value() || *number > mostController)
                return false;

            if (stem == "set_cc")
            {
                if (const auto start = readWithin (value, 0.0, 127.0))
                {
                    startValues[(std::size_t) *number] = *start / 127.0;
                    ++startVersion;
                    return true;
                }
            }
            else if (stem == "set_hdcc")
            {
                if (const auto start = readWithin (value, 0.0, 1.0))
                {
                    startValues[(std::size_t) *number] = *start;
                    ++startVersion;
                    return true;
                }
            }

            return false;
        }

        void readRegionOpcode (const std::string& name, std::string_view value)
        {
            auto& values = getValues();

            if (const auto found = getOps().find (name); found != getOps().end())
            {
                if (! readOp (values, found->second, value))
                    unreadNames.add (name);

                return;
            }

            const auto [stem, number] = splitNumber (name);

            if (number.has_value())
            {
                switch (readNumbered (values, stem, *number, value))
                {
                    case Numbered::read:
                        return;
                    case Numbered::readAtStart:
                        startNames.add (name);
                        return;
                    case Numbered::unread:
                        break;
                }
            }

            unreadNames.add (name);
        }

        enum class Numbered
        {
            read,
            readAtStart,
            unread
        };

        // A level's own list: made, or copied from the levels above where it shares theirs, its sums to be worked out again.
        CcEntries& ownAmounts (std::shared_ptr<CcEntries>& entries)
        {
            ++work;

            if (entries == nullptr)
            {
                entries = std::make_shared<CcEntries>();
            }
            else if (entries.use_count() > 1)
            {
                work += entries->list.size();
                entries = std::make_shared<CcEntries> (*entries);

                for (auto& entry : entries->list)
                    entry.amountOwn = false;
            }

            entries->version = 0;
            return *entries;
        }

        ConditionEntries& ownConditions (std::shared_ptr<ConditionEntries>& entries)
        {
            ++work;

            if (entries == nullptr)
            {
                entries = std::make_shared<ConditionEntries>();
            }
            else if (entries.use_count() > 1)
            {
                work += entries->list.size();
                entries = std::make_shared<ConditionEntries> (*entries);
            }

            entries->version = 0;
            return *entries;
        }

        // The entry of a field and a controller, made where there is none; none past the most entries.
        CcEntry* findAmount (Values& values, CcField field, int controller)
        {
            auto& list = ownAmounts (values.amounts).list;
            const auto key = (int) field * 256 + controller;
            work += searchSteps;
            const auto at = std::lower_bound (list.begin(), list.end(), key, [] (const CcEntry& entry, int k) { return entry.key < k; });

            if (at != list.end() && at->key == key)
                return &*at;

            if ((int) list.size() >= limits.mostControllerEntries)
                return nullptr;

            work += (std::uint64_t) (list.end() - at);
            CcEntry entry;
            entry.key = key;
            return &*list.insert (at, entry);
        }

        Condition* findCondition (Values& values, int controller)
        {
            auto& list = ownConditions (values.conditions).list;
            work += searchSteps;
            const auto at = std::lower_bound (list.begin(), list.end(), controller,
                                              [] (const Condition& condition, int c) { return condition.controller < c; });

            if (at != list.end() && at->controller == controller)
                return &*at;

            if ((int) list.size() >= limits.mostControllerEntries)
                return nullptr;

            work += (std::uint64_t) (list.end() - at);
            return &*list.insert (at, Condition { controller, 0.0, 1.0 });
        }

        static std::string getAmountName (const CcEntry& entry)
        {
            return std::string (ccNames[entry.name].name) + std::string (ccForms[entry.form]) + std::to_string (entry.key & 0xff);
        }

        Numbered readNumbered (Values& values, std::string_view stem, int number, std::string_view value)
        {
            // Controllers that start a region: what Phazite doesn't play.
            if (stem == "on_locc" || stem == "on_hicc" || stem == "on_lohdcc" || stem == "on_hihdcc" || stem == "start_locc"
                || stem == "start_hicc" || stem == "start_lohdcc" || stem == "start_hihdcc")
            {
                values.controllerTriggered = true;
                return Numbered::read;
            }

            if (number > mostController)
                return Numbered::unread;

            if (stem == "locc" || stem == "hicc" || stem == "lohdcc" || stem == "hihdcc")
            {
                const auto fine = stem == "lohdcc" || stem == "hihdcc";
                const auto read = readWithin (value, 0.0, fine ? 1.0 : 127.0);

                if (! read.has_value())
                    return Numbered::unread;

                auto* condition = findCondition (values, number);

                if (condition == nullptr)
                    return Numbered::unread;

                (stem[0] == 'l' ? condition->low : condition->high) = fine ? *read : *read / 127.0;
                return Numbered::read;
            }

            if (endsWith (stem, "_curvecc"))
            {
                const auto name = findCcName (stem.substr (0, stem.size() - 8), false);
                const auto curve = name.has_value() ? readWhole (value, -1, 256) : std::nullopt;

                if (! curve.has_value())
                    return Numbered::unread;

                auto* entry = findAmount (values, ccNames[*name].field, number);

                if (entry == nullptr)
                    return Numbered::unread;

                const auto wasDrawn = entry->curve == 0 || entry->curve == 1;
                entry->curve = (int) *curve;

                if (entry->curve == 0 || entry->curve == 1)
                    return Numbered::readAtStart;

                // A curve Phazite doesn't draw: the amount it shapes isn't applied, and is counted with it, once (a curve
                // given again finds it counted already). This level's own count of it is taken back once: what it holds
                // now is the amount unread.
                if (entry->hasAmount && wasDrawn)
                {
                    const auto amountName = getAmountName (*entry);

                    if (entry->amountOwn)
                        startNames.takeBack (amountName);

                    entry->amountOwn = false;
                    unreadNames.add (amountName);
                }

                return Numbered::unread;
            }

            std::optional<std::size_t> name;
            std::uint8_t form = 0;

            if (endsWith (stem, "_oncc"))
            {
                name = findCcName (stem.substr (0, stem.size() - 5), false);
                form = 0;
            }
            else if (endsWith (stem, "_cc"))
            {
                name = findCcName (stem.substr (0, stem.size() - 3), false);
                form = 1;
            }
            else if (endsWith (stem, "cc"))
            {
                name = findCcName (stem.substr (0, stem.size() - 2), true);
                form = 2;
            }

            if (! name.has_value())
                return Numbered::unread;

            const auto amount = readNumber (value);

            if (! amount.has_value())
                return Numbered::unread;

            auto* entry = findAmount (values, ccNames[*name].field, number);

            if (entry == nullptr)
                return Numbered::unread;

            const auto drawn = entry->curve == 0 || entry->curve == 1;
            entry->amount = *amount;
            entry->hasAmount = true;
            entry->amountOwn = drawn; // counted among this level's names read at start, which a curve may take back
            entry->name = (std::uint8_t) *name;
            entry->form = form;
            return drawn ? Numbered::readAtStart : Numbered::unread;
        }

        // Reads one opcode Phazite knows into the level's values; false where its value can't be used at all.
        bool readOp (Values& values, Op op, std::string_view value)
        {
            auto setTime = [value] (double& time)
            {
                if (const auto read = readWithin (value, 0.0, mostSeconds))
                {
                    time = *read;
                    return true;
                }

                return false;
            };

            auto setKey = [value] (int& key)
            {
                if (const auto read = readKeyWithin (value))
                {
                    key = *read;
                    return true;
                }

                return false;
            };

            auto setVelocity = [value] (int& velocity)
            {
                if (const auto read = readWhole (value, 0, 127))
                {
                    velocity = std::max (1, (int) *read);
                    return true;
                }

                return false;
            };

            auto setNumber = [value] (double& number, double least, double most)
            {
                if (const auto read = readWithin (value, least, most))
                {
                    number = *read;
                    return true;
                }

                return false;
            };

            auto setPlace = [value] (std::optional<std::int64_t>& place, std::int64_t least, std::int64_t plus)
            {
                if (const auto read = readWhole (value, least, mostSample))
                {
                    place = *read + plus;
                    return true;
                }

                return false;
            };

            auto setGroup = [value] (std::optional<std::int64_t>& group)
            {
                if (const auto read = readWhole (value, leastGroup, mostGroup))
                {
                    group = *read;
                    return true;
                }

                return false;
            };

            switch (op)
            {
                case Op::sample:
                    work += value.size();
                    values.sample = std::make_shared<const std::string> (value);
                    return true;
                case Op::lokey:
                    return setKey (values.loKey);
                case Op::hikey:
                    return setKey (values.hiKey);
                case Op::key:
                    if (const auto read = readKeyWithin (value))
                    {
                        values.loKey = values.hiKey = values.root = *read;
                        values.rootFromFile = false;
                        return true;
                    }

                    return false;
                case Op::lovel:
                    return setVelocity (values.loVelocity);
                case Op::hivel:
                    return setVelocity (values.hiVelocity);
                case Op::pitchKeycenter:
                    if (toLower (value) == "sample")
                    {
                        values.root = 60;
                        values.rootFromFile = true;
                        return true;
                    }

                    if (setKey (values.root))
                    {
                        values.rootFromFile = false;
                        return true;
                    }

                    return false;
                case Op::pitchKeytrack:
                    return setNumber (values.keyTrack, -mostKeyTrack, mostKeyTrack);
                case Op::tune:
                    return setNumber (values.tune, -mostTune, mostTune);
                case Op::transpose:
                    return setNumber (values.transpose, -127.0, 127.0);
                case Op::volume:
                    return setNumber (values.volume, leastVolume, mostVolume);
                case Op::globalVolume:
                    return setNumber (values.globalVolume, leastVolume, mostVolume);
                case Op::masterVolume:
                    return setNumber (values.masterVolume, leastVolume, mostVolume);
                case Op::groupVolume:
                    return setNumber (values.groupVolume, leastVolume, mostVolume);
                case Op::pan:
                    return setNumber (values.pan, -100.0, 100.0);
                case Op::ampVeltrack:
                    if (const auto read = readWithin (value, -100.0, 100.0))
                    {
                        // Velocity turned upside down, which the Sampler doesn't play: none, and counted.
                        values.velocityTrack = std::max (0.0, *read);
                        return *read >= 0.0;
                    }

                    return false;
                case Op::offset:
                    if (const auto read = readWhole (value, 0, mostSample))
                    {
                        values.start = *read;
                        return true;
                    }

                    return false;
                case Op::end:
                    return setPlace (values.end, -1, 1);
                case Op::loopMode:
                {
                    const auto word = toLower (value);

                    if (word == "no_loop")
                        values.loopMode = LoopMode::none;
                    else if (word == "one_shot")
                        values.loopMode = LoopMode::oneShot;
                    else if (word == "loop_continuous")
                        values.loopMode = LoopMode::continuous;
                    else if (word == "loop_sustain")
                        values.loopMode = LoopMode::sustain;
                    else
                        return false;

                    return true;
                }
                case Op::loopStart:
                    return setPlace (values.loopStart, 0, 0);
                case Op::loopEnd:
                    return setPlace (values.loopEnd, 0, 1);
                case Op::ampegDelay:
                    return setTime (values.envelope.delay);
                case Op::ampegAttack:
                    return setTime (values.envelope.attack);
                case Op::ampegHold:
                    return setTime (values.envelope.hold);
                case Op::ampegDecay:
                    return setTime (values.envelope.decay);
                case Op::ampegSustain:
                    return setNumber (values.envelope.sustain, 0.0, 100.0);
                case Op::ampegRelease:
                    return setTime (values.envelope.release);
                case Op::trigger:
                {
                    const auto word = toLower (value);

                    if (word == "attack")
                        values.trigger = TriggerRead::attack;
                    else if (word == "release" || word == "release_key")
                        values.trigger = TriggerRead::release;
                    else if (word == "first" || word == "legato")
                        values.trigger = TriggerRead::notPlayed;
                    else
                        return false;

                    return true;
                }
                case Op::rtDecay:
                    return setNumber (values.releaseDecay, 0.0, mostReleaseDecay);
                case Op::seqLength:
                    if (const auto read = readWhole (value, 1, mostSequence))
                    {
                        values.sequenceLength = (int) *read;
                        return true;
                    }

                    return false;
                case Op::seqPosition:
                    if (const auto read = readWhole (value, 1, mostSequence))
                    {
                        values.sequencePosition = (int) *read;
                        return true;
                    }

                    return false;
                case Op::lorand:
                    return setNumber (values.loRandom, 0.0, 1.0);
                case Op::hirand:
                    return setNumber (values.hiRandom, 0.0, 1.0);
                case Op::group:
                    return setGroup (values.group);
                case Op::offBy:
                    return setGroup (values.offBy);
                case Op::switchLast:
                    if (const auto read = readKeyWithin (value))
                    {
                        values.switchKey = *read;

                        // The default where no sw_default is given: the first sw_last met, at the offsets then.
                        if (! firstSwitchLast.has_value())
                            firstSwitchLast = clampKey (*read + getKeyOffset());

                        return true;
                    }

                    return false;
                case Op::switchKey:
                    if (const auto read = readKeyWithin (value))
                    {
                        values.switchKey = *read;
                        return true;
                    }

                    return false;
                case Op::switchRead:
                    return readKey (value).has_value();
                case Op::switchDefault:
                    if (const auto read = readKeyWithin (value))
                    {
                        switchDefault = clampKey (*read + getKeyOffset()); // as sfizz, at the offsets when it is read
                        return true;
                    }

                    return false;
            }

            return false;
        }

        //==============================================================================
        // The amounts' sums for each field at the starting values, worked out once for each list and version of them.
        const std::array<double, ccFieldCount>& getSums (const Values& values)
        {
            static const std::array<double, ccFieldCount> none {};
            ++work;

            if (values.amounts == nullptr)
                return none;

            auto& entries = *values.amounts;

            if (entries.version != startVersion)
            {
                work += entries.list.size();
                entries.sums.fill (0.0);

                for (const auto& entry : entries.list)
                {
                    if (! entry.hasAmount || (entry.curve != 0 && entry.curve != 1))
                        continue;

                    const auto start = startValues[(std::size_t) (entry.key & 0xff)];
                    entries.sums[(std::size_t) (entry.key >> 8)] += entry.amount * (entry.curve == 1 ? 2.0 * start - 1.0 : start);
                }

                entries.version = startVersion;
            }

            return entries.sums;
        }

        // Whether the region's controllers' ranges hold at their starting values; the sustain pedal's range, where it lies
        // wholly on one side of 64, as the pedal it asks for. Worked out once for each list and version of the values.
        bool holdsAtStart (const Values& values, Pedal& pedal)
        {
            ++work;

            if (values.conditions == nullptr)
                return true;

            auto& entries = *values.conditions;

            if (entries.version != startVersion)
            {
                constexpr auto pedalDown = 64.0 / 127.0;
                work += entries.list.size();
                entries.holds = true;
                entries.pedal = Pedal::either;

                for (const auto& condition : entries.list)
                {
                    if (condition.low > condition.high)
                    {
                        entries.holds = false;
                        break;
                    }

                    if (condition.controller == 64)
                    {
                        if (condition.low <= 0.0 && condition.high >= 1.0)
                            continue;

                        if (condition.low >= pedalDown)
                        {
                            entries.pedal = Pedal::down;
                            continue;
                        }

                        if (condition.high < pedalDown)
                        {
                            entries.pedal = Pedal::up;
                            continue;
                        }
                    }

                    const auto start = startValues[(std::size_t) condition.controller];

                    if (start < condition.low || start > condition.high)
                    {
                        entries.holds = false;
                        break;
                    }
                }

                entries.version = startVersion;
            }

            pedal = entries.pedal;
            return entries.holds;
        }

        // What the sound file's path comes to under the default_path now: once for a sample shared from the levels above, and
        // once for each sample's text under each default_path, the joined path counted as bytes read. None past those.
        std::shared_ptr<PathVerdict> findVerdict (const std::shared_ptr<const std::string>& sample)
        {
            ++work;

            if (sample == lastSample && defaultVersion == lastSampleVersion)
                return lastVerdict;

            const auto& text = *sample;
            work += text.size();
            std::shared_ptr<PathVerdict> verdict;

            if (const auto found = verdicts.find (text); found != verdicts.end())
            {
                verdict = found->second;
            }
            else
            {
                verdict = std::make_shared<PathVerdict>();

                if (isAbsoluteLike (text))
                {
                    verdict->refused = true;
                }
                else
                {
                    const auto joined = joinPath (defaultPath, text);
                    work += 3 * joined.size();

                    if (! countBytes (joined.size()))
                        return nullptr;

                    if (auto path = normalisePath (joined))
                        verdict->path = std::move (*path);
                    else
                        verdict->refused = true;
                }

                work += text.size();
                verdicts.emplace (text, verdict);
            }

            lastSample = sample;
            lastSampleVersion = defaultVersion;
            lastVerdict = verdict;
            return verdict;
        }

        void endRegion()
        {
            auto& leftOut = instrument.leftOut;
            ++work;

            if (regionBeyond)
            {
                ++leftOut.beyondLimits;
                return;
            }

            const auto& values = regionValues;

            if (values.sample == nullptr || values.sample->empty())
            {
                ++leftOut.noSample;
                return;
            }

            if (values.sample->front() == '*')
            {
                ++leftOut.generated;
                return;
            }

            const auto verdict = findVerdict (values.sample);

            if (verdict == nullptr)
                return; // past the bytes the read may take: the read stops

            if (verdict->refused)
            {
                ++leftOut.pathRefused;
                return;
            }

            if (values.trigger == TriggerRead::notPlayed || values.controllerTriggered || values.hiKey < 0)
            {
                ++leftOut.trigger;
                return;
            }

            // Keys within 0 to 127, then moved by the offsets as sfizz moves them: only where the text gave a range.
            Region region;
            const auto keyOffset = getKeyOffset();
            auto loKey = clampKey (values.loKey), hiKey = clampKey (values.hiKey);

            if (loKey != 0 || hiKey != 127)
            {
                loKey = clampKey (loKey + keyOffset);
                hiKey = clampKey (hiKey + keyOffset);
            }

            region.loKey = loKey;
            region.hiKey = hiKey;
            region.loVelocity = values.loVelocity;
            region.hiVelocity = values.hiVelocity;

            const auto& sums = getSums (values);
            const auto sum = [&sums] (CcField field) { return sums[(std::size_t) field]; };

            region.start = std::clamp (
                (std::int64_t) std::llround (std::clamp ((double) values.start + sum (CcField::offset), 0.0, (double) mostSample)),
                std::int64_t (0), mostSample);
            region.end = values.end;
            region.sequenceLength = values.sequenceLength;
            region.sequencePosition = values.sequencePosition;
            region.loRandom = values.loRandom;
            region.hiRandom = values.hiRandom;

            // end=0 and end=-1 (kept as 1 and 0 here) turn a region off, as in sfizz.
            if (loKey > hiKey || region.loVelocity > region.hiVelocity
                || (region.end.has_value() && (*region.end <= 1 || *region.end <= region.start)) || region.loRandom >= region.hiRandom
                || region.sequencePosition > region.sequenceLength)
            {
                ++leftOut.emptyRange;
                return;
            }

            if (values.switchKey.has_value())
            {
                auto chosen = switchDefault;

                if (! chosen.has_value() && firstSwitchLast.has_value())
                {
                    chosen = firstSwitchLast;

                    if (! switchLastListed)
                    {
                        startNames.add ("sw_last");
                        switchLastListed = true;
                    }
                }

                if (clampKey (*values.switchKey + keyOffset) != chosen)
                {
                    ++leftOut.keyswitch;
                    return;
                }
            }

            if (! holdsAtStart (values, region.pedal))
            {
                ++leftOut.controller;
                return;
            }

            if (verdict->beyond)
            {
                ++leftOut.beyondLimits;
                return;
            }

            if (verdict->index < 0)
            {
                work += 2 * verdict->path.size();

                if (const auto found = sampleIndices.find (verdict->path); found != sampleIndices.end())
                {
                    verdict->index = found->second;
                }
                else if ((int) instrument.samples.size() >= limits.mostSamples)
                {
                    verdict->beyond = true;
                    ++leftOut.beyondLimits;
                    return;
                }
                else
                {
                    verdict->index = (int) instrument.samples.size();
                    sampleIndices.emplace (verdict->path, verdict->index);
                    instrument.samples.push_back (verdict->path);
                }
            }

            region.sample = verdict->index;
            region.root = values.rootFromFile ? 60 : clampKey (values.root + keyOffset);
            region.rootFromFile = values.rootFromFile;
            region.keyTrack = values.keyTrack;
            region.tune = std::clamp (values.tune + 100.0 * values.transpose + sum (CcField::tune), -mostTune, mostTune);
            region.volume =
                std::clamp (values.volume + values.globalVolume + values.masterVolume + values.groupVolume + sum (CcField::volume),
                            leastVolume, mostVolume);
            region.pan = std::clamp ((values.pan + sum (CcField::pan)) / 100.0, -1.0, 1.0);
            region.velocityTrack = std::clamp (values.velocityTrack + sum (CcField::velocityTrack), 0.0, 100.0);
            region.loopMode = values.loopMode;
            region.loopStart = values.loopStart;
            region.loopEnd = values.loopEnd;

            auto time = [&] (double base, CcField field) { return std::clamp (base + sum (field), 0.0, mostSeconds); };

            region.envelope.delay = time (values.envelope.delay, CcField::delay);
            region.envelope.attack = time (values.envelope.attack, CcField::attack);
            region.envelope.hold = time (values.envelope.hold, CcField::hold);
            region.envelope.decay = time (values.envelope.decay, CcField::decay);
            region.envelope.sustain = std::clamp (values.envelope.sustain + sum (CcField::sustain), 0.0, 100.0);
            region.envelope.release = time (values.envelope.release, CcField::release);
            region.trigger = values.trigger == TriggerRead::release ? Trigger::release : Trigger::attack;
            region.releaseDecay = values.releaseDecay;
            region.group = values.group;
            region.offBy = values.offBy;
            instrument.regions.push_back (region);
        }

        //==============================================================================
        const Includes& includes;
        const Limits& limits;
        std::uint64_t work = 0;
        std::size_t bytesRead = 0;
        Variables variables;
        NameCounts unreadNames, startNames;
        std::string expanded;

        std::vector<Frame> frames;
        std::unordered_map<std::string, Fetched> fetched;

        Level level = Level::none;
        bool regionBeyond = false;
        Values globalValues, masterValues, groupValues, regionValues;

        std::string defaultPath;
        std::uint64_t defaultVersion = 1;
        std::unordered_map<std::string, std::shared_ptr<PathVerdict>> verdicts; // by a sample's text, under defaultPath
        std::shared_ptr<const std::string> lastSample;
        std::uint64_t lastSampleVersion = 0;
        std::shared_ptr<PathVerdict> lastVerdict;

        int noteOffset = 0, octaveOffset = 0;
        std::array<double, mostController + 1> startValues {};
        std::uint64_t startVersion = 1;
        std::optional<int> switchDefault, firstSwitchLast;
        bool switchLastListed = false;

        Instrument instrument;
        std::unordered_map<std::string, int> sampleIndices;

        Problem problem = Problem::none;
        int problemLine = 0;
        std::string problemFile, problemInclude;
    };

    //==============================================================================
    // Files on disk, for readFile().

    std::filesystem::path toFilePath (std::string_view utf8)
    {
        std::u8string text (utf8.size(), u8'\0');

        if (! utf8.empty())
            std::memcpy (text.data(), utf8.data(), utf8.size());

        return std::filesystem::path (text);
    }

    // readRegularFile(), of a path.
    std::optional<std::string> readRegularPath (const std::filesystem::path& path, std::size_t most)
    {
        std::error_code error;

        if (std::filesystem::status (path, error).type() != std::filesystem::file_type::regular || error)
            return std::nullopt;

        const auto size = std::filesystem::file_size (path, error);

        if (error)
            return std::nullopt;

        std::ifstream stream (path, std::ios::binary);

        if (! stream.is_open())
            return std::nullopt;

        const auto wanted = (std::size_t) std::min<std::uintmax_t> (size, (std::uintmax_t) most + 1);
        std::string bytes (wanted, '\0');
        stream.read (bytes.data(), (std::streamsize) wanted);
        bytes.resize ((std::size_t) std::max<std::streamsize> (0, stream.gcount()));
        return bytes;
    }

    // A path as names alone, compared as the file system compares them: on Windows ignoring case (a link's target may be
    // written in another case than the folders it names), elsewhere exactly.
    std::filesystem::path toComparable (const std::filesystem::path& path)
    {
#if JUCE_WINDOWS
        auto text = path.lexically_normal().wstring();

        for (auto& character : text)
            character = (wchar_t) std::towlower ((wint_t) character);

        return std::filesystem::path (text);
#else
        return path.lexically_normal();
#endif
    }

    bool isInside (const std::filesystem::path& path, const std::filesystem::path& root)
    {
        const auto relative = toComparable (path).lexically_relative (toComparable (root));
        return ! relative.empty() && *relative.begin() != std::filesystem::path ("..");
    }

    // The names of a path inside a root (isInside()) after the root's own, in the path's case.
    std::vector<std::filesystem::path> getNamesBelow (const std::filesystem::path& path, const std::filesystem::path& root)
    {
        const auto normal = path.lexically_normal();
        const auto normalRoot = root.lexically_normal();
        const auto rootNames = (std::size_t) std::distance (normalRoot.begin(), normalRoot.end());
        std::vector<std::filesystem::path> names;
        std::size_t index = 0;

        for (const auto& name : normal)
            if (index++ >= rootNames && ! name.empty())
                names.push_back (name);

        return names;
    }

    // Whether an entry is a link or a junction, by its own status (never its target's).
    bool isLink (const std::filesystem::file_status& status)
    {
#if defined(_MSC_VER)
        if (status.type() == std::filesystem::file_type::junction)
            return true;
#endif
        return std::filesystem::is_symlink (status);
    }

    // A link's target as Windows may write it, "\\?\C:\..." or "\??\C:\...", without its prefix ("\\?\UNC\server\..."
    // as the network path it is); any other as it is.
    std::filesystem::path withoutLongPrefix (const std::filesystem::path& target)
    {
#if JUCE_WINDOWS
        const auto text = target.wstring();

        if (text.rfind (L"\\\\?\\", 0) == 0 || text.rfind (L"\\??\\", 0) == 0)
        {
            const auto rest = text.substr (4);
            return std::filesystem::path (rest.rfind (L"UNC\\", 0) == 0 ? L"\\\\" + rest.substr (4) : rest);
        }
#endif
        return target;
    }

    constexpr int mostLinks = 40; // links and junctions followed on one way, as a system's own limit on a loop of them

    // A file's path as the file system takes it.
    std::filesystem::path toFilePath (const juce::File& file)
    {
#if JUCE_WINDOWS
        // From the name's wide characters as they are, which the file system takes whatever they hold.
        return std::filesystem::path (file.getFullPathName().toWideCharPointer());
#else
        return toFilePath (std::string_view (file.getFullPathName().toStdString()));
#endif
    }

    // Where an instrument lies: its main file's folder, its links and junctions resolved (where the user put it), and the
    // tree what it names must land in, that folder two levels up by its names; none where they can't be known.
    struct Tree
    {
        std::filesystem::path folder, root;
    };

    std::optional<Tree> findTree (const std::filesystem::path& mainPath)
    {
        std::error_code error;
        auto folder = std::filesystem::weakly_canonical (mainPath.parent_path(), error);

        if (error || folder.empty())
            return std::nullopt;

        auto root = folder;

        for (int up = 0; up < 2 && root.has_relative_path(); ++up)
            root = root.parent_path();

        return Tree { std::move (folder), std::move (root) };
    }

    // Where a path an instrument names (Instrument::samples' form) leads from its folder, if that lies inside the tree; none
    // otherwise. Each name on the way is checked to stay inside the tree before the disk is asked of it; a link or a junction
    // met is read (never followed) and its target checked by its names alone before the way goes on from there, from the
    // tree's root. Whether it is a regular file is its opener's to ask. Throws what the standard library throws for a path it
    // can't make.
    std::optional<std::filesystem::path> findInTree (const Tree& tree, const std::string& path)
    {
        const auto given = toFilePath (std::string_view (path));
        std::vector<std::filesystem::path> pending (given.begin(), given.end());
        std::reverse (pending.begin(), pending.end()); // taken from the back
        auto current = tree.folder;
        auto links = 0;

        while (! pending.empty())
        {
            const auto name = pending.back();
            pending.pop_back();

            if (name.empty() || name == ".")
                continue;

            if (name == "..")
            {
                current = current.parent_path();

                if (! isInside (current, tree.root) && toComparable (current) != toComparable (tree.root))
                    return std::nullopt;

                continue;
            }

            auto next = current / name;

            if (! isInside (next, tree.root))
                return std::nullopt;

            std::error_code error;
            const auto status = std::filesystem::symlink_status (next, error);

            if (error || ! isLink (status))
            {
                current = std::move (next); // a name that isn't there leaves the rest names alone, which the opener finds missing
                continue;
            }

            if (++links > mostLinks)
                return std::nullopt;

            auto target = std::filesystem::read_symlink (next, error);

            if (error)
                return std::nullopt;

            target = withoutLongPrefix (target);

            if (target.is_relative())
                target = current / target;

            if (! isInside (target, tree.root) && toComparable (target) != toComparable (tree.root))
                return std::nullopt; // never asked of: a share, a drive, any folder elsewhere

            // From the root again, along the target's names, then the rest.
            auto names = getNamesBelow (target, tree.root);
            pending.insert (pending.end(), names.rbegin(), names.rend());
            current = tree.root;
        }

        return current;
    }

    juce::File toJuceFile (const std::filesystem::path& path)
    {
#if JUCE_WINDOWS
        return juce::File (juce::String (path.wstring().c_str()));
#else
        const auto text = path.u8string();
        return juce::File (juce::String::fromUTF8 (reinterpret_cast<const char*> (text.data()), (int) text.size()));
#endif
    }
} // namespace

//==============================================================================
std::string makeShowable (std::string_view text)
{
    std::string shown;
    std::size_t i = 0;

    while (i < text.size())
    {
        std::uint32_t point = 0;
        std::size_t length = 0;

        if (! readCharacter (text, i, point, length))
        {
            ++i;
            continue;
        }

        if (! isHiddenCharacter (point))
        {
            if (shown.size() + length > mostShownBytes)
                break;

            shown.append (text.substr (i, length));
        }

        i += length;
    }

    return shown;
}

std::optional<std::string> normalisePath (std::string_view path)
{
    if (path.empty() || path.front() == '/' || path.front() == '\\' || path.front() == '~')
        return std::nullopt;

    for (std::size_t i = 0; i < path.size(); ++i)
    {
        const auto byte = (unsigned char) path[i];

        if (byte < 0x20 || byte == 0x7f || byte == ':')
            return std::nullopt;

        // The C1 control characters, U+0080 to U+009F, as UTF-8.
        if (byte == 0xc2 && i + 1 < path.size() && (unsigned char) path[i + 1] >= 0x80 && (unsigned char) path[i + 1] <= 0x9f)
            return std::nullopt;
    }

    std::vector<std::string_view> parts;
    auto climbs = 0;
    std::string_view last;
    std::size_t start = 0;

    while (start <= path.size())
    {
        auto end = path.find_first_of ("/\\", start);

        if (end == std::string_view::npos)
            end = path.size();

        const auto part = path.substr (start, end - start);
        last = part;
        start = end + 1;

        if (part.empty() || part == ".")
            continue;

        if (part == "..")
        {
            if (! parts.empty())
                parts.pop_back();
            else if (++climbs > 2)
                return std::nullopt;

            continue;
        }

        // Dots and spaces alone, a name Windows drops a last dot or space of, or one it keeps for a device.
        if (part.find_first_not_of (". ") == std::string_view::npos || part.back() == '.' || part.back() == ' ' || isDeviceName (part))
            return std::nullopt;

        parts.push_back (part);
    }

    // A path that names a folder, or nothing.
    if (last.empty() || last == "." || last == ".." || parts.empty())
        return std::nullopt;

    std::string normalised;

    for (auto i = 0; i < climbs; ++i)
        normalised += "../";

    for (std::size_t i = 0; i < parts.size(); ++i)
    {
        if (i > 0)
            normalised.push_back ('/');

        normalised += parts[i];
    }

    return normalised;
}

std::optional<int> readKey (std::string_view text)
{
    if (isNumberText (text))
    {
        if (const auto number = readNumber (text))
            return (int) std::llround (std::clamp (*number, -1.0e6, 1.0e6));

        return std::nullopt;
    }

    if (text.empty())
        return std::nullopt;

    static constexpr std::array<int, 7> pitchClasses { 9, 11, 0, 2, 4, 5, 7 }; // a to g
    const auto letter = toLower (text.front());

    if (letter < 'a' || letter > 'g')
        return std::nullopt;

    auto key = pitchClasses[(std::size_t) (letter - 'a')];
    std::size_t i = 1;

    if (i < text.size() && text[i] == '#')
    {
        ++key;
        ++i;
    }
    else if (i + 1 < text.size() && toLower (text[i]) == 'b')
    {
        --key;
        ++i;
    }

    auto negative = false;

    if (i < text.size() && text[i] == '-')
    {
        negative = true;
        ++i;
    }

    const auto digits = text.substr (i);

    if (digits.empty() || digits.size() > 2 || ! std::all_of (digits.begin(), digits.end(), isDigit))
        return std::nullopt;

    auto octave = 0;

    for (const auto c : digits)
        octave = octave * 10 + (c - '0');

    return (negative ? -octave + 1 : octave + 1) * 12 + key;
}

Instrument read (std::string_view text, const Includes& includes, const Limits& limits)
{
    try
    {
        return Reader (includes, limits).run (text);
    }
    catch (const std::bad_alloc&)
    {
        Instrument failed;
        failed.problem = Problem::tooLarge;
        return failed;
    }
}

std::optional<std::string> readRegularFile (const juce::File& file, std::size_t most)
{
    // A path the standard library refuses throws as it is made (readFile()).
    try
    {
        return readRegularPath (toFilePath (file), most);
    }
    catch (const std::bad_alloc&)
    {
        throw;
    }
    catch (const std::exception&)
    {
        return std::nullopt;
    }
}

Instrument readFile (const juce::File& file, const Limits& limits, const std::function<bool()>& stopped)
{
    Instrument missing;
    missing.problem = Problem::fileMissing;

    // A path the standard library refuses (on Windows, an unpaired surrogate a name may hold; an include's path that isn't
    // UTF-8) throws as it is made: a file that can't be named is one that can't be read.
    try
    {
        const auto mainPath = toFilePath (file);
        const auto mainBytes = readRegularPath (mainPath, limits.mostMainBytes);

        if (! mainBytes.has_value())
            return missing;

        // The tree an include must land in (findTree()), and the files read, each once.
        const auto tree = findTree (mainPath);
        std::vector<std::filesystem::path> read { tree.has_value() ? tree->folder / mainPath.filename() : mainPath };
        auto wasStopped = false;

        const Includes includes = [&] (const std::string& path) -> std::optional<std::string>
        {
            if (! tree.has_value())
                return std::nullopt;

            if (stopped != nullptr && stopped())
            {
                wasStopped = true;
                return std::nullopt; // read() ends at this include: what it made is let go of below
            }

            try
            {
                const auto target = findInTree (*tree, path);
                auto bytes = target.has_value() ? readRegularPath (*target, limits.mostBytes) : std::nullopt;

                if (bytes.has_value() && std::find (read.begin(), read.end(), *target) == read.end())
                    read.push_back (*target);

                return bytes;
            }
            catch (const std::bad_alloc&)
            {
                throw; // read() answers it as too large
            }
            catch (const std::exception&)
            {
                return std::nullopt;
            }
        };

        auto instrument = sfz::read (*mainBytes, includes, limits);

        if (wasStopped)
        {
            Instrument ended;
            ended.problem = Problem::stopped;
            return ended;
        }

        for (const auto& path : read)
            instrument.files.push_back (toJuceFile (path));

        return instrument;
    }
    catch (const std::bad_alloc&)
    {
        Instrument failed;
        failed.problem = Problem::tooLarge;
        return failed;
    }
    catch (const std::exception&)
    {
        return missing;
    }
}

std::optional<juce::File> findFileInTree (const juce::File& mainFile, std::string_view path)
{
    try
    {
        const auto normal = normalisePath (path);
        const auto tree = findTree (toFilePath (mainFile));

        if (! normal.has_value() || ! tree.has_value())
            return std::nullopt;

        const auto target = findInTree (*tree, *normal);
        std::error_code error;

        if (! target.has_value() || std::filesystem::status (*target, error).type() != std::filesystem::file_type::regular || error)
            return std::nullopt;

        return toJuceFile (*target);
    }
    catch (const std::exception&)
    {
        return std::nullopt;
    }
}

std::optional<juce::File> findPathInTree (const juce::File& mainFile, std::string_view path)
{
    try
    {
        const auto normal = path.empty() ? std::optional<std::string> (std::string()) : normalisePath (path);
        const auto tree = findTree (toFilePath (mainFile));

        if (! normal.has_value() || ! tree.has_value())
            return std::nullopt;

        const auto target = findInTree (*tree, *normal);
        return target.has_value() ? std::optional (toJuceFile (*target)) : std::nullopt;
    }
    catch (const std::exception&)
    {
        return std::nullopt;
    }
}
} // namespace phazite::sfz
