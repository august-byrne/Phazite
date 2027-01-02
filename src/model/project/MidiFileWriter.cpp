// SPDX-License-Identifier: AGPL-3.0-or-later
#include "internal/MidiFileWriter.h"
#include "engine/core/TempoMap.h"
#include "engine/nodes/NoteSequence.h"
#include "model/arrangement/internal/Clips.h"
#include "model/arrangement/internal/Sections.h"
#include "model/arrangement/internal/Tracks.h"
#include "model/base/MainThread.h"
#include "model/base/WholeFile.h"
#include "model/base/internal/ClipNotesValue.h"
#include "model/base/internal/Selection.h"
#include "model/notes/internal/Notes.h"
#include "model/transport/internal/Tempo.h"

#include <PhaziteText/model-project.h>
#include <juce_audio_basics/juce_audio_basics.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <compare>
#include <cstdint>
#include <iterator>
#include <map>
#include <optional>
#include <tuple>
#include <utility>

namespace phazite
{
namespace words = ::phazite::text::model::project::midiFile;
namespace writing = ::phazite::text::model::project::writing;

namespace
{
    using EventType = devices::NoteEvent::Type;
    using Notes = engine::NoteSequence;

    constexpr int ticksPerBeat = 960; // to a quarter note: half a millisecond each at 120 BPM

    // A tempo's ramp goes in as tempos that hold for a while each: for as long as keeps every note about this close to where the
    // song has it, in seconds, from a whole note down to a 64th of a quarter note.
    constexpr double closeEnough = 0.25e-3;
    constexpr std::int64_t longestStep = 4 * ticksPerBeat, shortestStep = ticksPerBeat / 64;

    constexpr std::int64_t longestGap = (1 << 28) - 1; // in ticks between two events: what the number before each can say

    // The file's time: in ticks from where it starts in the song.
    struct Ticks
    {
        double start = 0.0; // in the song's beats

        std::int64_t at (double beat) const { return std::llround ((beat - start) * ticksPerBeat); }
        double getBeat (std::int64_t tick) const { return start + (double) tick / ticksPerBeat; }
    };

    // A track of the file as it is made.
    class TrackEvents
    {
    public:
        explicit TrackEvents (const juce::String& name) { add (0, juce::MidiMessage::textMetaEvent (3, name)); }

        // Adds an event, and returns its place, by which it can be taken back.
        size_t add (std::int64_t tick, const juce::MidiMessage& message)
        {
            events.push_back ({ tick, message, true });
            return events.size() - 1;
        }

        std::int64_t getTick (size_t place) const { return events[place].tick; }
        void takeBack (size_t place) { events[place].isIn = false; }

        // Its events into the file, in time order, those of one tick in the order they came, and then the track's end.
        void writeInto (juce::MidiFile& file, std::int64_t end)
        {
            std::stable_sort (events.begin(), events.end(), [] (const Event& a, const Event& b) { return a.tick < b.tick; });
            add (end, juce::MidiMessage::endOfTrack());
            juce::MidiMessageSequence sequence;
            std::int64_t last = 0;

            for (const auto& event : events)
            {
                if (! event.isIn)
                    continue;

                // An empty text wherever the next event is further away than the file's numbers go.
                for (; event.tick - last > longestGap; last += longestGap)
                    sequence.addEvent (juce::MidiMessage::textMetaEvent (1, {}), (double) (last + longestGap));

                sequence.addEvent (event.message, (double) event.tick);
                last = event.tick;
            }

            file.addTrack (sequence);
        }

    private:
        struct Event
        {
            std::int64_t tick;
            juce::MidiMessage message;
            bool isIn;
        };

        std::vector<Event> events;
    };

    //==============================================================================
    // Where a clip's note plays: within its clip, as the player cuts it (player/playback/SongPlayer.cpp: compileNotes()).
    BeatRange getPlayedRange (const ClipValue& clip, const NoteValues& note)
    {
        const auto start = getContentStart (clip) + (note.start - BeatPosition());
        return getClipRange (clip).getIntersectionWith ({ start, note.length });
    }

    // Whether a clip has a note that plays in a part of the song, for a tick at least, were the clip muted or not.
    bool hasNoteIn (const Song& song, const ClipValue& clip, BeatRange range)
    {
        if (! clip.isMidi() || ! getClipRange (clip).overlaps (range))
            return false;

        const Ticks ticks { range.getStart().inBeats() };
        const auto notes = getClipNotesValue (song, clip.id).notes;
        return std::any_of (notes.begin(), notes.end(),
                            [&] (const NoteValues& note)
                            {
                                const auto played = getPlayedRange (clip, note).getIntersectionWith (range);
                                return ! note.muted && ! note.slide
                                       && ticks.at (played.getEnd().inBeats()) > ticks.at (played.getStart().inBeats());
                            });
    }

    // A channel as the engine counts them, from 0.
    std::uint8_t toEngineChannel (int channel)
    {
        return (std::uint8_t) (keepChannel (channel) - 1);
    }

    // A clip's controller value as the engine takes it, which each of MIDI's own values comes back from as it was.
    Notes::Control toEngineControl (const ControlValues& control, double beat)
    {
        const auto channel = toEngineChannel (control.channel);
        const auto value = (float) control.value;

        switch (control.kind)
        {
            case ControlKind::pitchWheel:
                return { beat, EventType::pitchBend, 0, (value - 8192.0f) / 8192.0f, channel };
            case ControlKind::channelPressure:
                return { beat, EventType::channelPressure, 0, value / 127.0f, channel };
            case ControlKind::aftertouch:
                return { beat, EventType::aftertouch, control.number, value / 127.0f, channel };
            case ControlKind::programChange:
                return { beat, EventType::programChange, control.value, 0.0f, channel };
            case ControlKind::controller:
                break;
        }

        return { beat, EventType::controller, control.number, value / 127.0f, channel };
    }

    // What clips play up to the end of a part of the song, as the engine plays it: what happens at one beat in its order, a
    // pitch that starts again on its channel ending the note before it, and at the part's end every note and pedal let go. And
    // how many slide notes play in the part, which are in none of it.
    Notes collectNotes (const Song& song, const std::vector<ClipID>& clips, BeatRange range, int& numSlides)
    {
        std::vector<Notes::Note> notes;
        std::vector<Notes::Control> controls;

        for (const auto id : clips)
        {
            const auto clip = getClipValue (song, id);

            if (! clip.has_value() || ! clip->isMidi())
                continue;

            const auto held = getClipNotesValue (song, id);

            for (const auto& note : held.notes)
            {
                const auto played = getPlayedRange (*clip, note);

                if (note.muted || played.isEmpty())
                    continue;

                if (note.slide)
                    numSlides += range.contains (played.getStart()) ? 1 : 0;
                else
                    notes.push_back ({ played.getStart().inBeats(), played.getEnd().inBeats(), note.pitch, (float) note.velocity / 127.0f,
                                       false, note.portamento, toEngineChannel (note.channel) });
            }

            for (const auto& control : held.controls)
                if (const auto beat = getContentStart (*clip) + BeatDuration::fromBeats (control.beat);
                    getClipRange (*clip).contains (beat))
                    controls.push_back (toEngineControl (control, beat.inBeats()));
        }

        return Notes (std::move (notes), std::move (controls)).endedAt (range.getEnd().inBeats());
    }

    juce::MidiMessage makeMessage (const Notes::Event& event)
    {
        const auto channel = event.channel + 1;
        const auto value = juce::roundToInt (event.value * 127.0f);

        switch (event.type)
        {
            case EventType::noteOn:
            case EventType::portamentoOn:
                return juce::MidiMessage::noteOn (channel, event.number, (juce::uint8) std::max (1, value));
            case EventType::pitchBend:
                return juce::MidiMessage::pitchWheel (channel, juce::roundToInt (event.value * 8192.0f) + 8192);
            case EventType::controller:
                return juce::MidiMessage::controllerEvent (channel, event.number, value);
            case EventType::channelPressure:
                return juce::MidiMessage::channelPressureChange (channel, value);
            case EventType::aftertouch:
                return juce::MidiMessage::aftertouchChange (channel, event.number, value);
            case EventType::programChange:
                return juce::MidiMessage::programChange (channel, event.number);
            case EventType::noteOff:
            case EventType::allNotesOff: // neither this nor a slide is among what is collected
            case EventType::slide:
                break;
        }

        return juce::MidiMessage::noteOff (channel, event.number, (juce::uint8) 64); // a key let go as fast as any
    }

    bool isControl (EventType type)
    {
        return type == EventType::controller || type == EventType::pitchBend || type == EventType::channelPressure
               || type == EventType::aftertouch || type == EventType::programChange;
    }

    // One of the parameters that MIDI has besides its controllers, a bend's range among them: two controllers choose it, one for
    // the high part of its number and one for the low, 101 and 100 for those that all instruments have, 99 and 98 for an
    // instrument's own; and others set the one chosen last: 6 and 38, or a step up or down (96 and 97). A part that wasn't
    // chosen is -1.
    struct Parameter
    {
        bool isOwn = false;
        int high = -1, low = -1;

        friend auto operator<=> (const Parameter&, const Parameter&) = default;
    };

    bool isChoosingParameter (const Notes::Event& event)
    {
        return event.type == EventType::controller && event.number >= 98 && event.number <= 101;
    }

    bool isSettingParameter (const Notes::Event& event)
    {
        return event.type == EventType::controller && (event.number == 6 || event.number == 38 || event.number == 96 || event.number == 97);
    }

    // What is chosen on a channel, as the controllers come.
    class Choice
    {
    public:
        const Parameter& get() const { return isOwn ? own : common; }

        void take (const Notes::Event& event)
        {
            isOwn = event.number < 100;
            auto& parameter = isOwn ? own : common;
            (event.number % 2 == 1 ? parameter.high : parameter.low) = juce::roundToInt (event.value * 127.0f);
        }

    private:
        Parameter own { true }, common {};
        bool isOwn = false;
    };

    // What is set as a part of the song starts: the last change before it of each controller, bend, pressure and program, and of
    // each parameter, in the order they were made, in which a bank comes before its program and a reset before what was set
    // after it. None of those that change right there. Each parameter is chosen again for its value, and then the one that was
    // chosen last.
    std::vector<Notes::Event> findSetBefore (const Notes& notes, Ticks ticks)
    {
        const auto& events = notes.getEvents();
        const auto first = notes.findEvent (ticks.start);
        std::map<std::tuple<EventType, int, int, Parameter>, size_t> places; // of the changes, by kind, channel and number
        std::array<Choice, 16> choices, before;                              // on each channel, by now and as the part starts

        for (size_t i = 0; i < events.size() && (i < first || ticks.at (events[i].beat) == 0); ++i)
        {
            const auto& event = events[i];

            if (isChoosingParameter (event))
            {
                choices[event.channel].take (event);

                if (i < first)
                    before[event.channel].take (event);

                continue;
            }

            if (! isControl (event.type))
                continue;

            // A program has no number of its own, and a step adds to those before it: each is kept.
            const auto isStep = isSettingParameter (event) && event.number >= 96;
            const auto number = event.type == EventType::programChange ? 0 : isStep ? 128 + (int) i : event.number;
            const std::tuple key { event.type, (int) event.channel, number,
                                   isSettingParameter (event) ? choices[event.channel].get() : Parameter() };

            if (i < first)
                places[key] = i;
            else
                places.erase (key);
        }

        std::map<size_t, Parameter> inOrder;

        for (const auto& [key, place] : places)
            inOrder[place] = std::get<Parameter> (key);

        std::vector<Notes::Event> set;
        std::array<Parameter, 16> chosen; // on each channel, by what is set so far
        const auto choose = [&] (size_t channel, const Parameter& parameter)
        {
            if (std::exchange (chosen[channel], parameter) == parameter)
                return;

            for (const auto& [number, value] :
                 { std::pair (parameter.isOwn ? 99 : 101, parameter.high), std::pair (parameter.isOwn ? 98 : 100, parameter.low) })
                if (value >= 0)
                    set.push_back ({ ticks.start, EventType::controller, number, (float) value / 127.0f, (std::uint8_t) channel });
        };

        for (const auto& [place, parameter] : inOrder)
        {
            if (isSettingParameter (events[place]))
                choose (events[place].channel, parameter);

            set.push_back (events[place]);
        }

        for (size_t channel = 0; channel < before.size(); ++channel)
            choose (channel, before[channel].get());

        return set;
    }

    // What clips play from a part's start on, into a track of the file; counting its notes.
    void writeNotes (TrackEvents& events, const Notes& notes, Ticks ticks, MidiFileMade& made)
    {
        struct Started
        {
            size_t place = 0; // its start's, among the events
            bool isPortamento = false;
        };

        std::array<std::optional<Started>, 16 * 128> started; // the notes sounding, by their channel and pitch
        const auto find = [&started] (const Notes::Event& event) -> std::optional<Started>&
        { return started[(size_t) event.channel * 128 + (size_t) event.number]; };

        const auto add = [&] (std::int64_t tick, const Notes::Event& event)
        {
            if (event.type == EventType::noteOn || event.type == EventType::portamentoOn)
            {
                find (event) = { events.add (tick, makeMessage (event)), event.type == EventType::portamentoOn };
            }
            else if (event.type != EventType::noteOff)
            {
                events.add (tick, makeMessage (event));
            }
            else if (const auto note = std::exchange (find (event), {}); note.has_value())
            {
                // One that ends at the tick it starts at was cut to nothing but a rounding, by its clip's edge or the part's.
                if (events.getTick (note->place) == tick)
                {
                    events.takeBack (note->place);
                    return;
                }

                events.add (tick, makeMessage (event));
                ++made.numNotes;
                made.numPortamento += note->isPortamento ? 1 : 0;
            }
        };

        // First what is so as the part starts: what was set before, and the notes that sound on into it, each as hard as its key
        // is pressed by then.
        const auto set = findSetBefore (notes, ticks);

        for (const auto& event : set)
            if (event.type != EventType::aftertouch)
                add (0, event);

        notes.forEachSounding (ticks.start, ticks.start,
                               [&] (const Notes::Note& note)
                               {
                                   const auto type = note.portamento ? EventType::portamentoOn : EventType::noteOn;
                                   add (0, { ticks.start, type, note.pitch, note.velocity, note.channel });

                                   for (const auto& event : set)
                                       if (event.type == EventType::aftertouch && event.number == note.pitch
                                           && event.channel == note.channel && event.beat >= note.start)
                                           add (0, event);
                               });

        // Then what happens from there on.
        for (auto i = notes.findEvent (ticks.start); i < notes.getEvents().size(); ++i)
            add (ticks.at (notes.getEvents()[i].beat), notes.getEvents()[i]);
    }

    //==============================================================================
    // The tempos of a part of the song, each from its beat: one that holds as it is, and a ramp in steps, each of which starts
    // where the song has it in time.
    void writeTempos (TrackEvents& events, const Song& song, BeatRange range, Ticks ticks)
    {
        const auto map = getTempoMap (song); // in seconds
        const auto getSeconds = [&] (std::int64_t tick) { return map.toSamples (ticks.getBeat (tick)); };
        std::vector<double> starts { range.getStart().inBeats() };

        for (const auto& change : getTempoChanges (song))
            if (range.getStart() < change.beat && change.beat < range.getEnd())
                starts.push_back (change.beat.inBeats());

        starts.push_back (range.getEnd().inBeats());

        auto last = 0; // how many microseconds a quarter note lasts, as MIDI says a tempo
        const auto write = [&] (std::int64_t tick, int length)
        {
            if (std::exchange (last, length) != length)
                events.add (tick, juce::MidiMessage::tempoMetaEvent (length));
        };

        for (size_t i = 0; i + 1 < starts.size(); ++i)
        {
            const auto from = ticks.at (starts[i]), to = ticks.at (starts[i + 1]);

            if (from == to)
                continue; // the next one counts from the same tick

            if (map.isSteadyBetween (starts[i], std::nextafter (starts[i + 1], starts[i])))
            {
                write (from, juce::roundToInt (60.0e6 / map.getTempoAt (starts[i])));
                continue;
            }

            auto seconds = getSeconds (from); // where the steps so far end, with what each was rounded by

            for (auto tick = from; tick < to;)
            {
                auto end = std::min (tick + longestStep, to);

                // Half way through a step that holds, half its time is over.
                while (end - tick > shortestStep
                       && std::abs (getSeconds ((tick + end) / 2) - (getSeconds (tick) + getSeconds (end)) / 2.0) > closeEnough)
                    end = tick + (end - tick) / 2;

                const auto numBeats = (double) (end - tick) / ticksPerBeat;
                const auto length = juce::roundToInt ((getSeconds (end) - seconds) * 1.0e6 / numBeats);
                write (tick, length);
                seconds += length * numBeats * 1.0e-6;
                tick = end;
            }
        }
    }

    // A time signature as MIDI has it: its numerator, its denominator's power of two, and for a metronome how many of MIDI's
    // clocks, 24 to a quarter note, there are to its beat, and how many 32nd notes to a quarter note. Its bytes written here,
    // as JUCE's own event has 1 and 96 for the last two. JUCE workaround W116 (docs/juce-workarounds.md)
    juce::MidiMessage makeTimeSignature (TimeSignature signature)
    {
        const auto denominator = (unsigned) signature.denominator;
        const juce::uint8 bytes[] { 0xff,
                                    0x58,
                                    4,
                                    (juce::uint8) signature.numerator,
                                    (juce::uint8) std::countr_zero (denominator),
                                    (juce::uint8) (96 / denominator),
                                    8 };
        return { bytes, (int) std::size (bytes), 0.0 };
    }

    // The time signatures of a part of the song: the one there is where it starts, from its start, and each change in it.
    void writeTimeSignatures (TrackEvents& events, const Song& song, BeatRange range, Ticks ticks)
    {
        const auto changes = getTimeSignatureChanges (song);
        std::map<std::int64_t, TimeSignature> signatures { { 0, changes.front().signature } }; // the last counts at each tick

        for (size_t i = 1; i < changes.size() && changes[i].beat < range.getEnd(); ++i)
            signatures[std::max<std::int64_t> (0, ticks.at (changes[i].beat.inBeats()))] = changes[i].signature;

        for (const auto& [tick, signature] : signatures)
            events.add (tick, makeTimeSignature (signature));
    }

    // The sections that start in a part of the song, as markers.
    void writeSections (TrackEvents& events, const Song& song, BeatRange range, Ticks ticks)
    {
        for (const auto& section : getSections (song))
            if (range.contains (section.range.getStart()) && section.name.isNotEmpty())
                events.add (ticks.at (section.range.getStart().inBeats()), juce::MidiMessage::textMetaEvent (6, section.name));
    }
} // namespace

std::vector<MidiFileTrack> getMidiFileTracks (const Song& song, BeatRange range)
{
    std::vector<MidiFileTrack> tracks;

    for (const auto track : getTrackIDs (song))
    {
        if (isTrackMuted (song, track, true) || isSilencedBySolo (song, track) || isOwnSoundCutBySolo (song, track))
            continue;

        const auto clips = getClipValues (song, track);

        if (std::none_of (clips.begin(), clips.end(),
                          [&] (const ClipValue& clip) { return ! clip.muted && hasNoteIn (song, clip, range); }))
            continue;

        MidiFileTrack made { .name = getTrackName (song, track) };

        for (const auto& clip : clips)
            if (clip.isMidi() && ! clip.muted)
                made.clips.push_back (clip.id);

        tracks.push_back (std::move (made));
    }

    return tracks;
}

MidiFileMade makeMidiFile (const Song& song, const juce::String& name, const std::vector<MidiFileTrack>& tracks, BeatRange range)
{
    jassert (isMainThread() && ! range.isEmpty());

    const Ticks ticks { range.getStart().inBeats() };
    const auto end = ticks.at (range.getEnd().inBeats());
    MidiFileMade made;
    juce::MidiFile file;
    file.setTicksPerQuarterNote (ticksPerBeat);

    TrackEvents first (name);
    writeTimeSignatures (first, song, range, ticks);
    writeTempos (first, song, range, ticks);
    writeSections (first, song, range, ticks);
    first.writeInto (file, end);

    for (const auto& track : tracks)
    {
        TrackEvents events (track.name);
        writeNotes (events, collectNotes (song, track.clips, range, made.numSlides), ticks, made);
        events.writeInto (file, end);
    }

    juce::MemoryOutputStream out (made.bytes, false);
    file.writeTo (out, 1); // several tracks that play together
    return made;
}

juce::StringArray describeDifferences (const MidiFileMade& made)
{
    juce::StringArray sentences;

    if (made.numSlides > 0)
        sentences.add (words::slides (made.numSlides));

    if (made.numPortamento > 0)
        sentences.add (words::portamento (made.numPortamento));

    return sentences;
}

//==============================================================================
bool canExportSelectedNotes (const Selection& selection)
{
    const auto* song = selection.getSong();

    if (song == nullptr)
        return false;

    const auto clips = selection.getClips();
    return std::any_of (clips.begin(), clips.end(),
                        [song] (ClipID id)
                        {
                            const auto clip = getClipValue (*song, id);
                            return clip.has_value() && hasNoteIn (*song, *clip, getClipRange (*clip));
                        });
}

MidiFileOfClips makeFileOfSelectedNotes (const Selection& selection)
{
    const auto& song = *selection.getSong();
    std::vector<MidiFileTrack> tracks;
    std::optional<BeatRange> range;
    TrackID last;

    for (const auto id : getSelectedClips (selection)) // track by track, each one's from its first on
    {
        const auto clip = getClipValue (song, id);

        if (! clip.has_value() || ! clip->isMidi())
            continue;

        if (tracks.empty() || clip->track != last)
            tracks.push_back ({ .name = getTrackName (song, clip->track) });

        tracks.back().clips.push_back (id);
        last = clip->track;
        range = range.has_value() ? range->getUnionWith (getClipRange (*clip)) : getClipRange (*clip);
    }

    jassert (range.has_value());

    if (! range.has_value())
        return {};

    if (tracks.size() == 1 && tracks.front().clips.size() == 1)
        tracks.front().name = getClipName (song, tracks.front().clips.front());

    MidiFileOfClips file { .name = tracks.size() == 1 ? tracks.front().name : song.getFile().getFileNameWithoutExtension() };
    file.made = makeMidiFile (song, file.name, tracks, *range);
    return file;
}

juce::Result writeNewMidiFile (const MidiFileOfClips& file, const juce::File& folder, juce::File& written)
{
    const auto usable = makeUsableFileName (file.name.trim());
    const auto name = usable.isNotEmpty() ? usable : juce::String (words::unnamed);
    folder.createDirectory();
    written = folder.getChildFile (name + ".mid");

    for (auto number = 2; written.exists(); ++number)
        written = folder.getChildFile (name + " " + juce::String (number) + ".mid");

    return writeWholeFile (written, file.made.bytes.getData(), file.made.bytes.getSize()).wasOk()
               ? juce::Result::ok()
               : juce::Result::fail (writing::couldntWrite (written.getFileName()));
}
} // namespace phazite
