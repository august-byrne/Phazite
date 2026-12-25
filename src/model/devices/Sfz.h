// SPDX-License-Identifier: AGPL-3.0-or-later
// Phazite's reader of SFZ files: an instrument's text (the main file's, with the files it includes) made a plain
// description of the instrument, its regions with every field the Sampler plays, the sound files they name, and what
// Phazite didn't read (docs/design/devices/sampler.md, "SFZ files: what Phazite reads"). It opens no sound file, touches
// no device and changes no song. Text from anyone: bounded by its limits, in work a constant times the bytes it reads
// (Instrument::work, Instrument::bytesRead); it never throws, never follows a path out of the instrument's folder by
// more than two levels, and has no recursion but the includes', which are bounded. Any thread.
#pragma once

#include <juce_core/juce_core.h>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace phazite::sfz
{
// What a region does with its loop (`loop_mode`).
enum class LoopMode
{
    none,       // no_loop: plays from its start to its end, its envelope's release cutting it at the key's release
    oneShot,    // one_shot: plays to its end whatever the key does
    continuous, // loop_continuous: loops while the key is held and through the release
    sustain     // loop_sustain: loops while the key is held, then plays on to its end
};

// What plays a region: the key going down, or coming up (a release sound).
enum class Trigger
{
    attack,
    release
};

// Whether a region plays only while the sustain pedal (controller 64) is down, only while it is up, or either way.
enum class Pedal
{
    either,
    down,
    up
};

// A region's amplitude envelope, as SFZ's `ampeg_` opcodes give it: each time in seconds from 0 to 100, the sustain in
// percent from 0 to 100. SFZ's defaults where a file says nothing.
struct Envelope
{
    double delay = 0.0, attack = 0.0, hold = 0.0, decay = 0.0;
    double sustain = 100.0;
    double release = 0.001;
};

// The ranges of a region's numbers, which the reader keeps each within (a value past one is clamped to it).
inline constexpr double mostTune = 12800.0;              // cents either way (`tune` and `transpose` together)
inline constexpr double mostKeyTrack = 1200.0;           // cents a key either way
inline constexpr double leastVolume = -144.0;            // dB
inline constexpr double mostVolume = 24.0;               // dB
inline constexpr double mostSeconds = 100.0;             // an envelope's time
inline constexpr double mostReleaseDecay = 200.0;        // dB a second
inline constexpr std::int64_t mostSample = 0xffffffffLL; // a place in a sound file, in samples: SFZ's largest
inline constexpr int mostSequence = 100;                 // a round-robin sequence's length and place

// What the lists of names and the problem's paths may hold, so that what shows them shows only what it should: a listed
// name is [a-z0-9_] (after '#' for a directive, between '<' and '>' for a header), of 1 to 64 such bytes, any other going
// to the list's others; a problem's path has its control characters and its bidirectional and invisible controls taken
// out, and is cut to 256 bytes (at a character's edge).
inline constexpr std::size_t mostListedNameBytes = 64;
inline constexpr std::size_t mostShownBytes = 256;

// One region: a sound file played over a range of keys and velocities, with how it plays. Keys are MIDI notes from 0 to
// 127 (60 is middle C, which SFZ names c4); every range of keys and velocities includes both ends. <control>'s note_offset
// and 12 for each octave_offset are added as sfizz adds them: to a range of keys the text gave (one other than 0 to 127),
// to the root, and to the keyswitches (sw_default's at the offsets when it is read), each then kept within 0 to 127. Places in the sound file
// count its samples from 0, at the file's own rate; where an end is given, it is one past the last sample played, so that
// `end - start` samples play (SFZ writes the last sample itself: `end=99` is 100 here).
struct Region
{
    int sample = 0; // its index in Instrument::samples

    int loKey = 0, hiKey = 127;           // lokey, hikey, key: each kept within 0 to 127, then moved by the offsets
    int loVelocity = 1, hiVelocity = 127; // lovel, hivel: 1 to 127 (a 0 read as 1)

    int root = 60;             // pitch_keycenter (and key): the key at which the sound plays at its own pitch
    bool rootFromFile = false; // pitch_keycenter=sample: the root is the sound file's own (60 until it is read)
    double keyTrack = 100.0;   // pitch_keytrack: cents a key, from -1200 to 1200 (0 for a hit that plays at one pitch)
    double tune = 0.0;         // tune plus 100 cents for each semitone of transpose, from -12800 to 12800

    double volume = 0.0;          // volume plus global_volume, master_volume and group_volume, in dB, -144 to 24
    double pan = 0.0;             // pan, from -1 (left) to 1 (right): SFZ's -100 to 100
    double velocityTrack = 100.0; // amp_veltrack: how much velocity moves the level, in percent from 0 to 100

    std::int64_t start = 0;          // offset: the first sample played
    std::optional<std::int64_t> end; // end + 1: one past the last sample played; none for the file's end

    std::optional<LoopMode> loopMode;      // loop_mode (loopmode); none: as the file says (its own loop points, if any)
    std::optional<std::int64_t> loopStart; // loop_start (loopstart): the loop's first sample; none: the file's
    std::optional<std::int64_t> loopEnd;   // loop_end (loopend) + 1: one past the loop's last sample; none: the file's

    Envelope envelope;

    Trigger trigger = Trigger::attack; // trigger (release_key read as release)
    double releaseDecay = 0.0;         // rt_decay: dB a second the release sound falls by for each second the key was held

    int sequenceLength = 1, sequencePosition = 1; // seq_length, seq_position: 1 to 100, the position counting from 1
    double loRandom = 0.0, hiRandom = 1.0;        // lorand, hirand: plays when a number from 0 to 1 is at or above
                                                  // loRandom and below hiRandom (1 itself below a hiRandom of 1)

    // group: none where the text gives none, told apart from an explicit group=0 (SFZ's default group, which off_by=0
    // names); off_by: the group whose start stops this region, none for none. Any whole number of 32 bits, as written.
    std::optional<std::int64_t> group;
    std::optional<std::int64_t> offBy;

    Pedal pedal = Pedal::either; // locc64 and hicc64, where their range lies wholly on one side of 64
};

// A name and how many times the text gave it.
struct Counted
{
    std::string name;
    int count = 0;
};

// The regions a text gave that the instrument leaves out, by why, each region counted once (the first reason, in this
// order).
struct LeftOut
{
    int noSample = 0;     // no `sample`, or an empty one
    int generated = 0;    // a sound the player makes itself (`*sine`, `*noise`...)
    int pathRefused = 0;  // its sound file's path is refused (isAllowedPath(), with default_path before it)
    int trigger = 0;      // played by what Phazite doesn't play: trigger=first or legato, a controller (on_loccN,
                          // on_hiccN), or no key (hikey=-1)
    int emptyRange = 0;   // nothing plays it: end=0 or -1 (sfizz's off), an end at or before its start, keys or
                          // velocities whose low end is past the high, lorand at or above hirand, a seq_position past
                          // its seq_length
    int keyswitch = 0;    // sw_last, sw_down, sw_up or sw_previous on a key that isn't the default's: sw_default's, or
                          // where none was given yet, the first sw_last's
    int controller = 0;   // a controller's range (loccN, hiccN, lohdccN, hihdccN) its starting value isn't in
    int beyondLimits = 0; // past the most sound files; and every region begun past the most regions, whatever else it
                          // is, counted here alone (it is read no further)

    int total() const noexcept { return noSample + generated + pathRefused + trigger + emptyRange + keyswitch + controller + beyondLimits; }
};

// Why a text gave no instrument.
enum class Problem
{
    none,
    tooLarge,        // the main text past Limits::mostMainBytes, or the bytes read past Limits::mostBytes (Instrument::bytesRead)
    notText,         // a NUL byte: a binary file, or text in UTF-16
    includeRefused,  // an #include whose path isAllowedPath() refuses, too long, or without its quotes
    fileMissing,     // a file that isn't there: one an #include names, or readFile()'s own
    includeLoop,     // an #include of a file from inside itself
    includesTooDeep, // includes inside includes past Limits::mostIncludeDepth
    damaged,         // never this reader's: a file of one of Phazite's own that holds no instrument (MeasuredInstrumentFile.h)
    stopped          // readFile() asked to stop, between two files it read
};

// What the reader takes at most. Past the sizes and the depth it stops with a problem; past the others it leaves out
// what comes after, and counts it.
struct Limits
{
    std::size_t mostMainBytes = 8u << 20; // the main file's text
    std::size_t mostBytes = 32u << 20;    // the bytes read (Instrument::bytesRead): the main text, every text included
                                          // each time it is, and every byte variables and default_path add
    int mostIncludeDepth = 16;            // includes inside includes: the main file's own are at 1
    int mostRegions = 16384;
    int mostSamples = 4096;             // distinct sound files
    int mostVariables = 4096;           // #define's names: a #define past them is unread
    std::size_t mostValueBytes = 4096;  // an opcode's value or name after its variables are put in: past it, unread
    int mostNames = 4096;               // distinct names in each of `unread` and `readAtStart`: more are counted as
                                        // others
    std::size_t mostNameBytes = 100000; // their names' bytes, in each list: past it, others too
    int mostControllerEntries = 64;     // a region's amounts and curves on controllers, with its levels' (one for each
                                        // field and controller); and apart, its controllers' ranges: past them, unread
};

// What the reader made of a text.
struct Instrument
{
    std::vector<Region> regions; // in the text's order

    // The sound files the regions name, each once, in the order first named: a path relative to the main file's folder,
    // its folders separated by '/', with "." and the ".." inside it resolved (up to two "../" at its start), in UTF-8.
    // They keep every character the text gives them, invisible and bidirectional ones included, as they must name the
    // file on disk: what shows one (a sound file that is missing) passes it through makeShowable() first.
    std::vector<std::string> samples;

    // Every opcode the text gave that Phazite doesn't read (its name in lower case, numbers kept: "cutoff",
    // "amp_velcurve_64"), and every header whose part is skipped whole ("<curve>", "<effect>"), with how many times
    // each was met, sorted by name; `unreadOthers` counts those past Limits::mostNames and mostNameBytes.
    std::vector<Counted> unread;
    int unreadOthers = 0;

    // The opcodes read with a controller's amount on them (ampeg_release_oncc72, amp_veltrack_oncc99), each applied once,
    // at its controller's starting value, as no controller moves an instrument but the sustain pedal: the same way.
    std::vector<Counted> readAtStart;
    int readAtStartOthers = 0;

    LeftOut leftOut;

    // None, or why nothing was read: then there are no regions, sound files nor lists. Where it was met, where that helps:
    // the line (from 1, lines ended by LF, CRLF or CR alone; 0 for the whole text) and the file (its path as
    // Instrument::samples are; empty for the main file), and the path the #include it is about named, its variables put
    // in; both made fit to show (mostShownBytes).
    Problem problem = Problem::none;
    int problemLine = 0;
    std::string problemFile, problemInclude;

    // What the read took, with or without a problem: the bytes counted against Limits::mostBytes, and the reader's own
    // count of its work, in steps: one for each byte it scanned, copied, hashed or compared, each entry of a list it
    // visited or moved, and each piece of work of a fixed size (a level's values copied, a region made). Whatever the
    // text, at most 12 + (3 × Limits::mostControllerEntries + 17) / 8 steps a byte read, from the limits (38 at the
    // default): 12 for scanning, expanding, joining and counting names, and, for an opcode that adds to a level's list of
    // controllers' amounts or ranges, the list copied, searched, moved and summed again, over the shortest such opcode's 8
    // bytes. The worst text found takes 16.7 (SfzReaderTests.cpp derives the bound and tests it). For tests.
    std::size_t bytesRead = 0;
    std::uint64_t work = 0;

    // The files readFile() read the text from, with or without a problem: the main file, then each file it included, each
    // once, by where it lies (its links and junctions resolved). Empty from read(), which reads no file.
    std::vector<juce::File> files;
};

// The text of a file an instrument includes, by its path relative to the main file's folder (normalised as
// Instrument::samples are), or none where there is no such file.
using Includes = std::function<std::optional<std::string> (const std::string& path)>;

// Reads an instrument from the main file's bytes: UTF-8, with or without a byte-order mark, or else, the whole text,
// Windows-1252 (old Windows text; its five undefined bytes read as the C1 controls they are in Latin-1, which no path
// takes). An
// #include's path is tried relative to the main file's folder, then relative to the including file's folder, where that
// differs. Never throws.
Instrument read (std::string_view text, const Includes&, const Limits& = {});

// Reads an instrument from a file on disk, with the files it includes found from its folder (each read once however
// often it is included). The one part that touches a disk. The main file is read only where it is a regular file (not a
// folder, a FIFO or a device); an included file only where it is a regular file whose path, its links and junctions
// resolved, lies inside the instrument's tree (the main file's folder two levels up): any other is taken as missing
// (Problem::fileMissing). It doesn't open the sound files: a caller that opens one must check the same of it (a regular
// file, inside the tree once its links are resolved) before it opens it. Where stopped is given, it is asked before each
// file it includes is read: once it says so, the read ends there with Problem::stopped (what it read so far let go of).
Instrument readFile (const juce::File&, const Limits& = {}, const std::function<bool()>& stopped = nullptr);

// A regular file's bytes, at most one byte past `most`, enough to know it is larger; none for anything else (a folder, a
// FIFO, a device), which isn't opened, and for a file that isn't there or can't be read. Any thread: it reads the disk.
// Throws std::bad_alloc, and nothing else.
std::optional<std::string> readRegularFile (const juce::File&, std::size_t most);

// The file a path an instrument names leads to (a path as Instrument::samples holds one, relative to the main file's
// folder), where it is a regular file whose path, its links and junctions resolved, lies inside the instrument's tree (the
// main file's folder two levels up): the one rule readFile() reads an include by, which what opens an instrument's sound
// files asks too. None for any other: a path normalisePath() refuses, a folder, a FIFO, a device, one that isn't there, one
// whose links lead out of the tree. A link or a junction on the way is read, never followed: its target is checked to lie
// inside the tree, by its name alone, before anything is asked of it (so a link to a network share is never contacted),
// and the way goes on from there; past 40 links, none. Any thread: it asks the disk. Never throws.
std::optional<juce::File> findFileInTree (const juce::File& mainFile, std::string_view path);

// Where such a path leads by the same rule, whatever is there (a folder, a file, nothing yet), its links resolved: what a
// caller that lists a folder on the way lists (InstrumentPaths.cpp: a name found in another case), so that no folder
// outside the tree is listed. None outside the tree, or for a path normalisePath() refuses. Never throws.
std::optional<juce::File> findPathInTree (const juce::File& mainFile, std::string_view path);

// Whether a path an SFZ file writes (a sample's, after default_path; an include's) may be read, and that path made
// relative to the main file's folder as Instrument::samples holds it; none where it is refused: an absolute path (a
// leading '/' or '\', a drive letter, any ':'), a network share, a leading '~', a control character, a folder's or file's
// name of dots and spaces alone (but "." and "..") or ending in a dot or a space, a name Windows keeps for a device (CON,
// PRN, AUX, NUL, CONIN$, CONOUT$, COM0 to COM9 and LPT0 to LPT9 with their superscript ¹²³, in any case, with or without
// an extension), a path that names a folder or nothing, or one that, its "." and ".." resolved, climbs more than two
// levels above the main file's folder: each names another file than the text says on some system. '\' and '/' both
// separate folders. A pure function of the text, the same on every system.
std::optional<std::string> normalisePath (std::string_view path);

inline bool isAllowedPath (std::string_view path)
{
    return normalisePath (path).has_value();
}

// A key as SFZ writes it, a MIDI note's number or its name ("c4" = 60, "c#4", "db4", "C-1" = 0; any case); none for
// what is neither. Not kept within 0 to 127.
std::optional<int> readKey (std::string_view);

// A text made fit to show as it is: its characters that aren't UTF-8, its control characters (C0, DEL, C1), and its
// bidirectional and invisible ones (U+00AD, U+034F, U+061C, U+180E, U+200B to U+200F, U+2028, U+2029, U+202A to U+202E,
// U+2060 to U+2069, U+FE00 to U+FE0F, U+FEFF, U+FFF9 to U+FFFB, U+E0000 to U+E007F, U+E0100 to U+E01EF) taken out, and
// cut to mostShownBytes at a character's edge. What the reader puts in Instrument::problemFile and problemInclude; and
// what anything that shows a path of Instrument::samples must pass it through first.
std::string makeShowable (std::string_view);
} // namespace phazite::sfz
