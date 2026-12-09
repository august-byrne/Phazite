// SPDX-License-Identifier: AGPL-3.0-or-later
// A track's modulator or macro in Phazite's engine: a modulator's DSP (devices/modulation/Modulators.h), with its
// parameters' values set by hand, its steps and its switch, or a macro's value, which the message thread sets one at a
// time without building anything, or its automation's; its value on each control point of a block, which what it
// modulates reads (one every 32 samples of the song while it plays, of time while it is stopped); and its values as it
// played them, which its editor shows. Kept by its ID from one plan to the next, so that it runs on through an edit.
#pragma once

#include "devices/modulation/Modulators.h"

#include <array>
#include <atomic>
#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <span>
#include <vector>

namespace phazite::engine
{
class Curve;

class ModulatorNode
{
public:
    explicit ModulatorNode (devices::ModulatorKind); // a modulator
    ModulatorNode();                                 // a macro

    bool isMacro() const noexcept { return ! modulator.has_value(); }
    std::optional<devices::ModulatorKind> getKind() const noexcept;

    // Message thread: a parameter's value (by its place in devices::getModulatorParameters()), a step's (-1 to 1), its
    // switch; or a macro's value (0 to 1).
    void setParameter (int index, float value) noexcept;
    void setStep (int index, float value) noexcept;
    void setOn (bool) noexcept;
    bool isOn() const noexcept { return on.load (std::memory_order_relaxed); }
    void setMacroValue (float) noexcept;

    // Message thread: whether a macro's automation is being written by hand (its track's Touch, Latch or Write), when it plays
    // its value set by hand rather than its curve's, as a device's parameter does (DeviceNode::setWriting()).
    void setWriting (bool) noexcept;

    // Before playback, off the audio thread: for blocks of up to so many samples; its random numbers from a seed.
    void prepare (double sampleRate, int maximumBlockSize, std::uint32_t seed);

    // Audio thread. A note started on its track, before a control point; the sound of its track, after its fader, for an
    // envelope follower.
    void noteOn (int pitch, int velocity) noexcept;
    void listen (const float* const* channels, int numChannels, int numSamples) noexcept;

    // Audio thread: its values on the control points of a block, so many from the one at or before the block's start
    // (numbered on their grid: the song's while it plays, time's while it is stopped), each where the song is there, the
    // notes started before each given to it first. A point it gave in the last block is given again as it was. A macro with
    // automation (its curve, of positions 0 to 1, or none), but while it is written by hand, takes its curve's value at
    // each point's beat, the same at any block size; else it glides to its value set by hand over the block.
    struct Point
    {
        std::int64_t index = 0;
        devices::SongPlace place;
        int sample = 0; // from the block's start, where the point is (0 for one before it)
    };

    struct NoteStart
    {
        int sample = 0, pitch = 0, velocity = 0;
    };

    void play (std::span<const Point> points, std::span<const NoteStart> notes, double secondsPerPoint,
               const Curve* automation = nullptr) noexcept;
    std::span<const float> getValues() const noexcept { return { values.data(), (size_t) numValues }; }

    // Its values from the first of the points given on, found among those it played by their numbers: what reads it over
    // a stretch that starts after the one it was played over (the rest of a stretch whose start was made ahead) reads the
    // values of its own points; and over one it was played past (made ahead), those it kept of them (keepPlayed()).
    // Points that start where it played from, or before, but not kept, read its values from the first.
    std::span<const float> getValues (std::span<const Point> points) const noexcept
    {
        if (! points.empty() && points.front().index < firstIndex && holds (points))
            return { past.data() + getPastSlot (points.front().index), points.size() };

        const auto offset = getOffset (points);
        return { values.data() + offset, (size_t) numValues - offset };
    }

    // The engine's, for a track whose sound may be made ahead (its state has a ring), after each play(): its values kept by
    // their points' numbers, going on from those kept before where its points do (the next stretch, or one that goes back
    // within them, as the rest of a stretch whose start was made ahead does), as many as the ring holds ahead of where the
    // audio device reads (AheadSound::getRoom()); and whether it holds a stretch's points, kept since it last played them.
    // So what reads it over a stretch it was played past, where its track no longer plays ahead (its fader, which follows
    // it from then on), reads what it played there. A loop gone round within them keeps the values played at the same
    // place in the round after: the same, but for a modulator that runs free.
    void keepPlayed() noexcept;
    bool holds (std::span<const Point>) const noexcept;

    // The engine's: the clock (the samples the engine has played since it started) it was played to last, by whichever
    // thread played its track; and, where it was played for a whole stretch before the stretch's devices played (a track
    // whose sound was made ahead in a plan in which it doesn't play ahead: Engine::playOwnSoundOrAhead()), the clock its
    // values hold to, before which they don't play it again.
    std::int64_t playedTo = 0, heldTo = 0;

    // Where what a modulator moves reads its own automation in a block, while the song plays: at its beat as the block
    // starts (the song's, less the latency before it), plus a control point's samples from the block's start times the
    // block's beats per sample, the sum a device (DeviceRunner), a fader (Channel), a send (SendLevel) and a chain work out
    // for their own curves. None, no beats per sample, while the song is stopped.
    struct Reading
    {
        double beat = 0.0, beatsPerSample = 0.0;
        std::int64_t sample = 0; // the block's first sample on the song's grid
    };

    // Audio thread, after play(), on the same points: its values as what it moves reads them. A macro that played its
    // automation in this block gives its curve's value where the target reads its own automation, so that a sweep drawn
    // on a macro meets the sound as one drawn on what it turns does, to the sample, however late the sound comes into it;
    // any other, a macro written by hand, and any while the song is stopped, its values as played. Into the room given,
    // or, without room for them all, its values as played; and one point's alone, for what adds them up (a fader's
    // modulation).
    std::span<const float> getValuesLate (const Curve* automation, std::span<const Point> points, const Reading&,
                                          std::span<float> room) const noexcept;
    float getValueLate (const Curve* automation, std::span<const Point> points, const Reading&, size_t point) const noexcept;

    // Any thread: its value as it played it last; and the message thread, its values over the last seconds, oldest first,
    // a hundred a second.
    float getValue() const noexcept { return now.load (std::memory_order_relaxed); }
    std::vector<float> getHistory (double seconds) const;

private:
    std::optional<devices::Modulator> modulator;
    std::unique_ptr<std::atomic<float>[]> parameters;
    std::array<std::atomic<float>, devices::Modulator::maxSteps> steps;
    std::atomic<bool> on { true };
    std::atomic<float> macroValue { 0.0f };
    std::atomic<bool> writing { false };
    static_assert (std::atomic<float>::is_always_lock_free);

    // The audio thread's: its parameters and steps for a block, its values on the block's points, the last two points it
    // gave (a block that ends between points gives the one after its end, and the next block starts from the one before),
    // given again as they were, and a macro's value as the last block ended (which it glides on from).
    std::vector<float> blockParameters, blockSteps, values;
    int numValues = 0;
    static constexpr std::int64_t noPoint = std::numeric_limits<std::int64_t>::min() / 2;
    std::int64_t lastIndex = noPoint;
    std::array<float, 2> lastValues {};
    std::int64_t firstIndex = 0; // the number of the first point it played last
    size_t getOffset (std::span<const Point>) const noexcept;

    // Its values kept (keepPlayed()): a ring of so many points, twice over, so that any stretch of them reads in one piece;
    // and the numbers of the points it holds, from the first to after the last.
    std::vector<float> past;
    std::int64_t pastRoom = 0, pastFrom = 0, pastTo = 0;
    size_t getPastSlot (std::int64_t index) const noexcept { return (size_t) (((index % pastRoom) + pastRoom) % pastRoom); }
    float lastMacro = 0.0f;
    bool macroStarted = false, playedAutomation = false; // a macro's values in this block its curve's

    // What it played, a hundred values a second, for its editor: written by the audio thread, read by the message thread.
    static constexpr int historySize = 300, historyRate = 100;
    std::unique_ptr<std::atomic<float>[]> history;
    std::atomic<int> historyEnd { 0 };
    std::atomic<float> now { 0.0f };
    double sampleRate = 44100.0, sinceHistory = 0.0;
};
} // namespace phazite::engine
