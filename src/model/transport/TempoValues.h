// SPDX-License-Identifier: AGPL-3.0-or-later
// The tempo's limits, the time signature and the song's bars, as plain values (Tempo.h changes them; TransportModel.h
// shows them). Places and lengths count beats, quarter notes whatever the time signature (Beats.h), and a tempo counts
// them a minute.
#pragma once

#include "model/base/Beats.h"

#include <algorithm>
#include <array>
#include <vector>

namespace phazite
{
// The tempo's limits, in beats (quarter notes) per minute.
inline constexpr double minTempo = 20.0, maxTempo = 300.0;

// A time signature sets two things only: how long a bar is, and its own beat, the note it counts, which the grid, the
// inspector's bar and beat, the count-in and the metronome go by.
struct TimeSignature
{
    int numerator = 4;   // beats in a bar
    int denominator = 4; // the note that counts as a beat: 4 for a quarter note, 8 for an eighth

    // How long its beat is, and its bar, numerator of them, in quarter notes: 4 / denominator, and numerator x 4 /
    // denominator (an eighth and three quarter notes in 6/8, an eighth and three and a half in 7/8, a half and four in 2/2).
    constexpr BeatDuration getBeatLength() const noexcept { return BeatDuration::fromBeats (4.0 / std::max (1, denominator)); }
    constexpr BeatDuration getBarLength() const noexcept { return getBeatLength() * (double) std::max (1, numerator); }

    bool operator== (const TimeSignature&) const = default;
};

// Whether Phazite takes it: 1 to 32 beats of a half, quarter, eighth or sixteenth note.
bool isValid (TimeSignature);

// The time signatures that menus offer, as most DAWs do.
inline constexpr std::array<TimeSignature, 8> commonTimeSignatures {
    { { 2, 4 }, { 3, 4 }, { 4, 4 }, { 5, 4 }, { 6, 8 }, { 7, 8 }, { 9, 8 }, { 12, 8 } }
};

// The tempo map: each tempo and time signature from a beat on, in the song's order, the first at its start. A song
// without one is at 120 BPM in 4/4.
struct TempoChange
{
    BeatPosition beat {};
    double bpm = 120.0;

    // The line to the next tempo, as an automation point's (AutomationValues.h): 1 holds this tempo and then jumps to the
    // next (a step, as tempo changes start), -1 jumps to it at once, 0 ramps straight to it, and toward -maxBend or maxBend
    // the ramp bends one way or the other, still running from this tempo to the next. Bent further, short of a step, it holds
    // one of the two for a part of the way: a file can bring such a ramp, which plays so, but no edit bends one that far.
    float curve = 1.0f;

    static constexpr float maxBend = 0.5f; // the most an edit bends a ramp (engine/automation/Curve.h)

    // The least a tempo that is moved keeps from those beside it, so that they keep their order: a 64th of a beat. One that is
    // added, or that a file brings, may be nearer.
    static constexpr BeatDuration minGap = BeatDuration::fromBeats (1.0 / 64.0);

    bool operator== (const TempoChange&) const = default;
};

// A ramp's curve: straight; and the step that new tempo changes start as.
inline constexpr float tempoRamp = 0.0f, tempoJump = 1.0f;

struct TimeSignatureChange
{
    BeatPosition beat {};
    TimeSignature signature {};

    bool operator== (const TimeSignatureChange&) const = default;
};

// The song's bars, numbered from 0 at its start, as its time signatures lay them out: each change of the time signature
// starts a bar, the one before it ending there, however short it is then, and the bars before the song's start (below 0) go
// back in its first. A place's bar is found by halving, as cheap in a song of many changes as in one of none.
class Bars
{
public:
    Bars(); // 4/4 throughout
    explicit Bars (const std::vector<TimeSignatureChange>&);

    // The same bars as an editor counts them whose bar 1 isn't the song's (the piano roll's is its clip's start): bar 0 starts
    // at a beat of the song's, in the time signature there, and each change after it starts a bar, as in the song. Their beats
    // count from there too.
    Bars startingAt (BeatPosition origin) const;

    // Its time signatures, each from its beat until the next, the first from the start; of two given at one beat, the later.
    const std::vector<TimeSignatureChange>& getTimeSignatures() const noexcept { return signatures; }
    size_t findTimeSignatureAt (BeatPosition) const; // its place among them
    TimeSignature getTimeSignatureAt (BeatPosition) const;

    int getBarAt (BeatPosition) const; // within maxBars either way

    // Far more bars than a song holds (a million beats in sixteenths' bars, four million), so few that counting on from one
    // (+1, or times a grid's bars) never overflows an int.
    static constexpr int maxBars = 1 << 26;
    BeatPosition getBarStart (int bar) const;

    // How long the bar that is there is, and its time signature's beat, in quarter notes (TimeSignature's lengths).
    BeatDuration getBarLength (BeatPosition) const;
    BeatDuration getBeatLength (BeatPosition) const;

    // How far into the song a beat is in bars, with the part of its bar it is through: 2.5 half way through bar 2.
    double getBarsAt (BeatPosition) const;

    // The place so many bars after another (before it, below 0), what a length in bars reaches: the same place in its bar, its
    // first beat or two beats in, however long each bar between is. A part of a bar on from there goes as far as the time
    // signature there makes it, two beats for half of one in 4/4, and no further than the next bar's place.
    BeatPosition getPlaceAfter (BeatPosition from, double bars) const;

    // The most whole bars after a place, counted so, that end at or before a later one.
    int countBars (BeatPosition from, BeatPosition to) const;

private:
    // From each time signature's start, bars of its length.
    struct Run
    {
        double startBeat = 0.0;
        int firstBar = 0;
        double barLength = 4.0; // the signature's, in quarter notes
    };

    std::vector<TimeSignatureChange> signatures;
    std::vector<Run> runs; // one for each of them
    size_t findRunAtBeat (double) const;
    size_t findRunOfBar (int) const;
};

// What a change of the song's tempo stretches (docs/design.md, section 4): each sample (audio clip) that follows the
// tempo, and the song's patterns (MIDI clips) unless they keep their speed. A stretched clip plays faster or slower with
// the tempo; one that isn't keeps its speed. Either way each clip starts on the same beat.
struct TempoStretch
{
    int samples = 0;            // in the song
    int samplesFollowing = 0;   // of them, those that follow the tempo
    int patterns = 0;           // in the song
    bool patternsFollow = true; // or keep their speed

    bool operator== (const TempoStretch&) const = default;
};
} // namespace phazite
