// SPDX-License-Identifier: AGPL-3.0-or-later
#include "internal/Tempo.h"
#include "model/arrangement/internal/AudioClips.h"
#include "model/arrangement/internal/Clips.h"
#include "model/base/internal/Schema.h"
#include "model/base/internal/SongOwnValue.h"
#include "model/base/internal/SongText.h"
#include "model/base/internal/SongValues.h"
#include "model/base/internal/TempoMapValue.h"
#include "model/commands/CommandRegistry.h"
#include "model/commands/internal/Undo.h"
#include "model/notes/internal/Notes.h"
#include "model/transport/internal/Playhead.h"
#include "model/versions/internal/AreaClashes.h"

#include <PhaziteText/model-commands.h>
#include <PhaziteText/model-transport.h>
#include <juce_events/juce_events.h>

#include <algorithm>
#include <cmath>
#include <iterator>
#include <optional>
#include <utility>
#include <vector>

namespace phazite
{
namespace words = ::phazite::text::model::transport;
namespace categories = ::phazite::text::model::commands::categories;

namespace
{
    // A kind of the map's entries, each beat within its description's range (SongText.h: keepDescribed()), as the readers keep
    // one; the very entries where every one is so already. Kept by beat still: the bound keeps their order. Where the bound
    // puts one on a beat another of its kind is on (two past the song's last beat, both moved to it), they become one: the
    // later, which is the one that plays (engine/core/TempoMap.cpp: of two at a beat, the later counts), as the file holds one
    // of a kind at a beat. Two at one beat that the bound didn't move stay as they are (known bug 240).
    template <typename Entry>
    immer::flex_vector<Entry> keepBeatsDescribed (const immer::flex_vector<Entry>& entries)
    {
        const auto isKept = [] (const Entry& entry) { return entry.beat == keepDescribed (entry.beat, schema::mapBeat); };

        if (std::all_of (entries.begin(), entries.end(), isKept))
            return entries;

        std::vector<Entry> kept;
        auto atBeatMoved = false; // whether the bound moved one of those at the last kept entry's beat

        for (auto entry : entries)
        {
            const auto beat = keepDescribed (entry.beat, schema::mapBeat);
            const auto moved = ! (beat == entry.beat);
            const auto atSameBeat = ! kept.empty() && kept.back().beat == beat;
            entry.beat = beat;

            if (atSameBeat && (moved || atBeatMoved))
                while (! kept.empty() && kept.back().beat == beat)
                    kept.pop_back();

            atBeatMoved = moved || (atSameBeat && atBeatMoved);
            kept.push_back (entry);
        }

        auto value = immer::flex_vector<Entry>().transient();

        for (const auto& entry : kept)
            value.push_back (entry);

        return value.persistent();
    }

    // The song's tempo map made the next value: its area's, in the step in progress, or outside the history while the song
    // is written outside it (SongValues.h: setTempoMap(), which writes nothing for the map the song holds already). Every
    // edit below computes the next value from the one the song holds and sets it once, its beats kept within their range
    // (keepBeatsDescribed()).
    void setMap (Song& song, TempoMapValue next)
    {
        next.tempos = keepBeatsDescribed (next.tempos);
        next.signatures = keepBeatsDescribed (next.signatures);

        song.getValues()->setTempoMap (song, std::move (next));
    }

    // The map with one tempo (by its place in getTempoChanges()) changed in place: its bpm or its curve, never its beat.
    template <typename Change>
    TempoMapValue withTempoChanged (const TempoMapValue& map, size_t index, Change&& change)
    {
        auto next = map;
        auto tempo = map.tempos[index];
        change (tempo);
        next.tempos = map.tempos.set (index, tempo);
        return next;
    }

    // Keeps the song's patterns at their speed while the tempo changes, when the song says so (doPatternsFollowTempo()).
    // The song keeps a MIDI clip's notes on their beats, so this scales the beats of its notes, its length and its offset by
    // how much the tempo changed, which leaves them at their times. Each clip still starts on its beat.
    class PatternsKeepTheirSpeed
    {
    public:
        explicit PatternsKeepTheirSpeed (Song& s)
            : song (s),
              tempoBefore (getTempo (s))
        {
        }

        ~PatternsKeepTheirSpeed()
        {
            const auto scale = getTempo (song) / tempoBefore;

            if (doPatternsFollowTempo (song) || juce::approximatelyEqual (scale, 1.0))
                return;

            std::vector<ClipValue> clips;
            std::vector<ClipID> ids;

            for (const auto& clip : getClipValues (song))
            {
                if (clip.isMidi())
                {
                    clips.push_back (clip);
                    ids.push_back (clip.id);
                }
            }

            // Their notes, each alias group's once (Notes.h); then each clip's own length and offset.
            scaleClipContent (song, ids, scale);

            for (const auto& clip : clips)
                setClipPlace (song, clip.id, clip.start, getClipRange (clip).getLength() * scale, clip.offset * scale);
        }

    private:
        Song& song;
        const double tempoBefore;
    };
} // namespace

//==============================================================================
const TempoMapValue& getTempoMapValue (const Song& song)
{
    return song.getValues()->tempoMap.get();
}

std::vector<TempoChange> getTempoChanges (const Song& song)
{
    const auto& tempos = getTempoMapValue (song).tempos;
    std::vector<TempoChange> changes;
    changes.reserve (tempos.size());

    for (const auto& tempo : tempos)
        changes.push_back ({ tempo.beat, tempo.bpm, tempo.curve });

    return changes;
}

namespace
{
    std::vector<TimeSignatureChange> getTimeSignatureChanges (const TempoMapValue& map)
    {
        std::vector<TimeSignatureChange> changes;
        changes.reserve (map.signatures.size());

        for (const auto& signature : map.signatures)
            changes.push_back ({ signature.beat, { signature.numerator, signature.denominator } });

        return changes;
    }
} // namespace

std::vector<TimeSignatureChange> getTimeSignatureChanges (const Song& song)
{
    return getTimeSignatureChanges (getTempoMapValue (song));
}

Bars getBars (const TempoMapValue& map)
{
    return Bars (getTimeSignatureChanges (map));
}

Bars getBars (const Song& song)
{
    return getBars (getTempoMapValue (song));
}

namespace
{
    // The song's tempo map as the engine plays it at a sample rate, as the song keeps it for the value it holds now
    // (SongValues.h: PlayedTempoMap): made once for each change of the value, not at every call. None on another thread than
    // the message thread, where the map is made for the call.
    const engine::TempoMap* findPlayedTempoMap (const Song& song, double sampleRate)
    {
        const auto* values = song.getValues();

        if (! juce::MessageManager::existsAndIsCurrentThread())
            return nullptr;

        const auto& value = values->tempoMap.get();

        for (const auto& kept : values->playedTempoMaps)
            if (kept.has_value() && kept->madeOf.isSameAs (value) && juce::exactlyEqual (kept->sampleRate, sampleRate))
                return &kept->map;

        auto& slot = values->playedTempoMaps[values->nextPlayedTempoMap];
        values->nextPlayedTempoMap = (values->nextPlayedTempoMap + 1) % values->playedTempoMaps.size();
        slot = SongValues::PlayedTempoMap { value, sampleRate, getTempoMap (value, sampleRate) };
        return &slot->map;
    }

    // What a read of the engine's map gives, from the map kept, or one made for it.
    template <typename Read>
    auto readPlayed (const Song& song, double sampleRate, Read&& read)
    {
        if (const auto* kept = findPlayedTempoMap (song, sampleRate))
            return read (*kept);

        return read (getTempoMap (getTempoMapValue (song), sampleRate));
    }
} // namespace

engine::TempoMap getTempoMap (const Song& song, double sampleRate)
{
    return readPlayed (song, sampleRate, [] (const engine::TempoMap& map) { return map; });
}

engine::TempoMap getTempoMap (const TempoMapValue& value, double sampleRate)
{
    std::vector<engine::TempoMap::Tempo> tempos;
    std::vector<engine::TempoMap::TimeSignature> signatures;
    tempos.reserve (value.tempos.size());
    signatures.reserve (value.signatures.size());

    for (const auto& tempo : value.tempos)
        tempos.push_back ({ tempo.beat.inBeats(), tempo.bpm, tempo.curve });

    for (const auto& signature : value.signatures)
        signatures.push_back ({ signature.beat.inBeats(), signature.numerator, signature.denominator });

    return engine::TempoMap (std::move (tempos), std::move (signatures), sampleRate);
}

double toSeconds (const Song& song, BeatPosition beat)
{
    return readPlayed (song, 1.0, [beat] (const engine::TempoMap& map) { return map.toSamples (beat.inBeats()); });
}

BeatPosition toBeats (const Song& song, double seconds)
{
    return readPlayed (song, 1.0, [seconds] (const engine::TempoMap& map) { return BeatPosition::fromBeats (map.toBeats (seconds)); });
}

double getTempoAt (const Song& song, BeatPosition beat)
{
    return readPlayed (song, 1.0, [beat] (const engine::TempoMap& map) { return map.getTempoAt (beat.inBeats()); });
}

namespace
{
    // One kind of the map with the entries after a beat moved later by a length (insertTempoMapTime()): those at the song's
    // start stay. Their order stays: those that move all move by the same length, past every one that stays.
    template <typename Entry>
    immer::flex_vector<Entry> insertTime (const immer::flex_vector<Entry>& entries, BeatPosition at, BeatDuration length)
    {
        auto next = entries;

        for (size_t i = 0; i < entries.size(); ++i)
        {
            if (const auto beat = entries[i].beat.inBeats(); beat > 0.0 && beat >= at.inBeats())
            {
                auto moved = entries[i];
                moved.beat = BeatPosition::fromBeats (beat + length.inBeats());
                next = next.set (i, moved);
            }
        }

        return next;
    }

    // One kind of the map with a range taken out (removeTempoMapTime()), entry by entry in the kind's order: what played after
    // the range plays from its start; the last in the range moves to its start (unless one starts where it ends, which moves
    // there too); the others in it go, and those after it move back; one that lands on the song's start gives the first its
    // values (takeValues (first, from)). Then the kind in order by beat again, stably: two at one beat in the order they were
    // in (as the map's elements, in the kind's order, were read again by their beats).
    template <typename Entry, typename TakeValues>
    immer::flex_vector<Entry> removeTime (const immer::flex_vector<Entry>& entries, BeatRange range, TakeValues&& takeValues)
    {
        const auto start = range.getStart().inBeats(), end = range.getEnd().inBeats(), length = range.getLength().inBeats();
        std::vector<Entry> kept (entries.begin(), entries.end());
        std::vector<bool> gone (kept.size(), false);
        std::optional<size_t> last, first;
        auto oneAtEnd = false;

        for (size_t i = 0; i < kept.size(); ++i)
        {
            const auto beat = kept[i].beat.inBeats();

            if (beat <= 0.0)
                first = i;
            else if (beat >= start && beat < end && (! last.has_value() || beat > kept[*last].beat.inBeats()))
                last = i;
            else if (juce::approximatelyEqual (beat, end))
                oneAtEnd = true;
        }

        const auto moveToStart = [&] (size_t i)
        {
            if (start > 0.0 || ! first.has_value())
            {
                kept[i].beat = BeatPosition::fromBeats (start);
                return;
            }

            takeValues (kept[*first], kept[i]);
            gone[i] = true;
        };

        for (size_t i = 0; i < kept.size(); ++i)
        {
            const auto beat = kept[i].beat.inBeats();

            if (beat <= 0.0 || beat < start)
                continue;

            if (beat >= end)
            {
                if (juce::approximatelyEqual (beat, end))
                    moveToStart (i);
                else
                    kept[i].beat = BeatPosition::fromBeats (beat - length);
            }
            else if (last == i && ! oneAtEnd)
            {
                moveToStart (i);
            }
            else
            {
                gone[i] = true;
            }
        }

        std::vector<Entry> left;

        for (size_t i = 0; i < kept.size(); ++i)
            if (! gone[i])
                left.push_back (kept[i]);

        std::stable_sort (left.begin(), left.end(), [] (const Entry& a, const Entry& b) { return a.beat < b.beat; });
        return immer::flex_vector<Entry> (left.begin(), left.end());
    }
} // namespace

namespace
{
    constexpr double sameBeat = 1.0e-6; // beats this near are one

    bool isSameBeat (BeatPosition a, BeatPosition b)
    {
        return std::abs ((a - b).inBeats()) < sameBeat;
    }

    // Time signatures without those that change nothing: the one before it again, from where a bar of that starts anyway.
    // Of two at one beat the later counts, as it plays (TempoValues.h: Bars).
    std::vector<TimeSignatureChange> withoutRepeats (const std::vector<TimeSignatureChange>& changes)
    {
        std::vector<TimeSignatureChange> kept;

        for (auto change : changes)
        {
            if (! kept.empty() && isSameBeat (kept.back().beat, change.beat))
            {
                change.beat = kept.back().beat;
                kept.pop_back();
            }

            if (! kept.empty() && kept.back().signature == change.signature)
            {
                const auto bars = (change.beat - kept.back().beat) / change.signature.getBarLength();

                if (std::abs (bars - std::round (bars)) * change.signature.getBarLength().inBeats() < sameBeat)
                    continue;
            }

            kept.push_back (change);
        }

        return kept;
    }

    immer::flex_vector<SignatureEntry> makeSignatureEntries (const std::vector<TimeSignatureChange>& changes)
    {
        auto entries = immer::flex_vector<SignatureEntry>().transient();

        for (const auto& change : changes)
            entries.push_back ({ change.beat, change.signature.numerator, change.signature.denominator });

        return entries.persistent();
    }

    // The song's time signatures made these, the first at its start, without those that change nothing, in a step named for
    // the edit; nothing for what the song holds already.
    void setSignatures (Song& song, text::Text stepName, const std::vector<TimeSignatureChange>& changes)
    {
        const auto map = getTempoMapValue (song);
        const auto kept = withoutRepeats (changes);

        if (kept.empty() || kept == getTimeSignatureChanges (map))
            return;

        const UndoStep step (song, stepName);
        auto next = map;
        next.signatures = makeSignatureEntries (kept);
        setMap (song, std::move (next));
    }

    // The place of the time signature in effect at a beat among the song's, and of the one that starts there.
    size_t findSignatureAt (const std::vector<TimeSignatureChange>& changes, BeatPosition beat)
    {
        size_t found = 0;

        for (size_t i = 1; i < changes.size() && (changes[i].beat < beat || isSameBeat (changes[i].beat, beat)); ++i)
            found = i;

        return found;
    }

    // Whether one starts at a beat or after it: what the user put there for the music to come, though nothing is there yet.
    bool changesFrom (const std::vector<TimeSignatureChange>& changes, BeatPosition beat)
    {
        return changes.back().beat > beat || isSameBeat (changes.back().beat, beat);
    }

    std::optional<size_t> findSignatureStartingAt (const std::vector<TimeSignatureChange>& changes, BeatPosition beat)
    {
        const auto found = findSignatureAt (changes, beat);
        return found < changes.size() && isSameBeat (changes[found].beat, beat) ? std::optional (found) : std::nullopt;
    }

    // The bars of a stretch of the song, up to its end or the song's: the first bar line in it with the time signature there,
    // and each change after that, put so far on in the song that the stretch starts at another beat.
    void addSignaturesOf (std::vector<TimeSignatureChange>& to, const std::vector<TimeSignatureChange>& changes, const Bars& bars,
                          BeatPosition start, std::optional<BeatPosition> end, BeatPosition newStart)
    {
        const auto isIn = [&end] (BeatPosition beat) { return ! end.has_value() || (beat < *end && ! isSameBeat (beat, *end)); };
        const auto by = newStart - start;
        const auto bar = bars.getBarAt (start);
        const auto line = isSameBeat (bars.getBarStart (bar), start) ? start : bars.getBarStart (bar + 1);

        if (isIn (line))
            to.push_back ({ line + by, bars.getTimeSignatureAt (line) });

        for (const auto& change : changes)
            if (change.beat > line && ! isSameBeat (change.beat, line) && isIn (change.beat))
                to.push_back ({ change.beat + by, change.signature });
    }

    // Those before a beat, as they are.
    std::vector<TimeSignatureChange> getSignaturesBefore (const std::vector<TimeSignatureChange>& changes, BeatPosition beat)
    {
        std::vector<TimeSignatureChange> before;

        for (const auto& change : changes)
            if (change.beat < beat && ! isSameBeat (change.beat, beat))
                before.push_back (change);

        return before;
    }

    // What a song holds of them: the first at its start, which a stretch that starts inside a bar doesn't say.
    std::vector<TimeSignatureChange> fromSongStart (std::vector<TimeSignatureChange> changes, TimeSignature first)
    {
        if (changes.empty() || ! isSameBeat (changes.front().beat, BeatPosition()))
            changes.insert (changes.begin(), { BeatPosition(), first });

        return withoutRepeats (changes);
    }
} // namespace

void insertTempoMapTime (Song& song, BeatPosition at, BeatDuration length)
{
    const auto map = getTempoMapValue (song);
    const TempoMapValue moved { insertTime (map.tempos, at, length), insertTime (map.signatures, at, length) };
    setMap (song, { moved.tempos, makeSignatureEntries (withoutRepeats (getTimeSignatureChanges (moved))) });
}

void removeTempoMapTime (Song& song, BeatRange range)
{
    // Of each kind, tempos and time signatures, what played after the range plays from its start, as the chord lane's keys
    // do (removeTime()).
    const auto map = getTempoMapValue (song);
    const TempoMapValue left { removeTime (map.tempos, range,
                                           [] (TempoEntry& first, const TempoEntry& from)
                                           {
                                               first.bpm = from.bpm;
                                               first.curve = from.curve;
                                           }),
                               removeTime (map.signatures, range,
                                           [] (SignatureEntry& first, const SignatureEntry& from)
                                           {
                                               first.numerator = from.numerator;
                                               first.denominator = from.denominator;
                                           }) };
    setMap (song, { left.tempos, makeSignatureEntries (withoutRepeats (getTimeSignatureChanges (left))) });
}

std::vector<TimeSignatureChange> getTimeSignaturesMoved (const Song& song, BeatRange range, BeatPosition destination, bool goesOn)
{
    const auto changes = getTimeSignatureChanges (song);

    if (changes.size() < 2)
        return {};

    // The range and what lies between it and the destination, each other's places taken, and what comes after both.
    const auto start = range.getStart(), end = range.getEnd();
    const auto later = destination > start;
    const auto changedStart = later ? start : destination, changedEnd = later ? destination : end;
    const auto secondStart = later ? changedStart + (destination - end) : changedStart + range.getLength();
    const auto bars = Bars (changes);
    auto moved = getSignaturesBefore (changes, changedStart);

    if (later)
    {
        addSignaturesOf (moved, changes, bars, end, destination, changedStart);
        addSignaturesOf (moved, changes, bars, start, end, secondStart);
    }
    else
    {
        addSignaturesOf (moved, changes, bars, start, end, changedStart);
        addSignaturesOf (moved, changes, bars, destination, start, secondStart);
    }

    if (goesOn || changesFrom (changes, changedEnd))
        addSignaturesOf (moved, changes, bars, changedEnd, std::nullopt, changedEnd);

    return fromSongStart (std::move (moved), bars.getTimeSignatureAt (later ? end : start));
}

std::vector<TimeSignatureChange> getTimeSignaturesCopied (const Song& song, BeatRange range, BeatPosition destination, bool goesOn)
{
    const auto changes = getTimeSignatureChanges (song);

    if (changes.size() < 2)
        return {};

    const auto bars = Bars (changes);
    auto copied = getSignaturesBefore (changes, destination);
    addSignaturesOf (copied, changes, bars, range.getStart(), range.getEnd(), destination);

    if (goesOn || changesFrom (changes, destination))
        addSignaturesOf (copied, changes, bars, destination, std::nullopt, destination + range.getLength());

    return fromSongStart (std::move (copied), bars.getTimeSignatureAt (range.getStart()));
}

//==============================================================================
double getTempo (const Song& song)
{
    return getTempoMapValue (song).tempos.front().bpm;
}

void setTempo (Song& song, double bpm)
{
    if (! std::isfinite (bpm))
        return; // no tempo at all

    const auto rounded = std::round (juce::jlimit (minTempo, maxTempo, bpm) * 100.0) / 100.0;

    if (juce::approximatelyEqual (getTempo (song), rounded))
        return;

    const UndoStep step (song, words::steps::changeTempo);
    const PatternsKeepTheirSpeed keepPatterns (song); // unless they follow it
    setMap (song, withTempoChanged (getTempoMapValue (song), 0, [rounded] (TempoEntry& tempo) { tempo.bpm = rounded; }));
}

//==============================================================================
namespace
{
    double roundTempo (double bpm)
    {
        // What is no number at all: the slowest.
        return std::isfinite (bpm) ? std::round (juce::jlimit (minTempo, maxTempo, bpm) * 100.0) / 100.0 : minTempo;
    }

    // The place of the tempo in effect at a beat: the last at or before it.
    int findTempoAt (const std::vector<TempoChange>& changes, BeatPosition beat)
    {
        int found = 0;

        for (int i = 0; i < (int) changes.size(); ++i)
            if (changes[(size_t) i].beat <= beat)
                found = i;

        return found;
    }

    // Where a tempo that is moved to a beat goes (Tempo.h: moveTempoChange()).
    BeatPosition keepBetweenTempos (const TempoMapValue& map, size_t index, BeatPosition beat)
    {
        if (index == 0)
            return {};

        if (index + 1 < map.tempos.size())
            beat = BeatPosition::min (beat, map.tempos[index + 1].beat - TempoChange::minGap);

        return BeatPosition::max (beat, map.tempos[index - 1].beat + TempoChange::minGap);
    }
} // namespace

void setTempoAt (Song& song, BeatPosition beat, double bpm)
{
    const auto changes = getTempoChanges (song);

    if (changes.size() <= 1)
    {
        setTempo (song, bpm); // the song's one tempo, the patterns kept at their speed if the song says so
        return;
    }

    const auto index = findTempoAt (changes, beat);
    const auto rounded = roundTempo (bpm);

    if (juce::approximatelyEqual (changes[(size_t) index].bpm, rounded))
        return;

    const UndoStep step (song, words::steps::changeTempo);
    setMap (song, withTempoChanged (getTempoMapValue (song), (size_t) index, [rounded] (TempoEntry& tempo) { tempo.bpm = rounded; }));
}

bool hasTempoChanges (const Song& song)
{
    return getTempoMapValue (song).tempos.size() > 1;
}

int addTempoChange (Song& song, BeatPosition beat, std::optional<double> bpm)
{
    const auto at = keepDescribed (beat, schema::mapBeat); // from 0 to the song's last beat
    const auto changes = getTempoChanges (song);
    const auto index = findTempoAt (changes, at);
    const auto value = roundTempo (bpm.value_or (getTempoAt (song, at)));
    const UndoStep step (song, words::steps::addTempoChange);
    const auto map = getTempoMapValue (song);

    // A tempo already there takes the value.
    if (isSameBeat (changes[(size_t) index].beat, at))
    {
        setMap (song, withTempoChanged (map, (size_t) index, [value] (TempoEntry& tempo) { tempo.bpm = value; }));
        return index;
    }

    // The line it is on goes on through it: a step stays a step, and a ramp ramps on from it. After any already at its beat,
    // as one appended to the map's elements was read.
    const TempoEntry added { at, value, juce::jlimit (-1.0f, 1.0f, changes[(size_t) index].curve) };
    const auto place = std::upper_bound (map.tempos.begin(), map.tempos.end(), added,
                                         [] (const TempoEntry& a, const TempoEntry& b) { return a.beat < b.beat; });
    auto next = map;
    next.tempos = map.tempos.insert ((size_t) std::distance (map.tempos.begin(), place), added);
    setMap (song, std::move (next));
    return findTempoAt (getTempoChanges (song), at);
}

void addTempoChangeAtPlayhead (Song& song)
{
    addTempoChange (song, getPlayheadBeat (song));
}

int moveTempoChange (Song& song, int index, BeatPosition beat, double bpm)
{
    const auto map = getTempoMapValue (song);

    if (! juce::isPositiveAndBelow (index, (int) map.tempos.size()))
        return -1;

    auto entry = map.tempos[(size_t) index];
    const auto at = keepDescribed (keepBetweenTempos (map, (size_t) index, beat), schema::mapBeat);
    const auto rounded = roundTempo (bpm);

    if (isSameBeat (entry.beat, at) && juce::approximatelyEqual (entry.bpm, rounded))
        return index;

    // Its place among them stays, but where those beside it left no room (known bug 240): then where its element would be read
    // with its new beat (TempoMapValue.h: placeByBeat()), moved later, before any already at its new beat; moved earlier,
    // after them.
    const UndoStep step (song, words::steps::moveTempoChange);
    entry.beat = at;
    entry.bpm = rounded;
    size_t place = 0;
    auto next = map;
    next.tempos = placeByBeat (map.tempos, (size_t) index, entry, place);
    setMap (song, std::move (next));
    return (int) place;
}

void setTempoCurve (Song& song, int index, float curve)
{
    const auto map = getTempoMapValue (song);

    if (! juce::isPositiveAndBelow (index, (int) map.tempos.size()))
        return;

    const auto most = std::abs (curve) < 1.0f ? TempoChange::maxBend : 1.0f; // a ramp's bend, or a step
    const auto bounded = juce::jlimit (-most, most, curve);

    if (juce::exactlyEqual (map.tempos[(size_t) index].curve, bounded))
        return;

    const UndoStep step (song, words::steps::changeTempoRamp);
    setMap (song, withTempoChanged (map, (size_t) index, [bounded] (TempoEntry& tempo) { tempo.curve = bounded; }));
}

void bendTempoRamp (Song& song, int index, float bend)
{
    setTempoCurve (song, index, juce::jlimit (-TempoChange::maxBend, TempoChange::maxBend, bend));
}

void deleteTempoChange (Song& song, int index)
{
    const auto map = getTempoMapValue (song);

    if (index <= 0 || index >= (int) map.tempos.size())
        return;

    const UndoStep step (song, words::steps::deleteTempoChange);
    auto next = map;
    next.tempos = map.tempos.erase ((size_t) index);
    setMap (song, std::move (next));
}

void removeTempoChanges (Song& song)
{
    const auto map = getTempoMapValue (song);

    if (map.tempos.size() <= 1 && juce::exactlyEqual (map.tempos.front().curve, tempoJump))
        return;

    // The first alone, held all the way through.
    const UndoStep step (song, words::steps::deleteTempoChanges);
    auto first = map.tempos.front();
    first.curve = tempoJump;
    auto next = map;
    next.tempos = immer::flex_vector<TempoEntry> { first };
    setMap (song, std::move (next));
}

void takeTempoChanges (Song& song, const std::vector<TempoChange>& tempos, BeatPosition from)
{
    for (const auto& tempo : tempos)
    {
        const auto beat = BeatPosition::max (BeatPosition(), from + (tempo.beat - BeatPosition()));
        auto index = 0;

        if (isSameBeat (beat, BeatPosition()))
        {
            setTempo (song, tempo.bpm);
        }
        else
        {
            // A step to the tempo the song holds there already changes nothing, and goes in as nothing.
            const auto changes = getTempoChanges (song);
            const auto& held = changes[(size_t) findTempoAt (changes, beat)];

            if (tempo.curve >= tempoJump && held.curve >= tempoJump && juce::approximatelyEqual (held.bpm, roundTempo (tempo.bpm)))
                continue;

            index = addTempoChange (song, beat, tempo.bpm);
        }

        setTempoCurve (song, index, tempo.curve);
    }
}

TempoStretch getTempoStretch (const Song& song)
{
    TempoStretch stretch;
    stretch.patternsFollow = doPatternsFollowTempo (song);

    // Each clip's kind alone, and an audio clip's tempo: four times a second while the tempo's panel shows.
    for (const auto& clip : getClipPlacements (song))
    {
        if (clip.isAudio())
        {
            ++stretch.samples;

            if (getClipTempo (song, clip.id) > 0.0)
                ++stretch.samplesFollowing;
        }
        else
        {
            ++stretch.patterns;
        }
    }

    return stretch;
}

bool doAllSamplesFollowTempo (const Song& song)
{
    const auto stretch = getTempoStretch (song);
    return stretch.samples > 0 && stretch.samplesFollowing == stretch.samples;
}

void toggleSamplesFollowTempo (Song& song)
{
    toggleClipsFollowTempo (song, getAudioClips (song));
}

bool doPatternsFollowTempo (const Song& song)
{
    return ! getSongOwn (song).patternsKeepTheirSpeed;
}

void togglePatternsFollowTempo (Song& song)
{
    // In the command's step (written only while on: SongOwnValue.h, writeSongOwnProperties()).
    auto own = getSongOwn (song);
    own.patternsKeepTheirSpeed = ! own.patternsKeepTheirSpeed;
    setSongOwn (song, std::move (own));
}

//==============================================================================
TimeSignature getTimeSignature (const Song& song)
{
    const auto& first = getTempoMapValue (song).signatures.front();
    return { first.numerator, first.denominator };
}

void setTimeSignature (Song& song, TimeSignature timeSignature)
{
    setTimeSignatureAt (song, BeatPosition(), timeSignature);
}

bool hasTimeSignatureChanges (const Song& song)
{
    return getTempoMapValue (song).signatures.size() > 1;
}

TimeSignature getTimeSignatureAt (const Song& song, BeatPosition beat)
{
    const auto changes = getTimeSignatureChanges (song);
    return changes[findSignatureAt (changes, beat)].signature;
}

void setTimeSignatureAt (Song& song, BeatPosition beat, TimeSignature signature)
{
    if (! isValid (signature))
        return;

    auto changes = getTimeSignatureChanges (song);
    changes[findSignatureAt (changes, beat)].signature = signature;
    setSignatures (song, words::steps::changeTimeSignature, changes);
}

void addTimeSignatureChange (Song& song, BeatPosition beat, TimeSignature signature)
{
    if (! isValid (signature))
        return;

    const auto at = keepDescribed (beat, schema::mapBeat); // from 0 to the song's last beat
    auto changes = getTimeSignatureChanges (song);
    const auto bars = Bars (changes);
    const auto start = bars.getBarStart (bars.getBarAt (at));
    const auto place = findSignatureAt (changes, start);

    if (isSameBeat (changes[place].beat, start))
        changes[place].signature = signature;
    else
        changes.insert (changes.begin() + (std::ptrdiff_t) place + 1, { start, signature });

    setSignatures (song, words::steps::addTimeSignatureChange, changes);
}

std::optional<BeatPosition> getTimeSignatureMove (const Song& song, BeatPosition from, BeatPosition to)
{
    auto others = getTimeSignatureChanges (song);
    const auto place = findSignatureStartingAt (others, from);

    if (! place.has_value() || *place == 0)
        return std::nullopt;

    others.erase (others.begin() + (std::ptrdiff_t) *place);

    // The bar line nearest: the start of the bar the beat is in, or of the next from half way through it.
    const auto bars = Bars (others);
    const auto beat = keepDescribed (to, schema::mapBeat);
    const auto bar = bars.getBarAt (beat);
    const auto start = bars.getBarStart (bar), end = bars.getBarStart (bar + 1);
    const auto nearest = beat - start < end - beat || end > keepDescribed (end, schema::mapBeat) ? bar : bar + 1;
    return bars.getBarStart (nearest < 1 ? 1 : nearest);
}

void moveTimeSignatureChange (Song& song, BeatPosition from, BeatPosition to)
{
    const auto target = getTimeSignatureMove (song, from, to);

    if (! target.has_value())
        return;

    auto changes = getTimeSignatureChanges (song);
    const auto place = *findSignatureStartingAt (changes, from);

    if (isSameBeat (changes[place].beat, *target))
        return;

    const auto signature = changes[place].signature;
    changes.erase (changes.begin() + (std::ptrdiff_t) place);

    if (const auto there = findSignatureStartingAt (changes, *target))
        changes[*there].signature = signature;
    else
        changes.insert (changes.begin() + (std::ptrdiff_t) findSignatureAt (changes, *target) + 1, { *target, signature });

    setSignatures (song, words::steps::moveTimeSignatureChange, changes);
}

void deleteTimeSignatureChange (Song& song, BeatPosition beat)
{
    auto changes = getTimeSignatureChanges (song);
    const auto place = findSignatureStartingAt (changes, beat);

    if (! place.has_value() || *place == 0)
        return;

    changes.erase (changes.begin() + (std::ptrdiff_t) *place);
    setSignatures (song, words::steps::deleteTimeSignatureChange, changes);
}

void removeTimeSignatureChanges (Song& song)
{
    setSignatures (song, words::steps::deleteTimeSignatureChanges, { { BeatPosition(), getTimeSignature (song) } });
}

BeatDuration getTimeMissingBefore (const Song& song, BeatPosition change)
{
    const auto changes = getTimeSignatureChanges (song);
    const auto place = findSignatureStartingAt (changes, change);

    if (! place.has_value() || *place == 0)
        return {};

    const auto& before = changes[*place - 1];
    const auto bar = before.signature.getBarLength().inBeats();
    const auto into = std::fmod ((changes[*place].beat - before.beat).inBeats(), bar);
    return BeatDuration::fromBeats (into < sameBeat || bar - into < sameBeat ? 0.0 : bar - into);
}

int takeTimeSignatureChanges (Song& song, std::vector<TimeSignatureChange> taken, BeatPosition from)
{
    constexpr double hair = 0.01;     // in beats: as far as another program's rounding puts one from its bar line
    constexpr double shortest = 0.25; // a bar's length at the least, in beats: one sixteenth note

    std::erase_if (taken, [] (const TimeSignatureChange& change)
                   { return ! isValid (change.signature) || ! std::isfinite (change.beat.inBeats()) || change.beat < BeatPosition(); });
    std::stable_sort (taken.begin(), taken.end(),
                      [] (const TimeSignatureChange& a, const TimeSignatureChange& b) { return a.beat < b.beat; });

    if (taken.empty())
        return 0;

    auto kept = getSignaturesBefore (getTimeSignatureChanges (song), from + (taken.front().beat - BeatPosition()));

    if (kept.empty())
        kept.push_back ({ BeatPosition(), getTimeSignature (song) });

    auto leftOut = 0;

    for (const auto& change : taken)
    {
        // How far on it is from the last one kept, whose bars it may start a line of.
        const auto last = kept.back();
        const auto bar = last.signature.getBarLength().inBeats();
        const auto beats = (from + (change.beat - BeatPosition()) - last.beat).inBeats();
        const auto line = std::round (beats / bar) * bar;
        const auto isOnLine = std::abs (line - beats) < hair;

        // Once one is left out, so is every later one: up to there the song is the file's.
        if (leftOut > 0)
            ++leftOut;
        else if ((isOnLine ? line : beats) < shortest - sameBeat)
            kept.back().signature = change.signature;
        else if (isOnLine && change.signature == last.signature)
            continue; // no change
        else if ((int) kept.size() >= maxTimeSignaturesTaken)
            ++leftOut;
        else
            kept.push_back ({ last.beat + BeatDuration::fromBeats (isOnLine ? line : beats), change.signature });
    }

    setSignatures (song, words::steps::changeTimeSignatures, kept);
    return leftOut;
}

void setTimeSignatureChanges (Song& song, const std::vector<TimeSignatureChange>& changes)
{
    const auto isTaken = [] (const TimeSignatureChange& change)
    { return isValid (change.signature) && change.beat >= BeatPosition() && std::isfinite (change.beat.inBeats()); };

    if (changes.empty() || ! std::all_of (changes.begin(), changes.end(), isTaken))
        return;

    auto sorted = changes;
    std::stable_sort (sorted.begin(), sorted.end(),
                      [] (const TimeSignatureChange& a, const TimeSignatureChange& b) { return a.beat < b.beat; });

    if (sorted.front().beat != BeatPosition())
        return; // the first starts at the song's start

    if (sorted == getTimeSignatureChanges (song))
        return;

    // The map's time signatures these, in their order.
    const UndoStep step (song, words::steps::changeTimeSignatures);
    auto next = getTempoMapValue (song);
    next.signatures = makeSignatureEntries (sorted);
    setMap (song, std::move (next));
}

void addTempoCommands (CommandRegistry& registry, Selection& selection)
{
    const auto hasSong = [&selection] { return selection.getSong() != nullptr; };
    const auto undoTarget = undoTargetOf (selection);

    registry.add ({ .id = "transport.samplesFollowTempo",
                    .name = words::commands::transport::samplesFollowTempo::name,
                    .category = categories::transport,
                    .description = words::commands::transport::samplesFollowTempo::description,
                    .synonyms = phazite::splitSynonyms (words::commands::transport::samplesFollowTempo::synonyms),
                    .perform = withSong (selection, toggleSamplesFollowTempo),
                    .isEnabled = hasSong,
                    .undoTarget = undoTarget,
                    .isTicked = ifSong (selection, doAllSamplesFollowTempo) });

    registry.add ({ .id = "transport.patternsFollowTempo",
                    .name = words::commands::transport::patternsFollowTempo::name,
                    .category = categories::transport,
                    .description = words::commands::transport::patternsFollowTempo::description,
                    .synonyms = phazite::splitSynonyms (words::commands::transport::patternsFollowTempo::synonyms),
                    .perform = withSong (selection, togglePatternsFollowTempo),
                    .isEnabled = hasSong,
                    .undoTarget = undoTarget,
                    .isTicked = ifSong (selection, doPatternsFollowTempo) });

    registry.add ({ .id = "transport.addTempoChange",
                    .name = words::commands::transport::addTempoChange::name,
                    .category = categories::transport,
                    .description = words::commands::transport::addTempoChange::description,
                    .synonyms = phazite::splitSynonyms (words::commands::transport::addTempoChange::synonyms),
                    .perform = withSong (selection, addTempoChangeAtPlayhead),
                    .isEnabled = hasSong,
                    .undoTarget = undoTarget });

    registry.add ({ .id = "transport.removeTempoChanges",
                    .name = words::commands::transport::removeTempoChanges::name,
                    .category = categories::transport,
                    .description = words::commands::transport::removeTempoChanges::description,
                    .synonyms = phazite::splitSynonyms (words::commands::transport::removeTempoChanges::synonyms),
                    .perform = withSong (selection, removeTempoChanges),
                    .isEnabled = ifSong (selection, hasTempoChanges),
                    .undoTarget = undoTarget });

    registry.add ({ .id = "transport.removeTimeSignatureChanges",
                    .name = words::commands::transport::removeTimeSignatureChanges::name,
                    .category = categories::transport,
                    .description = words::commands::transport::removeTimeSignatureChanges::description,
                    .synonyms = phazite::splitSynonyms (words::commands::transport::removeTimeSignatureChanges::synonyms),
                    .perform = withSong (selection, removeTimeSignatureChanges),
                    .isEnabled = ifSong (selection, hasTimeSignatureChanges),
                    .undoTarget = undoTarget });
}

//==============================================================================
namespace
{
    // Whether a path in the song goes into its tempo map: its first step the song's TEMPOMAP, which the song holds as a value
    // (model/base/internal/SongValues.h).
    bool isPathInTempoMap (const juce::StringArray& path)
    {
        return ! path.isEmpty() && path[0].startsWith (schema::TEMPOMAP.toString() + ":");
    }

    // A clash in the song's tempo map, chosen through its value (model/base/internal/TempoMapValue.h), as the clash's
    // property or element is chosen elsewhere in the song: an entry (the path's last step, "TEMPO:16.000000") given the
    // property's value chosen, or taken out where the side chosen held no entry there (a property of a tempo both lines
    // added, chosen as what was before: known bug 239's tempo map), or put back as that side holds it where an earlier
    // choice took it out; an entry one side added or took away made as the side chosen holds it (read as the song holds one:
    // TempoMapValue.h, withEntryAt()), or taken out. Refused
    // (false, nothing written) for a clash on the TEMPOMAP itself, which holds nothing of its own, for an element that
    // isn't an entry of the kind its step names, and where the map would not hold what was chosen as the song holds a map
    // (isHeldAsTheSongHoldsIt(): a kind left without an entry, a number out of its range), which a merge of two songs
    // Phazite holds never makes, but a commit's song may come from anyone (tests/FuzzTests.cpp chooses every clash of a
    // damaged merge). Through the tempo map's one setter, in the choice's step.
    bool chooseInTempoMap (Song& song, const MergeSides& merging, const MergeClash& clash, int value)
    {
        auto* values = song.getValues();

        if (clash.path.size() != 2)
            return false;

        const auto& step = clash.path[1];
        const auto& held = values->tempoMap.get();
        std::optional<TempoMapValue> next;

        if (clash.property.isValid())
        {
            // The side chosen's map (each side a whole song: the parting's, this line's before the merge, the other line's; one
            // without a TEMPOMAP reads as the map a song without one plays), where that song could be read, read as the song
            // holds a map, as everything that enters the tempo map's area is (TempoMapValue.h: readHeldTempoMap()).
            const ElementTree* sides[] = { &merging.base, &merging.before, &merging.theirs };
            const auto& side = *sides[value];
            const auto canRead = side.hasType (schema::PHAZITE);
            const auto sideMap = readHeldTempoMap (side.getChildWithName (schema::TEMPOMAP));
            const juce::var* chosen[] = { &clash.base, &clash.ours, &clash.theirs };

            if (canRead && ! holdsEntryAt (sideMap, step))
            {
                next = withEntryAt (held, step, sideMap); // none there on that side: taken out
            }
            else
            {
                auto set = held;

                // None there in the song (an earlier choice took it out): the side's, as it holds it, first.
                if (! setTempoMapProperty (set, step, clash.property, *chosen[value]))
                {
                    const auto put = canRead ? withEntryAt (held, step, sideMap) : std::nullopt;

                    if (! put.has_value())
                        return false;

                    set = *put;

                    if (! setTempoMapProperty (set, step, clash.property, *chosen[value]))
                        return false;
                }

                next = set;
            }
        }
        else
        {
            const ElementTree* elements[] = { &clash.baseElement, &clash.oursElement, &clash.theirsElement };
            next = withEntryAt (held, step, *elements[value]);
        }

        if (! next.has_value() || ! isHeldAsTheSongHoldsIt (*next))
            return false;

        values->setTempoMap (song, std::move (*next));
        return true;
    }
} // namespace

AreaChoice chooseTempoMapClash (Song& song, const MergeClash& clash, int value, const MergeSides& sides)
{
    if (! isPathInTempoMap (clash.path))
        return AreaChoice::notTheArea;

    return chooseInTempoMap (song, sides, clash, value) ? AreaChoice::chosen : AreaChoice::refused;
}
} // namespace phazite
