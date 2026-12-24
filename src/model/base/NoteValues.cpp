// SPDX-License-Identifier: AGPL-3.0-or-later
#include "NoteValues.h"
#include "Numbers.h"

#include <PhaziteText/model-notes.h>
#include <PhaziteText/units.h>
#include <juce_audio_basics/juce_audio_basics.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <numeric>
#include <optional>
#include <tuple>
#include <utility>
#include <vector>

namespace phazite
{
namespace words = ::phazite::text::model::notes;

namespace units = ::phazite::text::units;

namespace
{
    // The scales Phazite offers, in the order its menus show them: the names projects save them by and menus show, and the
    // semitones of their notes above the root.
    struct SavedScale
    {
        Scale scale;
        const char* name;
        text::Text shownName;
        std::array<int, 7> steps;
    };

    // clang-format off
    constexpr SavedScale savedScales[] = {
        { Scale::major,         "major",         words::scales::majorScale,    { 0, 2, 4, 5, 7, 9, 11 } },
        { Scale::minor,         "minor",         words::scales::minorScale,    { 0, 2, 3, 5, 7, 8, 10 } },
        { Scale::dorian,        "dorian",        words::scales::dorian,        { 0, 2, 3, 5, 7, 9, 10 } },
        { Scale::phrygian,      "phrygian",      words::scales::phrygian,      { 0, 1, 3, 5, 7, 8, 10 } },
        { Scale::lydian,        "lydian",        words::scales::lydian,        { 0, 2, 4, 6, 7, 9, 11 } },
        { Scale::mixolydian,    "mixolydian",    words::scales::mixolydian,    { 0, 2, 4, 5, 7, 9, 10 } },
        { Scale::locrian,       "locrian",       words::scales::locrian,       { 0, 1, 3, 5, 6, 8, 10 } },
        { Scale::harmonicMinor, "harmonicMinor", words::scales::harmonicMinor, { 0, 2, 3, 5, 7, 8, 11 } },
        { Scale::melodicMinor,  "melodicMinor",  words::scales::melodicMinor,  { 0, 2, 3, 5, 7, 9, 11 } }
    };
    // clang-format on

    const SavedScale& findSavedScale (Scale scale)
    {
        for (const auto& saved : savedScales)
            if (saved.scale == scale)
                return saved;

        return savedScales[0];
    }

    // The chords the piano roll stamps, with their notes' semitones above the root.
    struct ChordStamp
    {
        ChordType type;
        std::vector<int> intervals;
        text::Text name;
    };

    namespace stamps = words::chordStamps;

    // clang-format off
    const ChordStamp chords[] = { { ChordType::major,                 { 0, 4, 7 },          stamps::majorTriad },
                                  { ChordType::minor,                 { 0, 3, 7 },          stamps::minorTriad },
                                  { ChordType::dominantSeventh,       { 0, 4, 7, 10 },      stamps::dominantSeventh },
                                  { ChordType::majorSeventh,          { 0, 4, 7, 11 },      stamps::majorSeventh },
                                  { ChordType::minorSeventh,          { 0, 3, 7, 10 },      stamps::minorSeventh },
                                  { ChordType::suspendedSecond,       { 0, 2, 7 },          stamps::suspendedSecond },
                                  { ChordType::suspendedFourth,       { 0, 5, 7 },          stamps::suspendedFourth },
                                  { ChordType::diminished,            { 0, 3, 6 },          stamps::diminished },
                                  { ChordType::augmented,             { 0, 4, 8 },          stamps::augmented },
                                  { ChordType::majorSixth,            { 0, 4, 7, 9 },       stamps::majorSixth },
                                  { ChordType::minorSixth,            { 0, 3, 7, 9 },       stamps::minorSixth },
                                  { ChordType::dominantNinth,         { 0, 4, 7, 10, 14 },  stamps::dominantNinth },
                                  { ChordType::majorNinth,            { 0, 4, 7, 11, 14 },  stamps::majorNinth },
                                  { ChordType::power,                 { 0, 7 },             stamps::power },
                                  { ChordType::halfDiminishedSeventh, { 0, 3, 6, 10 },      stamps::halfDiminishedSeventh },
                                  { ChordType::diminishedSeventh,     { 0, 3, 6, 9 },       stamps::diminishedSeventh },
                                  { ChordType::minorNinth,            { 0, 3, 7, 10, 14 },  stamps::minorNinth } };
    // clang-format on

    constexpr int maxPiecesPerNote = 256; // chopping into tinier pieces than this makes no musical sense

    // Notes of one clip that start this close together are a chord (NoteValues.h).
    constexpr double chordTolerance = 1.0 / 128.0;

    // The indices of the chords' notes: the notes of each clip that start together, each chord's from its lowest note up,
    // the chords in the order they start. A note alone is a chord of one.
    std::vector<std::vector<size_t>> findChords (const std::vector<NoteData>& notes)
    {
        std::vector<size_t> order;

        for (size_t i = 0; i < notes.size(); ++i)
            order.push_back (i);

        std::stable_sort (order.begin(), order.end(),
                          [&notes] (size_t a, size_t b)
                          {
                              const auto& first = notes[a];
                              const auto& second = notes[b];

                              if (first.clip != second.clip)
                                  return first.clip.getRaw() < second.clip.getRaw();

                              return first.start < second.start;
                          });

        std::vector<std::vector<size_t>> groups;

        for (const auto index : order)
        {
            const auto& note = notes[index];

            if (groups.empty() || notes[groups.back().front()].clip != note.clip
                || (note.start - notes[groups.back().front()].start).inBeats() > chordTolerance)
                groups.emplace_back();

            groups.back().push_back (index);
        }

        for (auto& chord : groups)
            std::stable_sort (chord.begin(), chord.end(), [&notes] (size_t a, size_t b) { return notes[a].pitch < notes[b].pitch; });

        return groups;
    }

    // Where a chord starts: its earliest note's start.
    BeatPosition getChordStart (const std::vector<NoteData>& notes, const std::vector<size_t>& chord)
    {
        auto start = notes[chord.front()].start;

        for (const auto index : chord)
            start = BeatPosition::min (start, notes[index].start);

        return start;
    }

    // Integer division and remainder that round down, so that they also work below 0.
    int floorDivide (int a, int b)
    {
        return a >= 0 ? a / b : -((-a + b - 1) / b);
    }

    int floorModulo (int a, int b)
    {
        return a - b * floorDivide (a, b);
    }
} // namespace

BeatDuration getMinimumNoteLength()
{
    return BeatDuration::fromBeats (1.0 / 64.0);
}

int clampPitch (int pitch)
{
    return juce::jlimit (0, 127, pitch);
}

bool canSplitNote (const NoteData& note, BeatPosition beat)
{
    return beat > note.start + getMinimumNoteLength() && beat < note.getEnd() - getMinimumNoteLength();
}

juce::String getControllerName (int number)
{
    // The names players know, where JUCE's are old or long ("Modulation Wheel (coarse)", "Hold Pedal (on/off)").
    switch (number)
    {
        case 1:
            return words::lanes::modWheel;
        case 7:
            return words::lanes::volume;
        case 10:
            return words::lanes::pan;
        case 11:
            return words::lanes::expression;
        case 64:
            return words::lanes::sustainPedal;
        case 66:
            return words::lanes::sostenutoPedal;
        default:
            break;
    }

    // JUCE's otherwise: a coarse value and a switch named for what they control alone, a fine one so ("Breath controller
    // Fine"), and the sound controllers without the word every one of them has ("Brightness", not "Sound Brightness").
    const auto* text = juce::MidiMessage::getControllerName (number);

    if (text == nullptr)
        return {};

    // Shown, but JUCE's English controller names (MidiMessage::getControllerName()) as they come, only tidied: until the
    // table names the controllers itself, they read in English in every language.
    // not user text: JUCE's English controller names
    auto name = juce::String (text).replace (" (coarse)", {}).replace (" (on/off)", {}).replace (" (fine)", " Fine");

    if (name.startsWith ("Sound ") && ! name.startsWith ("Sound Control"))
        name = name.fromFirstOccurrenceOf ("Sound ", false, false); // not user text: JUCE's English controller names, as above

    return name;
}

juce::String ControlLane::getShortName() const
{
    switch (kind)
    {
        case ControlKind::controller:
        {
            const auto name = getControllerName (number);
            return name.isNotEmpty() ? name : juce::String (words::lanes::controllerNumbered (number));
        }
        case ControlKind::pitchWheel:
            return words::lanes::pitchBend;
        case ControlKind::channelPressure:
            return words::lanes::channelPressure;
        case ControlKind::aftertouch:
            return words::lanes::notePressure;
        case ControlKind::programChange:
            return words::lanes::programChange;
    }

    return {};
}

juce::String ControlLane::getName() const
{
    auto name = getShortName();

    if (kind == ControlKind::controller && getControllerName (number).isNotEmpty())
        name = words::lanes::withNumber (name, number);

    if (channel != 1)
        name = words::lanes::onChannel (name, channel);

    return name;
}

int ControlLane::getHighestValue() const noexcept
{
    return phazite::getHighestValue (kind);
}

int ControlLane::getRest() const noexcept
{
    return kind == ControlKind::pitchWheel ? 8192 : 0;
}

bool ControlLane::canDraw() const noexcept
{
    return kind != ControlKind::aftertouch;
}

juce::String ControlLane::describeValue (int value) const
{
    value = juce::jlimit (0, getHighestValue(), value);

    switch (kind)
    {
        case ControlKind::pitchWheel:
            return words::lanes::reading (getShortName(),
                                          units::percent (juce::jlimit (-100, 100, juce::roundToInt ((value - 8192) * 100.0 / 8192.0))));
        case ControlKind::programChange:
            return words::lanes::program (value + 1);
        case ControlKind::controller:
        case ControlKind::channelPressure:
        case ControlKind::aftertouch:
            break;
    }

    return words::lanes::reading (getShortName(), value);
}

bool operator< (const ControlLane& a, const ControlLane& b) noexcept
{
    return std::tuple (a.channel, static_cast<int> (a.kind), a.number) < std::tuple (b.channel, static_cast<int> (b.kind), b.number);
}

ControlLane makeControlLane (ControlKind kind, int number, int channel)
{
    return { kind, kind == ControlKind::controller ? juce::jlimit (0, 127, number) : 0, juce::jlimit (1, 16, channel) };
}

std::vector<ControlLane> getUsualControlLanes()
{
    return { { ControlKind::pitchWheel, 0, 1 },      { ControlKind::controller, 1, 1 },   { ControlKind::controller, 64, 1 },
             { ControlKind::controller, 11, 1 },     { ControlKind::controller, 7, 1 },   { ControlKind::controller, 10, 1 },
             { ControlKind::channelPressure, 0, 1 }, { ControlKind::programChange, 0, 1 } };
}

BeatDuration getShortestControlGap()
{
    return BeatDuration::fromBeats (1.0 / 64.0);
}

std::vector<ControlPoint> makeControlRamp (const ControlLane& lane, BeatPosition from, int fromValue, BeatPosition to, int toValue)
{
    if (to < from)
    {
        std::swap (from, to);
        std::swap (fromValue, toValue);
    }

    fromValue = juce::jlimit (0, lane.getHighestValue(), fromValue);
    toValue = juce::jlimit (0, lane.getHighestValue(), toValue);
    std::vector<ControlPoint> points;

    const auto add = [&points] (BeatPosition beat, int value)
    {
        if (points.empty() || points.back().value != value)
            points.push_back ({ {}, beat, value, 0 });
    };

    // A value at each gap from its start, the last a gap or more before its end, then the end's: none closer than a gap.
    const auto length = (to - from).inBeats();
    const auto gap = getShortestControlGap().inBeats();
    const auto steps = length > 0.0 ? (int) std::floor (length / gap + 1.0e-9) : 0;

    for (int i = 0; i < steps; ++i)
        add (from + BeatDuration::fromBeats (i * gap), juce::roundToInt (fromValue + (toValue - fromValue) * (i * gap / length)));

    add (to, toValue);
    return points;
}

//==============================================================================
std::vector<NoteData> quantize (std::vector<NoteData> notes, const QuantizeSettings& settings)
{
    const auto& grid = settings.grid;
    const auto strength = (double) juce::jlimit (0.0f, 1.0f, settings.strength);
    const auto swing = (double) juce::jlimit (0.0f, 1.0f, settings.swing);

    // Every other line late by up to a third of a step, counted from where its time signature starts: at full swing, the second
    // of each pair of steps lands two-thirds of the way through the pair, as in a triplet.
    const auto swung = [&grid, swing] (BeatPosition line)
    {
        const auto isLate = grid.getLineNumber (line) % 2 != 0;
        return line.inBeats() + (isLate ? swing * grid.getStepLengthAt (line).inBeats() / 3.0 : 0.0);
    };

    // The nearer of the lines either side of it, as they are swung.
    const auto quantizeBeat = [&grid, &swung, strength] (double beat)
    {
        const auto lineBefore = grid.snapDown (BeatPosition::fromBeats (beat));
        const auto before = swung (lineBefore), after = swung (grid.getNextLine (lineBefore));
        const auto target = std::abs (after - beat) <= std::abs (before - beat) ? after : before;
        return std::max (0.0, beat + (target - beat) * strength);
    };

    for (auto& note : notes)
    {
        const auto end = note.getEnd().inBeats();
        note.start = BeatPosition::fromBeats (quantizeBeat (note.start.inBeats()));

        if (settings.ends)
            note.length = BeatDuration::max (getMinimumNoteLength(), BeatDuration::fromBeats (quantizeBeat (end) - note.start.inBeats()));
    }

    return notes;
}

std::vector<NoteData> legato (std::vector<NoteData> notes, double gapBeats)
{
    // The starts in each clip, in order; a note lasts until the next start after its own.
    std::map<ClipID, std::vector<double>> starts;

    for (const auto& note : notes)
        starts[note.clip].push_back (note.start.inBeats());

    for (auto& [clip, beats] : starts)
        std::sort (beats.begin(), beats.end());

    for (auto& note : notes)
    {
        const auto& clipStarts = starts[note.clip];
        const auto next = std::upper_bound (clipStarts.begin(), clipStarts.end(), note.start.inBeats() + 1.0e-6);

        if (next != clipStarts.end())
            note.length = BeatDuration::max (getMinimumNoteLength(), BeatDuration::fromBeats (*next - note.start.inBeats() - gapBeats));
    }

    return notes;
}

std::vector<NoteData> chop (std::vector<NoteData> notes, double pieceBeats)
{
    if (pieceBeats <= getMinimumNoteLength().inBeats() / 2.0)
        return notes;

    std::vector<NoteData> pieces;

    for (const auto& note : notes)
    {
        const auto length = note.length.inBeats();
        auto offset = 0.0;

        for (int i = 0; offset < length - 1.0e-6 && i < maxPiecesPerNote; ++i, offset += pieceBeats)
        {
            auto piece = note; // the first piece replaces the note (replaceNotes() keeps its ID), and the rest are new
            piece.start = note.start + BeatDuration::fromBeats (offset);

            // The last there may be holds the rest of a note too long for that many, which would be lost.
            const auto last = i == maxPiecesPerNote - 1;
            piece.length = BeatDuration::fromBeats (last ? length - offset : std::min (pieceBeats, length - offset));
            pieces.push_back (piece);
        }
    }

    return pieces;
}

std::vector<NoteData> strum (std::vector<NoteData> notes, const StrumSettings& settings)
{
    const auto step = BeatDuration::fromBeats (std::max (0.0, settings.stepBeats));

    for (auto chord : findChords (notes))
    {
        if (chord.size() < 2)
            continue;

        if (settings.down)
            std::reverse (chord.begin(), chord.end());

        // Each note starts a step after the one before it, and ends where it did, so that the chord still ends together.
        const auto chordStart = getChordStart (notes, chord);

        for (size_t i = 0; i < chord.size(); ++i)
        {
            auto& note = notes[chord[i]];
            const auto end = note.getEnd();
            note.start = BeatPosition::min (chordStart + step * (double) i, end - getMinimumNoteLength());
            note.length = end - note.start;
        }
    }

    return notes;
}

std::vector<NoteData> humanize (std::vector<NoteData> notes, const HumanizeSettings& settings)
{
    // Two draws for each note whatever the amounts, so that changing one amount keeps what the other does.
    juce::Random random (settings.seed);
    const auto timing = std::max (0.0, settings.timingBeats);
    const auto velocity = std::max (0, settings.velocity);

    for (auto& note : notes)
    {
        const auto timingDraw = random.nextDouble() * 2.0 - 1.0;
        const auto velocityDraw = random.nextDouble() * 2.0 - 1.0;
        note.start = BeatPosition::fromBeats (std::max (0.0, note.start.inBeats() + timing * timingDraw));
        note.velocity = juce::jlimit (1, 127, note.velocity + juce::roundToInt (velocity * velocityDraw));
    }

    return notes;
}

std::vector<NoteData> arpeggiate (std::vector<NoteData> notes, const ArpeggioSettings& settings)
{
    const auto step = settings.stepBeats;

    if (step <= getMinimumNoteLength().inBeats() / 2.0)
        return notes;

    const auto gate = (double) juce::jlimit (0.1f, 1.0f, settings.gate);
    std::vector<NoteData> result;

    for (const auto& chord : findChords (notes))
    {
        if (chord.size() < 2)
        {
            result.push_back (notes[chord.front()]);
            continue;
        }

        // The order the chord's notes play in: indices into the chord, which goes from its lowest note up.
        std::vector<size_t> order;

        for (size_t i = 0; i < chord.size(); ++i)
            order.push_back (i);

        if (settings.order == ArpeggioOrder::down)
            std::reverse (order.begin(), order.end());

        if (settings.order == ArpeggioOrder::upAndDown)
            for (auto i = chord.size() - 2; i > 0; --i)
                order.push_back (i);

        // A note at each step for as long as the chord lasts, each a piece of the note it plays: the first piece of each
        // note replaces it (replaceNotes() keeps its ID), and the rest are new.
        const auto chordStart = getChordStart (notes, chord);
        auto chordEnd = notes[chord.front()].getEnd();

        for (const auto index : chord)
            chordEnd = BeatPosition::max (chordEnd, notes[index].getEnd());

        const auto maxSteps = maxPiecesPerNote * (int) chord.size();

        for (int i = 0; i < maxSteps; ++i)
        {
            const auto start = chordStart + BeatDuration::fromBeats (step * i);

            if ((chordEnd - start).inBeats() < 1.0e-6)
                break;

            // The last step there may be holds the rest of a chord too long for that many, which would be lost.
            auto piece = notes[chord[order[(size_t) i % order.size()]]];
            piece.start = start;
            piece.length = i == maxSteps - 1
                               ? BeatDuration::max (getMinimumNoteLength(), chordEnd - start)
                               : BeatDuration::max (getMinimumNoteLength(),
                                                    BeatDuration::min (BeatDuration::fromBeats (step * gate), chordEnd - start));
            result.push_back (piece);
        }
    }

    return result;
}

juce::String describeNoteLength (BeatDuration length)
{
    const auto beats = length.inBeats();
    const auto trimmed = [] (double value, int decimals)
    { return juce::String (value, decimals).trimCharactersAtEnd ("0").trimCharactersAtEnd ("."); };

    // A part of a beat, as the grid names its steps ("1/4 beat"), if it is one; then whole beats, then decimals.
    if (beats < 1.0 - 1.0e-9)
    {
        for (const auto parts : { 2, 3, 4, 6, 8, 12, 16, 24, 32, 48, 64 })
        {
            const auto count = beats * parts;

            if (const auto whole = juce::roundToInt (count); whole > 0 && std::abs (count - whole) < 1.0e-6)
            {
                const auto divisor = std::gcd (whole, parts);
                return units::beats::fraction (whole / divisor, parts / divisor);
            }
        }

        return units::beats::partOfOne (trimmed (beats, 3));
    }

    if (const auto whole = roundToNearestInt (beats); std::abs (beats - whole) < 1.0e-6)
        return units::beats::whole (whole);

    return units::beats::decimal (trimmed (beats, 2));
}

//==============================================================================
juce::String getScaleName (Scale scale)
{
    return findSavedScale (scale).shownName;
}

juce::String describeKey (const Key& key)
{
    return spellWithLetter (getKeyRootLetter (key), key.root) + " " + getScaleName (key.scale).toLowerCase();
}

int getParentMajor (const Key& key)
{
    switch (key.scale)
    {
        case Scale::major:
            return floorModulo (key.root, 12);
        case Scale::dorian:
            return floorModulo (key.root - 2, 12);
        case Scale::phrygian:
            return floorModulo (key.root - 4, 12);
        case Scale::lydian:
            return floorModulo (key.root - 5, 12);
        case Scale::mixolydian:
            return floorModulo (key.root - 7, 12);
        case Scale::locrian:
            return floorModulo (key.root - 11, 12);
        case Scale::minor:
        case Scale::harmonicMinor:
        case Scale::melodicMinor:
        default:
            return floorModulo (key.root + 3, 12);
    }
}

namespace
{
    // Shown, as the letters of the notes' names, but the same English letters as JUCE's note names
    // (MidiMessage::getMidiNoteName(), which every other note name comes from) and as typed notes are read by: they move
    // into the table with those, never alone.
    // not user text: JUCE's English note letters
    constexpr const char* letterNames = "CDEFGAB";
    constexpr int letterPitches[] = { 0, 2, 4, 5, 7, 9, 11 };
} // namespace

int getKeyRootLetter (const Key& key)
{
    const auto parent = getParentMajor (key);
    const auto flats = parent == 5 || parent == 10 || parent == 3 || parent == 8 || parent == 1;
    constexpr int sharpLetters[] = { 0, 0, 1, 1, 2, 3, 3, 4, 4, 5, 5, 6 }; // C C# D D# E F F# G G# A A# B
    constexpr int flatLetters[] = { 0, 1, 1, 2, 2, 3, 4, 4, 5, 5, 6, 6 };  // C Db D Eb E F Gb G Ab A Bb B
    return (flats ? flatLetters : sharpLetters)[floorModulo (key.root, 12)];
}

juce::String spellWithLetter (int letter, int pitchClass)
{
    letter = floorModulo (letter, 7);
    auto difference = floorModulo (pitchClass - letterPitches[letter], 12);

    if (difference > 6)
        difference -= 12;

    auto name = juce::String::charToString ((juce::juce_wchar) letterNames[letter]);
    name << juce::String::repeatedString (difference > 0 ? "#" : "b", std::abs (difference));
    return name;
}

std::vector<int> getScaleSteps (Scale scale)
{
    const auto& steps = findSavedScale (scale).steps;
    return { steps.begin(), steps.end() };
}

bool isInKey (int pitch, const Key& key)
{
    const auto steps = getScaleSteps (key.scale);
    return std::find (steps.begin(), steps.end(), floorModulo (pitch - key.root, 12)) != steps.end();
}

const std::vector<Scale>& getKeyScales()
{
    static const auto scales = []
    {
        std::vector<Scale> all;

        for (const auto& saved : savedScales)
            all.push_back (saved.scale);

        return all;
    }();

    return scales;
}

juce::String getSavedScaleName (Scale scale)
{
    return findSavedScale (scale).name;
}

std::optional<Scale> findScale (const juce::String& savedName)
{
    for (const auto& saved : savedScales)
        if (savedName == saved.name)
            return saved.scale;

    return std::nullopt;
}

int snapToKey (int pitch, const Key& key)
{
    for (int distance = 0; distance < 12; ++distance)
    {
        if (isInKey (pitch - distance, key))
            return pitch - distance;

        if (isInKey (pitch + distance, key))
            return pitch + distance;
    }

    return pitch;
}

std::vector<NoteData> transpose (std::vector<NoteData> notes, int steps, const std::optional<Key>& diatonicIn)
{
    for (auto& note : notes)
    {
        if (! diatonicIn.has_value())
        {
            note.pitch = clampPitch (note.pitch + steps);
            continue;
        }

        // Count scale steps: from the note's degree, octaves wrap around the scale.
        const auto& key = *diatonicIn;
        const auto scale = getScaleSteps (key.scale);
        const auto size = (int) scale.size();
        const auto inKey = snapToKey (note.pitch, key);
        const auto fromRoot = inKey - key.root;
        const auto degree = (int) (std::find (scale.begin(), scale.end(), floorModulo (fromRoot, 12)) - scale.begin());
        const auto target = degree + steps;
        const auto octave = floorDivide (fromRoot, 12) + floorDivide (target, size);
        note.pitch = clampPitch (key.root + 12 * octave + scale[(size_t) floorModulo (target, size)]);
    }

    return notes;
}

//==============================================================================
const std::vector<ChordShape>& getChordShapes()
{
    static const auto shapes = []
    {
        std::vector<ChordShape> all;

        for (const auto& chord : chords)
            all.push_back ({ juce::String (chord.name), chord.type });

        return all;
    }();

    return shapes;
}

std::vector<int> getChordIntervals (ChordType type)
{
    for (const auto& chord : chords)
        if (chord.type == type)
            return chord.intervals;

    return { 0, 4, 7 };
}

std::vector<int> getChordPitches (int root, ChordType type)
{
    std::vector<int> pitches;

    for (const auto step : getChordIntervals (type))
        if (juce::isPositiveAndBelow (root + step, 128))
            pitches.push_back (root + step);

    return pitches;
}

//==============================================================================
juce::String getDrumName (int note)
{
    // Producers' names for the drums used most, and General MIDI's for the rest.
    struct Name
    {
        int note;
        text::Text name;
    };

    static constexpr Name shortNames[] = { { 35, words::drums::kick2 },     { 36, words::drums::kick },     { 37, words::drums::rim },
                                           { 38, words::drums::snare },     { 39, words::drums::clap },     { 40, words::drums::snare2 },
                                           { 42, words::drums::closedHat }, { 44, words::drums::pedalHat }, { 46, words::drums::openHat },
                                           { 49, words::drums::crash },     { 51, words::drums::ride } };

    for (const auto& entry : shortNames)
        if (entry.note == note)
            return entry.name;

    if (note >= 35 && note <= 81)
        return juce::MidiMessage::getRhythmInstrumentName (note);

    return juce::MidiMessage::getMidiNoteName (note, true, true, 4);
}
} // namespace phazite
