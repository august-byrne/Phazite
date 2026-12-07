// SPDX-License-Identifier: AGPL-3.0-or-later
// An instrument's voices, held in place, and what every instrument decides alike about them: which voice a new note takes,
// how a voice taken from the note it played fades that note out, and which of them sound.
//
// - The first numPlaying voices play notes; as many places again hold copies of voices taken for new notes, each fading out
//   what it played, so that a chord that takes several voices at once fades each of them out.
// - A new note takes the first free voice among those that play notes (find()); with none free, the one the instrument takes
//   first (its Traits::takesBefore(), an order: the first of two it ranks alike).
// - A taken voice (take()) is copied to the first place that fades nothing, or else to the quietest place (Traits::getLoudness()),
//   among the first so many places, and what was there is cut; the copy fades out in a straight line, a step a sample, the step given (or its own, where it already
//   faded faster: a note cut as playback stopped), and the voice is left at its full level, fading nothing, for the new note.
//   Every place is prepared as the voices are, so that a copy reuses what its place holds and allocates nothing.
// - The notes are numbered as they start (stamp()), for the order the instrument takes them in.
// - The instrument plays its voices itself, iterating them directly (begin(), end()), so that the pool adds nothing to its
//   loops; forEachSounding() is for what goes over those that sound outside them.
//
// What it asks of the instrument: its Traits, with static bool isFree (const Voice&) (it plays nothing), static bool
// takesBefore (const Voice& a, const Voice& b) (a new note takes a before b) and static float getLoudness (const Voice&) (how
// loud its copy still is, as a place fades it), and if it wants to hear of it, static void cut (Voice&) (what a place holds,
// sounding or not, is cut, its place taken by another); and a Voice with float fade and fadeStep (its fade's level from 1, and its
// step down a sample while it fades out, 0 while it doesn't) and std::uint64_t started (its note's number).
#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace phazite::devices
{
template <typename Voice, typename Traits, std::size_t numPlaying>
class VoicePool
{
public:
    static constexpr std::size_t numPlaces = numPlaying; // places for copies fading out: a chord's worth at once

    // Every voice: those that play notes, then the places that fade out what was taken.
    Voice* begin() noexcept { return voices.data(); }
    Voice* end() noexcept { return voices.data() + voices.size(); }
    const Voice* begin() const noexcept { return voices.data(); }
    const Voice* end() const noexcept { return voices.data() + voices.size(); }
    static constexpr std::size_t size() noexcept { return numPlaying + numPlaces; }
    Voice& operator[] (std::size_t index) noexcept { return voices[index]; }
    const Voice& operator[] (std::size_t index) const noexcept { return voices[index]; }

    // Those that play notes.
    std::span<Voice> playing() noexcept { return { voices.data(), numPlaying }; }
    std::span<const Voice> playing() const noexcept { return { voices.data(), numPlaying }; }

    // A voice for a new note: a free one, or else the one to take (take() it before it starts the note); among the first
    // `among` of those that play notes, for an instrument that plays fewer in some of its modes.
    Voice& find (std::size_t among = numPlaying) noexcept
    {
        const auto chosenFrom = playing().first (std::clamp<std::size_t> (among, 1, numPlaying));

        for (auto& voice : chosenFrom)
            if (Traits::isFree (voice))
                return voice;

        auto* chosen = &voices[0];

        for (auto& voice : chosenFrom.subspan (1))
            if (Traits::takesBefore (voice, *chosen))
                chosen = &voice;

        return *chosen;
    }

    // A voice taken from the note it plays: a copy fades it out, a step a sample, while the voice, at its full level, is free
    // to start another note; in one of the first `among` places, for an instrument that uses fewer in some of its modes.
    // Returns the copy, for what the instrument changes in it.
    Voice& take (Voice& voice, float fadeStep, std::size_t among = numPlaces) noexcept
    {
        const auto placesEnd = numPlaying + std::clamp<std::size_t> (among, 1, numPlaces);
        auto* place = &voices[numPlaying];

        for (auto i = numPlaying; i < placesEnd && ! Traits::isFree (*place); ++i)
            if (const auto& each = voices[i]; Traits::isFree (each) || Traits::getLoudness (each) < Traits::getLoudness (*place))
                place = &voices[i];

        auto& copy = *place;

        // What was there is cut, still fading or not: an instrument whose voices tell what they read that they end hears of
        // it, as a copy that sounds no more may still hold what it read.
        if constexpr (requires { Traits::cut (copy); })
            Traits::cut (copy);

        copy = voice;
        copy.fadeStep = std::max (copy.fadeStep, fadeStep);
        voice.fade = 1.0f;
        voice.fadeStep = 0.0f;
        return copy;
    }

    // Numbers a note as it starts: later notes have higher numbers.
    void stamp (Voice& voice) noexcept { voice.started = ++numStarted; }

    std::uint64_t getNumStarted() const noexcept { return numStarted; }

    // Its notes are numbered from the start again (as playing them is: every voice silent).
    void restartCount() noexcept { numStarted = 0; }

    // Each voice that sounds, in order: those that play notes, then the places' copies.
    template <typename Action>
    void forEachSounding (Action&& action)
    {
        for (auto& voice : voices)
            if (! Traits::isFree (voice))
                action (voice);
    }

    template <typename Action>
    void forEachSounding (Action&& action) const
    {
        for (const auto& voice : voices)
            if (! Traits::isFree (voice))
                action (voice);
    }

private:
    std::array<Voice, numPlaying + numPlaces> voices; // each as its type's members start it
    std::uint64_t numStarted = 0;
};

// The keys held down in mono mode, oldest first, so that the voice goes back to the one held before as the newest comes up.
template <int most>
class HeldKeys
{
public:
    // A key down: on top of those held, once; with as many held as it keeps, in the place of the one pressed last.
    void press (int note) noexcept
    {
        remove (note);
        count = std::min (count, most - 1);
        keys[(std::size_t) count++] = note;
    }

    // A key up.
    void release (int note) noexcept { remove (note); }

    void clear() noexcept { count = 0; }
    bool isEmpty() const noexcept { return count == 0; }
    int getNewest() const noexcept { return keys[(std::size_t) count - 1]; }

private:
    std::array<int, (std::size_t) most> keys {};
    int count = 0;

    void remove (int note) noexcept
    {
        auto kept = 0;

        for (int i = 0; i < count; ++i)
            if (keys[(std::size_t) i] != note)
                keys[(std::size_t) kept++] = keys[(std::size_t) i];

        count = kept;
    }
};
} // namespace phazite::devices
