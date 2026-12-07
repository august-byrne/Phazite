// SPDX-License-Identifier: AGPL-3.0-or-later
// Phazite's Time: an effect that plays the sound's time otherwise, in three modes, while Engage is on (off, the sound
// passes as it comes; every change of it crossfades, at the next sample):
// - Half Speed: the sound in loops of a note value, each played from its start at a fraction of the speed, lower in pitch by
//   as much, as a tape slowed down: a loop of a bar at 1/2 plays the bar's first half over the whole bar. While the song
//   plays the loops lie on its grid (a bar's loop starts on the bar), and it records all the while, so that Engage turned on
//   in the middle of a loop plays the loop from its start as it would have; stopped, they start as Engage goes on.
// - Stutter: the slice of a note value that came in as Engage went on repeats, the first pass heard as it came; with Every,
//   a new slice is taken at each such grid line, so that each stretch is filled with repeats of its own first slice. Each
//   repeat sounds for the Gate's share of it, faded in and out within it, and goes up or down in pitch from the one before,
//   to the Pitch at the end of the stretch (or after 16 repeats without Every). A repeat reads its slice alone: one faster
//   than the sound reaches the slice's end before its own and starts the slice again there, crossfaded.
// - Tape Stop: the sound slows to a stop over a time or a note value, its pitch and its level falling with the speed (as a
//   tape's head gives less as it slows), along a Curve, and stays silent; released, it starts again over the Start, its
//   speed rising past the sound's and back so that it plays what came in from the release on, catching up, and ends in
//   time with the song exactly, no later sound lost or played twice.
// It reads between samples by a windowed sinc (dsp/SincReader.h), which neither dulls nor folds back what it reads, from
// two takes of what came in, eight seconds each, one recorded while the other is still heard fading out. It has no latency.
// Its place on the song's grid comes from the block's song place; a jump (a loop going round, the playhead moved) starts the
// loop, the slice or the tape's curve anew there, crossfaded, so that nothing from before the jump plays as if it were new.
// The song further on than the last block ended, while it plays, after so long a silence that its runner could have let it
// rest, is the time it rested: it takes that time as the silence a render played it, its loops and slices going on along
// the grid (a tempo ramping through it followed), so that what it plays after is what a render plays. Further on without
// that silence (the latency before it fell) is a jump.
#pragma once

#include "devices/core/DeviceInfo.h"
#include "devices/core/LiveValue.h"
#include "devices/core/Processor.h"
#include "devices/dsp/NoteValues.h"
#include "devices/dsp/SincReader.h"

#include <array>
#include <cstdint>
#include <limits>
#include <vector>

namespace phazite::devices
{
class Time final : public Processor
{
public:
    static constexpr const char* typeID = "phaziteTime";

    enum Parameter
    {
        mode,
        engage,
        loop,
        speed,
        smooth,
        slice,
        every,
        gate,
        pitch,
        stopSync,
        stopNote,
        stop,
        start,
        curve,
        mix,
        numParameters
    };

    enum class Mode
    {
        halfSpeed,
        stutter,
        tapeStop
    };

    enum class Speed
    {
        quarter,
        half,
        twoThirds,
        threeQuarters
    };

    enum class Every
    {
        off,
        quarter,
        half,
        bar,
        twoBars
    };

    static const DeviceInfo info;

    // The note values its Loop and its Stop take: the shared list's (dsp/NoteValues.h), from a 32nd note to four bars; and
    // its Slice's, to a bar.
    static constexpr int numNoteValues = 16;
    static constexpr int numSliceValues = 14;

    Time();

    void prepare (double sampleRate, int maximumBlockSize) override;
    void reset() override;
    Played process (const ProcessContext&) override;
    double getTailSeconds() const override { return tailSeconds; }

    // What its values mean, for its editor and its tests: a Speed's share of the sound's (1/2: 0.5); the stretch an Every
    // fills (none for Off); a repeat's speed, the first pass being 0, of so many in a stretch, to a pitch in semitones at the
    // last; a tape's speed along its stop's curve (from 1 to 0, u from 0 to 1, the Curve from -1 to 1) and how far it has
    // read by then, in the stop's lengths; and along its start, from a speed at the release (rising past 1 and back, so that
    // it has read the whole start's length at its end), and how far it has read.
    static double getSpeedRatio (Speed) noexcept;
    static dsp::NoteLength getEveryLength (Every) noexcept;
    static double getRepeatSpeed (int repeat, int stretchRepeats, double semitones) noexcept;
    static double getStopSpeed (double u, double curve) noexcept;
    static double getStopDistance (double u, double curve) noexcept;
    static double getStartSpeed (double u, double fromSpeed) noexcept;
    static double getStartDistance (double u, double fromSpeed) noexcept;

    // The longest stop, in seconds, at a Curve and a rate: so long that what it reads, at most a take, fits the take (a stop in
    // time with a slow song is cut to it).
    static double getLongestStopSeconds (double curve, double sampleRate) noexcept;

    static constexpr double takeSeconds = 8.0;     // how much of what came in each take holds
    static constexpr double switchSeconds = 0.005; // a jump's crossfade, a change of mode's, and a tape released mid-stop
    static constexpr double shortestFade = 0.001;  // Smooth's fade at 0 %, just enough not to click
    static constexpr double longestFade = 0.05;    // and at its longest
    static constexpr int repeatsWithoutEvery = 16; // the stretch Pitch takes to reach its amount, without Every

    // For its editor, as it plays (devices/core/LiveValue.h): how far through the loop, the stretch of repeats, or the tape's
    // stop or start it is (0 to 1); the speed it reads at now (1 as the sound comes); and how much of what it plays is its
    // effect (0: the sound as it comes, while not engaged).
    const LiveValue& getProgress() const noexcept { return progress; }
    const LiveValue& getSpeedNow() const noexcept { return speedNow; }
    const LiveValue& getEngagedShare() const noexcept { return engagedShare; }

private:
    // A voice that reads a take: at a steady speed from a place in it (a loop, a pass of the slice), or along a tape's stop or
    // start; faded in and out as it is told. A repeat reads its slice alone (wrap, its length): in passes of it, the next
    // starting the slice again `seam` samples before the last reaches its end, the two crossfaded.
    enum class Path
    {
        steady,
        stopping,
        starting
    };

    struct Reader
    {
        bool active = false;
        int take = 0;
        std::int64_t age = 0; // samples since it started
        Path path = Path::steady;
        double from = 0.0;       // where in its take it starts
        double speed = 1.0;      // a steady one's
        double startSpeed = 1.0; // a tape's, as it starts its stop or its start
        double length = 1.0;     // a tape's stop's or start's, in samples
        double curve = 0.0;      // a stop's Curve
        int fadeIn = 0;
        std::int64_t fadeOutAt = std::numeric_limits<std::int64_t>::max();
        int fadeOut = 1;
        double wrap = 0.0; // a repeat's slice, in samples of the take (none: it reads on)
        double seam = 1.0; // and the crossfade between its passes, in samples played

        double getPosition() const noexcept;
        double getSpeed() const noexcept;
        float getGain() const noexcept;
        bool isDone() const noexcept;
    };

    enum class Tape
    {
        running,
        stopping,
        stopped,
        starting
    };

    static constexpr int maxLines = 64;
    static constexpr int maxReaders = 4;

    double sampleRate = 44100.0;
    int capacity = 1;
    std::array<std::array<std::vector<float>, 2>, 2> takes; // [take][channel]
    // Each take's length, as far as it is written, from its start; where it holds what was written, the samples before being
    // silence (what it recorded before it rested, which was); the take what comes in goes into, whether it goes in, and how
    // far (a slice's length, or the take's).
    std::array<int, 2> written {}, origin {};
    int take = 0;
    bool recordingOn = false;
    int recordLimit = 1;
    std::array<Reader, maxReaders> readers {};
    dsp::SincReader sinc;

    bool fresh = true, wasPlaying = false, wasEngaged = false, engagedNow = false;
    std::int64_t clock = 0, nextSongSample = 0; // samples played, and where the song should be next
    Mode playing = Mode::halfSpeed;
    double engagedGain = 0.0; // the effect's share against the sound as it comes

    // Half Speed and Stutter.
    std::int64_t anchor = 0; // where a grid counts from while the song is stopped: where it went on
    int fadeSamples = 1;     // the mode's fade, from Smooth

    // Half Speed.
    bool cycling = false;        // loops go on: while it is engaged, and while the song plays
    std::int64_t cycleStart = 0; // where the loop started
    double cycleSamples = 1.0;   // and how long it lasts
    double loopSpeed = 0.5;

    // Stutter.
    bool stuttering = false;
    int repeat = 0, repeatsInStretch = 0;
    std::int64_t sliceStart = 0, stretchStart = 0, nextRepeat = 0;
    double sliceSamples = 1.0, everySamples = 0.0, repeatSpeed = 1.0;
    float slicePeak = 0.0f;

    // Tape Stop.
    Tape tape = Tape::running;
    int tapeReader = -1;

    // The values of the last block it played, which it had through a rest (a change of them wakes it), and the song's beat
    // and tempo as it started, from which a tempo that ramped through the rest is followed.
    std::array<float, numParameters> lastValues {};
    bool hasLastValues = false;
    double lastBeat = 0.0, lastTempo = 120.0;

    // Whether its runner could have let it rest after the last block, by the runner's own rule (Played::silence,
    // restAfterSeconds): how long what came in and what it played have been silent, and what it said of itself then. A song
    // further on than the last block ended is a rest only where it could have rested; elsewhere (the latency before it fell
    // as the song played) it is a jump.
    std::int64_t quietSamples = 0;
    bool couldRest = false;

    double tailSeconds = 0.0;
    LiveValue progress, speedNow { 1.0f }, engagedShare;

    int getSwitchSamples() const noexcept;
    int getFadeSamples (double cycle, float smoothValue) const noexcept;
    double getSamples (dsp::NoteLength, const ProcessContext&) const noexcept;
    double getStopSamples (const ProcessContext&) const noexcept;

    int startReader (const Reader&) noexcept;
    void fadeOutReaders (int over) noexcept;
    void silenceReaders() noexcept;
    int startTake() noexcept;
    void readTake (int which, double position, double step, float& left, float& right) const noexcept;
    void addRead (const Reader&, float& left, float& right) const noexcept;
    bool othersSound (int except) const noexcept;
    void fadeOutReadersAt (std::int64_t offset, int over) noexcept;
    void advanceReaders (std::int64_t by) noexcept;
    bool getGridPlace (const ProcessContext&, dsp::NoteLength, double& first, double& step) const noexcept;
    int findLines (const ProcessContext&, dsp::NoteLength, std::array<int, maxLines>& lines) const noexcept;
    std::int64_t findLastLine (const ProcessContext&, dsp::NoteLength, ProcessContext& atLine) const noexcept;
    void countQuiet (const ProcessContext&, bool quietIn, const Played&) noexcept;
    std::int64_t getPassFadeOutAt (const ProcessContext&) const noexcept;
    Reader makeRepeatReader (const ProcessContext&) const noexcept;
    void countRepeats (std::int64_t sinceSlice, const ProcessContext&) noexcept;

    void startMode (const ProcessContext&, int fadeIn);
    void stopMode() noexcept;
    void startLoop (const ProcessContext&, int fadeIn);
    void takeSlice (const ProcessContext&);
    void startSlice (const ProcessContext&, int fadeIn);
    void startRepeat (const ProcessContext&);
    void startStop (const ProcessContext&, int fadeIn);
    void startStart (const ProcessContext&);
    void jump (const ProcessContext&);
    void engageChanged (const ProcessContext&);
    void passSilence (const ProcessContext&, std::int64_t gap);
    void passSilenceInLoops (const ProcessContext&, std::int64_t gap);
    void passSilenceInSlices (const ProcessContext&, std::int64_t gap);
    void passSilenceOnTape (std::int64_t gap);
    void updateTail (const ProcessContext&);
    void updateLiveValues() noexcept;
};

// Its enum of its parameters, which editors name them by (DeviceParameter.h).
template <>
inline constexpr bool namesParameters<Time::Parameter> = true;
} // namespace phazite::devices
