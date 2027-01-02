// SPDX-License-Identifier: AGPL-3.0-or-later
#include "NoteSequence.h"

#include <algorithm>
#include <array>
#include <iterator>

namespace phazite::engine
{
namespace
{
    using Type = devices::NoteEvent::Type;

    constexpr int holdPedals[] { 64, 66, 69 }; // the controllers that hold notes whose keys came up: sustain, sostenuto, hold 2

    // At the same beat: notes end first, then controllers change (the channel's pressure too, and a bank select), then the
    // program, then notes start, then a note's pressure (after its start) and what sounds slides.
    int getOrder (Type type)
    {
        switch (type)
        {
            case Type::noteOff:
            case Type::allNotesOff:
                return 0;
            case Type::controller:
            case Type::pitchBend:
            case Type::channelPressure:
                return 1;
            case Type::programChange:
                return 2;
            case Type::noteOn:
            case Type::portamentoOn:
                return 3;
            case Type::aftertouch:
            case Type::slide:
                return 4;
        }

        return 3;
    }

    // A note's key among a channel's notes and the other channels': its channel and pitch.
    size_t getNoteKey (int channel, int pitch)
    {
        return (size_t) (channel & 15) * 128 + (size_t) std::clamp (pitch, 0, 127);
    }
} // namespace

NoteSequence::NoteSequence (std::vector<Note> allNotes, std::vector<Control> controls)
    : notes (std::move (allNotes))
{
    // The slide notes play no notes of their own.
    std::vector<Note> slides;
    std::copy_if (notes.begin(), notes.end(), std::back_inserter (slides), [] (const Note& note) { return note.slide; });
    std::erase_if (notes, [] (const Note& note) { return note.slide; });

    std::stable_sort (notes.begin(), notes.end(), [] (const Note& a, const Note& b) { return a.start < b.start; });

    // A pitch that starts again on its channel while it sounds there ends there first.
    std::array<Note*, 16 * 128> sounding {};

    for (auto& note : notes)
    {
        note.pitch = std::clamp (note.pitch, 0, 127);
        note.channel &= 15;
        auto*& before = sounding[getNoteKey (note.channel, note.pitch)];

        if (before != nullptr && before->end > note.start)
            before->end = note.start;

        before = &note;
    }

    std::erase_if (notes, [] (const Note& note) { return note.end <= note.start; });

    // The marks of the notes sounding: at each, the notes before it that end after its start, those of the mark before
    // that still do and the notes since it.
    std::vector<std::uint32_t> held;

    for (std::size_t mark = 0; mark * markSpacing < notes.size(); ++mark)
    {
        const auto first = mark * markSpacing;

        if (mark > 0)
            for (auto i = first - markSpacing; i < first; ++i)
                held.push_back ((std::uint32_t) i);

        const auto at = notes[first].start;
        std::erase_if (held, [this, at] (std::uint32_t i) { return notes[i].end <= at; });
        markStarts.push_back (heldAtMarks.size());
        heldAtMarks.insert (heldAtMarks.end(), held.begin(), held.end());
    }

    markStarts.push_back (heldAtMarks.size());

    events.reserve (notes.size() * 2 + slides.size() + controls.size());

    for (const auto& note : notes)
    {
        events.push_back ({ note.start, note.portamento ? Type::portamentoOn : Type::noteOn, note.pitch, note.velocity, note.channel });
        events.push_back ({ note.end, Type::noteOff, note.pitch, 0.0f, note.channel });
    }

    for (const auto& slide : slides)
        if (slide.end > slide.start)
            events.push_back ({ slide.start, Type::slide, std::clamp (slide.pitch, 0, 127), (float) (slide.end - slide.start), 0 });

    for (const auto& control : controls)
        events.push_back ({ control.beat, control.type, control.number, control.value, (std::uint8_t) (control.channel & 15) });

    std::stable_sort (events.begin(), events.end(), [] (const Event& a, const Event& b)
                      { return a.beat < b.beat || (! (b.beat < a.beat) && getOrder (a.type) < getOrder (b.type)); });

    // The index of the controllers' values: each that changes anywhere, a slot of its own (in the order they first change),
    // and its changes one after another, in their order: counted, then put in their places. A key's place among its
    // channel's (controlKeysPerChannel): a controller's by its number, then the bend, the channel's pressure, a note's
    // pressure by its note, and the program.
    std::array<int, maximumControlKeys> slotOf;
    slotOf.fill (-1);

    const auto placeOf = [] (Type type, int number) -> int
    {
        if (const auto control = findControl (type, number, 0))
            return (int) *control;

        return type == Type::aftertouch      ? (int) controlsPerChannel + std::clamp (number, 0, 127)
               : type == Type::programChange ? (int) controlsPerChannel + 128
                                             : -1;
    };

    const auto keyOf = [&placeOf] (const Event& event) -> int
    {
        const auto place = placeOf (event.type, event.number);
        return place < 0 ? -1 : (int) (event.channel & 15) * (int) controlKeysPerChannel + place;
    };

    std::vector<std::uint32_t> counts;

    for (const auto& event : events)
    {
        const auto key = keyOf (event);

        if (key < 0)
            continue;

        auto& slot = slotOf[(size_t) key];

        if (slot < 0)
        {
            const auto place = key % (int) controlKeysPerChannel;
            const auto number = place < 128 ? place : (place >= 130 && place < 258 ? place - 130 : 0);

            if (const auto control = findControl (event.type, event.number, event.channel))
                controlsChanged.set (*control);

            slot = (int) controlKeys.size();
            controlKeys.push_back ({ event.type, number, 0.0f, 0.0, false, event.channel });
            counts.push_back (0);
        }

        ++counts[(size_t) slot];
    }

    if (controlKeys.empty())
        return;

    controlStarts.assign (controlKeys.size() + 1, 0);

    for (std::size_t k = 0; k < counts.size(); ++k)
        controlStarts[k + 1] = controlStarts[k] + counts[k];

    controlChanges.resize (controlStarts.back());
    auto placed = std::vector<std::uint32_t> (controlStarts.begin(), controlStarts.end() - 1);

    for (std::size_t i = 0; i < events.size(); ++i)
        if (const auto key = keyOf (events[i]); key >= 0)
            controlChanges[placed[(size_t) slotOf[(size_t) key]]++] = (std::uint32_t) i;
}

std::optional<std::size_t> NoteSequence::findControl (Type type, int number, int channel) noexcept
{
    const auto first = (std::size_t) (channel & 15) * controlsPerChannel;

    if (type == Type::controller)
        return first + (std::size_t) std::clamp (number, 0, 127);

    if (type == Type::pitchBend)
        return first + bendPlace;

    if (type == Type::channelPressure)
        return first + pressurePlace;

    return std::nullopt;
}

NoteSequence NoteSequence::endedAt (double beat) const
{
    std::vector<Note> kept;
    std::vector<Control> controls;

    for (const auto& note : notes)
    {
        if (note.start >= beat)
            break;

        kept.push_back (note);
        kept.back().end = std::min (note.end, beat);
    }

    for (const auto& event : events)
    {
        if (event.beat >= beat)
            break;

        switch (event.type)
        {
            case Type::noteOn:
            case Type::portamentoOn:
            case Type::noteOff:
            case Type::allNotesOff:
                break;
            case Type::slide: // as fast as it was, though the notes it glides let go before it is there
                kept.push_back ({ event.beat, event.beat + (double) event.value, event.number, 0.0f, true });
                break;
            case Type::pitchBend:
            case Type::controller:
            case Type::aftertouch:
            case Type::channelPressure:
            case Type::programChange:
                controls.push_back ({ event.beat, event.type, event.number, event.value, event.channel });
                break;
        }
    }

    forEachControlAt (beat, beat,
                      [&controls, beat] (const ControlAt& control)
                      {
                          const auto holdsNotes =
                              control.type == Type::controller
                              && std::find (std::begin (holdPedals), std::end (holdPedals), control.number) != std::end (holdPedals);

                          if (holdsNotes && control.held && control.value > 0.0f)
                              controls.push_back ({ beat, Type::controller, control.number, 0.0f, control.channel });
                      });

    return { std::move (kept), std::move (controls) };
}

std::size_t NoteSequence::getBytes() const noexcept
{
    return sizeof (*this) + notes.capacity() * sizeof (Note) + events.capacity() * sizeof (Event)
           + controlKeys.capacity() * sizeof (ControlAt)
           + (controlChanges.capacity() + controlStarts.capacity() + heldAtMarks.capacity()) * sizeof (std::uint32_t)
           + markStarts.capacity() * sizeof (std::size_t);
}

std::size_t NoteSequence::findFirstStartingAt (double beat) const noexcept
{
    return (std::size_t) std::distance (
        notes.begin(), std::lower_bound (notes.begin(), notes.end(), beat, [] (const Note& note, double b) { return note.start < b; }));
}

std::size_t NoteSequence::findEvent (double beat) const noexcept
{
    return (std::size_t) std::distance (events.begin(), std::lower_bound (events.begin(), events.end(), beat,
                                                                          [] (const Event& event, double b) { return event.beat < b; }));
}
} // namespace phazite::engine
