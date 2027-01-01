// SPDX-License-Identifier: AGPL-3.0-or-later
#include "ChordValues.h"

#include <algorithm>
#include <cmath>

namespace phazite
{
namespace
{
    // The UTF-8 of a degree sign and a slashed o, for diminished and half-diminished numerals.
    // not user text: a numeral's sign, which a typed numeral is read by too
    const juce::String degreeSign = juce::CharPointer_UTF8 ("\xc2\xb0");
    // not user text: a numeral's sign, which a typed numeral is read by too
    const juce::String slashedO = juce::CharPointer_UTF8 ("\xc3\xb8");

    int mod12 (int value)
    {
        return ((value % 12) + 12) % 12;
    }

    // A chord kind's names, and how a numeral writes it: in lower case when its third is minor, with a suffix.
    struct Kind
    {
        ChordType type;
        const char* savedName;
        const char* symbol; // after the root's letter
        bool minorThird;
        const char* suffix;  // after the numeral, in ASCII; "o" and "0" stand for the degree sign and the slashed o
        const char* letters; // how many letters above the root's each note's is, as getChordIntervals() lists them
    };

    // clang-format off
    constexpr Kind kinds[] = { { ChordType::major,                 "major",                 "",     false, "",     "024" },
                               { ChordType::minor,                 "minor",                 "m",    true,  "",     "024" },
                               { ChordType::dominantSeventh,       "dominantSeventh",       "7",    false, "7",    "0246" },
                               { ChordType::majorSeventh,          "majorSeventh",          "maj7", false, "maj7", "0246" },
                               { ChordType::minorSeventh,          "minorSeventh",          "m7",   true,  "7",    "0246" },
                               { ChordType::suspendedSecond,       "suspendedSecond",       "sus2", false, "sus2", "014" },
                               { ChordType::suspendedFourth,       "suspendedFourth",       "sus4", false, "sus4", "034" },
                               { ChordType::diminished,            "diminished",            "dim",  true,  "o",    "024" },
                               { ChordType::augmented,             "augmented",             "aug",  false, "+",    "024" },
                               { ChordType::majorSixth,            "majorSixth",            "6",    false, "6",    "0245" },
                               { ChordType::minorSixth,            "minorSixth",            "m6",   true,  "6",    "0245" },
                               { ChordType::dominantNinth,         "dominantNinth",         "9",    false, "9",    "02461" },
                               { ChordType::majorNinth,            "majorNinth",            "maj9", false, "maj9", "02461" },
                               { ChordType::power,                 "power",                 "5",    false, "5",    "04" },
                               { ChordType::halfDiminishedSeventh, "halfDiminishedSeventh", "m7b5", true,  "07",   "0246" },
                               { ChordType::diminishedSeventh,     "diminishedSeventh",     "dim7", true,  "o7",   "0246" },
                               { ChordType::minorNinth,            "minorNinth",            "m9",   true,  "9",    "02461" } };
    // clang-format on

    const Kind& findKind (ChordType type)
    {
        for (const auto& kind : kinds)
            if (kind.type == type)
                return kind;

        return kinds[0];
    }

    constexpr const char* romans[] = { "i", "ii", "iii", "iv", "v", "vi", "vii" };

    // What a numeral's suffix makes of a chord written in upper case (a major third) or lower case (a minor one).
    std::optional<ChordType> readKind (const juce::String& suffix, bool upper)
    {
        // The kinds without a third are the same either way.
        if (suffix == "sus2")
            return ChordType::suspendedSecond;

        if (suffix == "sus4")
            return ChordType::suspendedFourth;

        if (suffix == "5")
            return ChordType::power;

        if (upper)
        {
            if (suffix.isEmpty())
                return ChordType::major;
            if (suffix == "7")
                return ChordType::dominantSeventh;
            if (suffix == "maj7")
                return ChordType::majorSeventh;
            if (suffix == "6")
                return ChordType::majorSixth;
            if (suffix == "9")
                return ChordType::dominantNinth;
            if (suffix == "maj9")
                return ChordType::majorNinth;
            if (suffix == "+" || suffix == "aug")
                return ChordType::augmented;

            return std::nullopt;
        }

        if (suffix.isEmpty())
            return ChordType::minor;
        if (suffix == "7")
            return ChordType::minorSeventh;
        if (suffix == "6")
            return ChordType::minorSixth;
        if (suffix == "9")
            return ChordType::minorNinth;
        if (suffix == "o" || suffix == "dim" || suffix == degreeSign)
            return ChordType::diminished;
        if (suffix == "o7" || suffix == "dim7" || suffix == degreeSign + "7")
            return ChordType::diminishedSeventh;
        if (suffix == "m7b5" || suffix == slashedO + "7" || suffix == slashedO)
            return ChordType::halfDiminishedSeventh;

        return std::nullopt;
    }

    //==============================================================================
    // Voicing.

    constexpr int chordCentre = 62; // the middle of where chords are voiced: around middle C and the D above it
    constexpr int lowestChordNote = 48, highestChordNote = 76;
    constexpr int lowestBassNote = 36; // C2: bass roots go from here up an octave
    constexpr int lowestBassStep = 31; // G1: how far down a bass line that steps past C2 goes

    // Stacks pitch classes upwards from a lowest note: each the nearest note above the one before.
    std::vector<int> stackFrom (int lowest, const std::vector<int>& classes)
    {
        std::vector<int> pitches;

        for (const auto pitchClass : classes)
        {
            auto pitch = pitches.empty() ? lowest : pitches.back() + 1;

            while (mod12 (pitch) != pitchClass)
                ++pitch;

            pitches.push_back (pitch);
        }

        return pitches;
    }

    double getMean (const std::vector<int>& pitches)
    {
        auto sum = 0.0;

        for (const auto pitch : pitches)
            sum += pitch;

        return pitches.empty() ? (double) chordCentre : sum / (double) pitches.size();
    }

    // How far the voices move from one chord to the next: between notes in order when both have as many, else between
    // their middles; plus half how far the chord strays from middle C, so that a long progression doesn't creep away.
    double getMovement (const std::vector<int>& pitches, const std::vector<int>& previous)
    {
        auto movement = 0.0;

        if (previous.size() == pitches.size())
        {
            for (size_t i = 0; i < pitches.size(); ++i)
                movement += std::abs (pitches[i] - previous[i]);
        }
        else
        {
            movement = std::abs (getMean (pitches) - getMean (previous)) * (double) pitches.size();
        }

        return movement + std::abs (getMean (pitches) - (double) chordCentre) * 0.5;
    }

    // Close voicings: the chord's notes stacked within an octave and a bit, in its inversion, or, in root position, in
    // whichever inversion moves least from the chord before (the first, nearest middle C).
    std::vector<int> voiceClose (const PlacedChord& chord, const std::vector<int>& classes, const std::vector<int>& previous)
    {
        const auto rotations = chord.numeral.inversion == 0 ? classes.size() : (size_t) 1;
        std::vector<int> best;
        auto bestMovement = 1.0e9;

        for (size_t rotation = 0; rotation < rotations; ++rotation)
        {
            std::vector<int> order (classes.begin() + (std::ptrdiff_t) rotation, classes.end());
            order.insert (order.end(), classes.begin(), classes.begin() + (std::ptrdiff_t) rotation);

            for (int lowest = lowestChordNote; lowest < lowestChordNote + 24; ++lowest)
            {
                if (mod12 (lowest) != order.front())
                    continue;

                const auto pitches = stackFrom (lowest, order);

                if (pitches.back() > highestChordNote)
                    continue;

                const auto movement =
                    previous.empty() ? std::abs (getMean (pitches) - (double) chordCentre) : getMovement (pitches, previous);

                if (movement < bestMovement - 1.0e-9)
                {
                    best = pitches;
                    bestMovement = movement;
                }
            }
        }

        return best.empty() ? stackFrom (lowestChordNote + classes.front(), classes) : best;
    }

    // Open voicings: the bass note low with the chord's own fifth above it (a diminished chord's flat one, an augmented
    // chord's sharp one), or its root where the fifth is the bass; the other notes an octave higher.
    std::vector<int> voiceSpread (const PlacedChord& chord, const std::vector<int>& classes)
    {
        const auto bass = 48 + classes.front(); // C3 to B3
        const auto root = getRootIn (chord.numeral, chord.key);
        const auto intervals = getChordIntervals (chord.numeral.type);
        const juce::String letters (findKind (chord.numeral.type).letters);
        auto partner = mod12 (root);

        for (int i = 0; i < letters.length() && i < (int) intervals.size(); ++i)
            if (letters[i] == '4' && mod12 (root + intervals[(size_t) i]) != classes.front())
                partner = mod12 (root + intervals[(size_t) i]);

        std::vector<int> pitches { bass };

        if (partner != classes.front())
            pitches.push_back (bass + mod12 (partner - bass));

        for (size_t i = 1; i < classes.size(); ++i)
        {
            auto pitch = bass + 12;

            while (mod12 (pitch) != classes[i])
                ++pitch;

            if (std::find (pitches.begin(), pitches.end(), pitch) == pitches.end())
                pitches.push_back (pitch);
        }

        std::sort (pitches.begin(), pitches.end());
        return pitches;
    }

    void addNote (std::vector<NoteData>& notes, ClipID clip, int pitch, BeatPosition start, BeatPosition end, int velocity)
    {
        if (end <= start)
            return;

        NoteData note;
        note.clip = clip;
        note.pitch = juce::jlimit (0, 127, pitch);
        note.start = start;
        note.length = end - start;
        note.velocity = velocity;
        notes.push_back (note);
    }

    // Bass notes written from C2 up an octave, made a line: a note goes an octave lower where that puts it a semitone or two from
    // the one before it or after it, so that a bass that steps past C2, down or up, keeps stepping and doesn't leap a seventh.
    void keepBassSteps (std::vector<NoteData>& bass)
    {
        const auto lowerNextTo = [] (NoteData& note, const NoteData& neighbour)
        {
            if (const auto lower = note.pitch - 12; lower >= lowestBassStep && std::abs (lower - neighbour.pitch) <= 2)
                note.pitch = lower;
        };

        for (size_t i = 1; i < bass.size(); ++i)
            lowerNextTo (bass[i], bass[i - 1]);

        for (auto i = bass.size(); i > 1; --i)
            lowerNextTo (bass[i - 2], bass[i - 1]);
    }

    // Plays notes from a chord's start in steps: at each step that falls in [from, to), the notes play() gives for the
    // step's number, for a length (cut at to).
    template <typename PlayStep>
    void playSteps (BeatPosition chordStart, BeatPosition from, BeatPosition to, double step, double offset, double length, PlayStep&& play)
    {
        auto index = 0;

        for (auto beat = chordStart + BeatDuration::fromBeats (offset); beat < to; beat += BeatDuration::fromBeats (step), ++index)
            if (beat >= from)
                play (index, beat, BeatPosition::min (to, beat + BeatDuration::fromBeats (length)));
    }
} // namespace

//==============================================================================
std::optional<Numeral> parseNumeral (const juce::String& text)
{
    auto rest = text.trim();
    Numeral numeral;

    if (const auto slash = rest.lastIndexOfChar ('/'); slash >= 0)
    {
        const auto inversion = rest.substring (slash + 1);

        if (inversion.length() != 1 || ! inversion.containsOnly ("0123"))
            return std::nullopt;

        numeral.inversion = inversion.getIntValue();
        rest = rest.substring (0, slash);
    }

    if (rest.startsWithChar ('b'))
    {
        numeral.accidental = -1;
        rest = rest.substring (1);
    }
    else if (rest.startsWithChar ('#'))
    {
        numeral.accidental = 1;
        rest = rest.substring (1);
    }

    auto end = 0;

    // not user text: the letters of a Roman numeral, which a typed numeral is read by
    while (end < rest.length() && juce::String ("IVXivx").containsChar (rest[end]))
        ++end;

    const auto roman = rest.substring (0, end);
    const auto upper = roman == roman.toUpperCase(), lower = roman == roman.toLowerCase();

    if (roman.isEmpty() || upper == lower)
        return std::nullopt;

    const auto index = juce::StringArray (romans, 7).indexOf (roman.toLowerCase());

    if (index < 0)
        return std::nullopt;

    numeral.degree = index + 1;

    if (const auto type = readKind (rest.substring (end), upper))
        numeral.type = *type;
    else
        return std::nullopt;

    if (numeral.inversion >= (int) getChordIntervals (numeral.type).size())
        return std::nullopt;

    return numeral;
}

juce::String describeNumeral (const Numeral& numeral)
{
    const auto& kind = findKind (numeral.type);
    juce::String text (numeral.accidental < 0 ? "b" : numeral.accidental > 0 ? "#" : "");
    const juce::String roman (romans[(size_t) juce::jlimit (0, 6, numeral.degree - 1)]);
    text << (kind.minorThird ? roman : roman.toUpperCase());

    auto suffix = juce::String (kind.suffix);

    if (suffix.startsWithChar ('o'))
        suffix = degreeSign + suffix.substring (1);
    else if (suffix.startsWithChar ('0'))
        suffix = slashedO + suffix.substring (1);

    text << suffix;

    if (numeral.inversion > 0)
        text << "/" << numeral.inversion;

    return text;
}

int getRootIn (const Numeral& numeral, const Key& key)
{
    const auto steps = getScaleSteps (key.scale);
    return mod12 (key.root + steps[(size_t) juce::jlimit (0, 6, numeral.degree - 1)] + numeral.accidental);
}

std::vector<int> getPitchClassesIn (const Numeral& numeral, const Key& key)
{
    const auto root = getRootIn (numeral, key);
    std::vector<int> classes;

    for (const auto interval : getChordIntervals (numeral.type))
        classes.push_back (mod12 (root + interval));

    const auto inversion = (size_t) juce::jlimit (0, (int) classes.size() - 1, numeral.inversion);
    std::rotate (classes.begin(), classes.begin() + (std::ptrdiff_t) inversion, classes.end());
    return classes;
}

juce::String getChordNameIn (const Numeral& numeral, const Key& key)
{
    const auto& kind = findKind (numeral.type);
    // Spelled by letter (model/base/NoteValues.h): the root with the letter of its step of the scale, so that the leading
    // note of D harmonic minor is C#, not Db, from the key's root as its name spells it.
    const auto rootLetter = getKeyRootLetter (key) + juce::jlimit (1, 7, numeral.degree) - 1;
    auto name = spellWithLetter (rootLetter, getRootIn (numeral, key)) + kind.symbol;

    if (const auto letters = juce::String (kind.letters); numeral.inversion > 0 && numeral.inversion < letters.length())
        name << "/" << spellWithLetter (rootLetter + (letters[numeral.inversion] - '0'), getPitchClassesIn (numeral, key).front());

    return name;
}

juce::String getChordSymbol (ChordType type)
{
    return findKind (type).symbol;
}

Numeral toNumeral (int root, ChordType type, int inversion, const Key& key)
{
    const auto steps = getScaleSteps (key.scale);
    const auto above = mod12 (root - key.root);
    Numeral numeral;
    numeral.type = type;
    numeral.inversion = inversion;

    // On a step of the scale; else the step above, lowered; else the step below, raised.
    for (int pass = 0; pass < 3; ++pass)
    {
        const auto accidental = pass == 0 ? 0 : pass == 1 ? -1 : 1;

        for (size_t step = 0; step < steps.size(); ++step)
        {
            if (mod12 (steps[step] + accidental) == above)
            {
                numeral.degree = (int) step + 1;
                numeral.accidental = accidental;
                return numeral;
            }
        }
    }

    return numeral;
}

std::vector<Numeral> getDiatonicChords (const Key& key)
{
    const auto steps = getScaleSteps (key.scale);
    std::vector<Numeral> chords;

    for (int degree = 0; degree < 7; ++degree)
    {
        const auto third = mod12 (steps[(size_t) ((degree + 2) % 7)] - steps[(size_t) degree]);
        const auto fifth = mod12 (steps[(size_t) ((degree + 4) % 7)] - steps[(size_t) degree]);
        auto type = ChordType::major;

        if (third == 3)
            type = fifth == 6 ? ChordType::diminished : ChordType::minor;
        else if (fifth == 8)
            type = ChordType::augmented;

        chords.push_back ({ degree + 1, 0, type, 0 });
    }

    return chords;
}

bool hasMajorThird (const Key& key)
{
    return key.scale == Scale::major || key.scale == Scale::lydian || key.scale == Scale::mixolydian;
}

Key getKeyForProgression (const Key& songKey, Scale progressionScale)
{
    const auto progressionHasMajorThird = hasMajorThird ({ 0, progressionScale });

    if (progressionHasMajorThird == hasMajorThird (songKey))
        return { songKey.root, progressionScale };

    // The key with the song's key's notes: its parent major, or that major's relative minor, three semitones under it.
    const auto parent = getParentMajor (songKey);
    return { progressionHasMajorThird ? parent : mod12 (parent + 9), progressionScale };
}

juce::String getSavedChordTypeName (ChordType type)
{
    return findKind (type).savedName;
}

std::optional<ChordType> findChordType (const juce::String& savedName)
{
    for (const auto& kind : kinds)
        if (savedName == kind.savedName)
            return kind.type;

    return std::nullopt;
}

//==============================================================================
std::vector<NoteData> makePartNotes (const std::vector<PlacedChord>& chords, PartStyle style, BeatRange range, ClipID clip)
{
    std::vector<NoteData> notes;
    std::vector<int> previous; // the chord before, as voiced, so that the next moves little from it

    for (const auto& chord : chords)
    {
        const auto from = BeatPosition::max (chord.range.getStart(), range.getStart());
        const auto to = BeatPosition::min (chord.range.getEnd(), range.getEnd());

        if (to <= from)
            continue;

        const auto classes = getPitchClassesIn (chord.numeral, chord.key); // from the bass note up

        switch (style)
        {
            case PartStyle::sustainedTriads:
            case PartStyle::spreadChords:
            {
                const auto pitches =
                    style == PartStyle::spreadChords ? voiceSpread (chord, classes) : voiceClose (chord, classes, previous);

                for (const auto pitch : pitches)
                    addNote (notes, clip, pitch, from, to, 88);

                previous = pitches;
                break;
            }

            case PartStyle::offbeatStabs:
            {
                const auto pitches = voiceClose (chord, classes, previous);

                playSteps (chord.range.getStart(), from, to, 1.0, 0.5, 0.25,
                           [&] (int, BeatPosition noteStart, BeatPosition noteEnd)
                           {
                               for (const auto pitch : pitches)
                                   addNote (notes, clip, pitch, noteStart, noteEnd, 96);
                           });

                previous = pitches;
                break;
            }

            case PartStyle::bassRoots:
            default:
                // The chord's lowest note (its root, or the bass note of an inversion), from C2 up an octave.
                addNote (notes, clip, lowestBassNote + classes.front(), from, to, 100);
                break;
        }
    }

    if (style == PartStyle::bassRoots)
        keepBassSteps (notes);

    return notes;
}
} // namespace phazite
