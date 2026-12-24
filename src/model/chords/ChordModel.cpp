// SPDX-License-Identifier: AGPL-3.0-or-later
#include "ChordModel.h"
#include "Progressions.h"
#include "internal/Chords.h"
#include "model/arrangement/internal/Clips.h"
#include "model/arrangement/internal/Sections.h"
#include "model/commands/internal/Undo.h"
#include "model/project/ProjectContext.h"
#include "model/project/internal/ProjectContext.h"
#include "model/transport/internal/Tempo.h"

#include <PhaziteText/model-chords.h>
#include <juce_audio_basics/juce_audio_basics.h>

#include <cmath>

namespace phazite
{
namespace words = ::phazite::text::model::chords;

namespace
{
    constexpr double tiny = 1.0e-6;

    LaneChord toLaneChord (const PlacedChord& chord)
    {
        return { chord.range, chord.numeral, chord.key, getChordNameIn (chord.numeral, chord.key),
                 getPitchClassesIn (chord.numeral, chord.key) };
    }

    // Runs a change of the lane as an undo step of its own.
    template <typename Change>
    void editLane (ProjectContext& context, text::Text stepName, Change&& change)
    {
        if (auto* song = findSong (context))
        {
            const UndoStep step (*song, stepName);
            change (*song);
        }
    }

    // Whether a chord starts at a beat, and another beat is elsewhere.
    bool canMoveChord (const ProjectContext& context, BeatPosition start, BeatPosition newStart)
    {
        const auto* song = findSong (context);
        return song != nullptr && hasLaneChordAt (*song, start) && std::abs ((newStart - start).inBeats()) > tiny;
    }

    void addChoice (std::vector<Numeral>& choices, const Numeral& numeral, const Key& key)
    {
        // Each chord once, however it is written.
        const auto root = getRootIn (numeral, key);

        for (const auto& choice : choices)
            if (getRootIn (choice, key) == root && choice.type == numeral.type)
                return;

        choices.push_back (numeral);
    }

    Numeral makeNumeral (int degree, int accidental, ChordType type)
    {
        return { degree, accidental, type, 0 };
    }
} // namespace

//==============================================================================
std::vector<LaneChord> getLaneChords (const ProjectContext& context)
{
    std::vector<LaneChord> chords;

    if (auto* song = findSong (context))
        for (const auto& chord : getLaneChords (*song))
            chords.push_back (toLaneChord (chord));

    return chords;
}

std::optional<LaneChord> getLaneChordAt (const ProjectContext& context, BeatPosition where)
{
    for (const auto& chord : getLaneChords (context))
        if (chord.range.contains (where))
            return chord;

    return std::nullopt;
}

bool hasLaneChords (const ProjectContext& context)
{
    auto* song = findSong (context);
    return song != nullptr && ! getLaneChords (*song).empty();
}

std::vector<LaneKeyChange> getLaneKeyChanges (const ProjectContext& context)
{
    std::vector<LaneKeyChange> changes;

    if (auto* song = findSong (context))
        for (const auto& key : getLaneKeys (*song))
            changes.push_back ({ key.start, key.key });
    else
        changes.push_back ({});

    return changes;
}

Key getLaneKeyAt (const ProjectContext& context, BeatPosition where)
{
    auto* song = findSong (context);
    return song != nullptr ? getLaneKeyAt (*song, where) : Key {};
}

//==============================================================================
void applyProgression (ProjectContext& context, const Progression& progression, BeatRange range)
{
    if (range.isEmpty())
        return;

    editLane (context, words::steps::applyChordProgression, [&] (Song& song) { putProgression (song, progression, range); });
}

void addLaneChord (ProjectContext& context, BeatRange range, const Numeral& numeral)
{
    if (range.isEmpty())
        return;

    editLane (context, words::steps::addChord, [&] (Song& song) { putLaneChord (song, range, numeral); });
}

void changeLaneChord (ProjectContext& context, BeatPosition chordStart, const Numeral& numeral)
{
    if (auto* played = findSong (context); played != nullptr && hasLaneChordAt (*played, chordStart))
        editLane (context, words::steps::changeChord, [&] (Song& song) { setLaneChordNumeral (song, chordStart, numeral); });
}

void deleteLaneChord (ProjectContext& context, BeatPosition chordStart)
{
    if (auto* played = findSong (context); played != nullptr && hasLaneChordAt (*played, chordStart))
        editLane (context, words::steps::deleteChord, [&] (Song& song) { removeLaneChord (song, chordStart); });
}

void deleteAllLaneChords (ProjectContext& context)
{
    if (! hasLaneChords (context))
        return;

    editLane (context, words::steps::deleteAllChords,
              [] (Song& song)
              {
                  for (const auto& chord : getLaneChords (song))
                      removeLaneChord (song, chord.range.getStart());

                  for (const auto& key : getLaneKeys (song))
                      if (key.start > BeatPosition())
                          removeLaneKeyChange (song, key.start);
              });
}

void setLaneChordEnd (ProjectContext& context, BeatPosition chordStart, BeatPosition end)
{
    if (auto* played = findSong (context);
        played != nullptr && hasLaneChordAt (*played, chordStart) && end > chordStart + BeatDuration::fromBeats (tiny))
        editLane (context, words::steps::changeChordLength, [&] (Song& song) { setLaneChordEnd (song, chordStart, end); });
}

void moveLaneChord (ProjectContext& context, BeatPosition chordStart, BeatPosition newStart)
{
    if (canMoveChord (context, chordStart, newStart))
        editLane (context, words::steps::moveChord, [&] (Song& song) { moveLaneChord (song, chordStart, newStart); });
}

void copyLaneChord (ProjectContext& context, BeatPosition chordStart, BeatPosition newStart)
{
    if (canMoveChord (context, chordStart, newStart))
        editLane (context, words::steps::copyChord, [&] (Song& song) { moveLaneChord (song, chordStart, newStart, true); });
}

void setLaneKey (ProjectContext& context, BeatPosition from, const Key& key)
{
    editLane (context, words::steps::changeKey, [&] (Song& song) { setLaneKey (song, from, key); });
}

void removeLaneKeyChange (ProjectContext& context, BeatPosition at)
{
    if (at > BeatPosition::fromBeats (1.0e-4))
        editLane (context, words::steps::deleteKeyChange, [&] (Song& song) { removeLaneKeyChange (song, at); });
}

std::vector<Numeral> getChordChoices (const ProjectContext& context, BeatPosition where)
{
    const auto key = getLaneKeyAt (context, where);
    auto choices = getDiatonicChords (key);

    if (hasMajorThird (key))
    {
        // Borrowed from the parallel minor, then the dominants of ii, iii, V and vi.
        for (const auto& numeral :
             { makeNumeral (4, 0, ChordType::minor), makeNumeral (7, -1, ChordType::major), makeNumeral (6, -1, ChordType::major),
               makeNumeral (3, -1, ChordType::major), makeNumeral (6, 0, ChordType::major), makeNumeral (7, 0, ChordType::major),
               makeNumeral (2, 0, ChordType::major), makeNumeral (3, 0, ChordType::major) })
            addChoice (choices, numeral, key);
    }
    else
    {
        // Borrowed from the parallel major and the harmonic minor, and the chord a semitone above the root.
        for (const auto& numeral : { makeNumeral (5, 0, ChordType::major), makeNumeral (4, 0, ChordType::major),
                                     makeNumeral (1, 0, ChordType::major), makeNumeral (2, -1, ChordType::major) })
            addChoice (choices, numeral, key);
    }

    return choices;
}

//==============================================================================
std::optional<BeatRange> getSelectedSectionsRange (const ProjectContext& context)
{
    if (findSong (context) == nullptr)
        return std::nullopt;

    const auto sections = getSelectedSections (getSelection (context));

    if (sections.empty())
        return std::nullopt;

    return getSectionsRange (sections);
}

std::optional<BeatRange> getSelectedTimeRange (const ProjectContext& context)
{
    const auto& range = context.getSongRange();

    if (findSong (context) == nullptr || range.isEmpty())
        return std::nullopt;

    return range.getRange();
}

std::optional<BeatRange> getWholeSongRange (const ProjectContext& context)
{
    auto* song = findSong (context);

    if (song == nullptr)
        return std::nullopt;

    const auto end = BeatPosition::max (getClipsEnd (*song), getSectionsEnd (*song));

    if (end <= BeatPosition::fromBeats (tiny))
        return std::nullopt;

    return BeatRange (BeatPosition(), end);
}

BeatDuration getProgressionLength (const ProjectContext& context, const Progression& progression, BeatPosition from)
{
    auto* song = findSong (context);
    auto count = 0.0;

    for (const auto& chord : progression.chords)
        count += chord.bars;

    return (song != nullptr ? getBars (*song) : Bars()).getPlaceAfter (from, count) - from;
}

//==============================================================================
bool writeProgressionPreview (const ProjectContext& context, const Progression& progression, BeatPosition from, const juce::File& file)
{
    // The chords as they would go into the song from the beat, held, with their roots under them.
    std::vector<PlacedChord> chords;
    const auto key = getLaneKeyAt (context, from);
    const auto progressionKey = getKeyForProgression (key, progression.scale);
    auto* song = findSong (context);
    const auto bars = song != nullptr ? getBars (*song) : Bars();
    auto beat = BeatPosition();
    auto count = 0.0;

    for (const auto& chord : progression.chords)
    {
        // One that a time signature's change leaves no room for, the bar before it short, goes, as putProgression() lets it go.
        count += chord.bars;
        const auto end = BeatPosition() + (bars.getPlaceAfter (from, count) - from);

        if (beat < end)
            chords.push_back ({ { beat, end }, chord.numeral, progressionKey });

        beat = end;
    }

    const auto range = BeatRange (BeatPosition(), beat);
    auto notes = makePartNotes (chords, PartStyle::sustainedTriads, range, {});

    for (const auto& note : makePartNotes (chords, PartStyle::bassRoots, range, {}))
        notes.push_back (note);

    constexpr int ticksPerBeat = 960;
    juce::MidiMessageSequence sequence;

    for (const auto& note : notes)
    {
        sequence.addEvent (juce::MidiMessage::noteOn (1, note.pitch, (juce::uint8) note.velocity), note.start.inBeats() * ticksPerBeat);
        sequence.addEvent (juce::MidiMessage::noteOff (1, note.pitch), note.getEnd().inBeats() * ticksPerBeat);
    }

    sequence.addEvent (juce::MidiMessage::endOfTrack(), range.getEnd().inBeats() * ticksPerBeat);
    sequence.updateMatchedPairs();

    juce::MidiFile midi;
    midi.setTicksPerQuarterNote (ticksPerBeat);
    midi.addTrack (sequence);

    file.deleteFile();
    juce::FileOutputStream stream (file);
    return stream.openedOk() && midi.writeTo (stream);
}
} // namespace phazite
