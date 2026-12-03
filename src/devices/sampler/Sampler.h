// SPDX-License-Identifier: AGPL-3.0-or-later
// Phazite's sampler (roadmap step 4.6; docs/design.md, section 9): one sound played across the keys, as Ableton's Simpler,
// Logic's Quick Sampler and FL Studio's Sampler and Slicex play one. Three modes:
// - Classic: each note plays the sound at its pitch against the root key, from its start marker to its end, for as long as
//   it is held, through an amp envelope, whose times can follow the key (Key Time, as the FM synth's: shorter up the keys
//   from the root, as a plucked string's are); a loop, crossfaded so that its seam doesn't click, holds it on.
// - One-Shot: each note plays it from its start to its end, however short the note (Trigger) or while it is held (Gate),
//   with a fade in and a fade out, as a drum pad does.
// - Slice: the sound cut where its hits begin (by its transients, a sensitivity choosing how many), into beats, into equal
//   parts, or only where the user put slices; slices put by hand stay whatever slices it, and those it found that were
//   taken away stay away. Each slice is on a note of its own from note 36 up, played at its own pitch, with the fades,
//   triggered or gated, to its end or on through the sound, each cutting off the one before unless choke is off.
// A note can start at a random place in the sound (Start Random, as a synth's random phase: at full, anywhere in
// it), so that no two notes of a steady sound are alike; the places come from a fixed seed, so it renders the same every
// time. Then a resonant filter of any of the types of dsp/MultimodeFilter.h, which softer notes can close (Filter Velocity,
// as the FM synth's), with an envelope of its own, one LFO, and 16 voices, or one in mono mode, legato, gliding between the
// keys held without starting the sound again, as an 808 played as a bass line glides. In poly mode every note takes a voice
// of its own, a key played again too: what still rings of it rings on, a release, a one-shot or a slice that choke leaves
// playing, as the synths' do (devices/synth/Synth.h) and the drum sampler's pads do. The sound reads between its samples by a windowed
// sinc whose cutoff follows its pitch (dsp/SincReader.h), forward or reversed; a sound that is one seamless loop (a factory
// sound made from its spectrum, FactorySamples.h) reads on from its end into its start. The model loads the sound, with
// where its hits begin found as it loads (SampleAnalysis.h), and the sampler swaps it in without the audio thread ever
// waiting or freeing memory.
#pragma once

#include "SampleAnalysis.h"
#include "devices/core/DeviceInfo.h"
#include "devices/core/LiveValue.h"
#include "devices/core/Processor.h"
#include "devices/core/Retiring.h"
#include "devices/core/VoicePool.h"
#include "devices/dsp/ControlGrid.h"
#include "devices/dsp/Envelopes.h"
#include "devices/dsp/MultimodeFilter.h"
#include "devices/dsp/Oscillators.h"
#include "devices/dsp/Random.h"
#include "devices/dsp/SincReader.h"

#include <juce_audio_basics/juce_audio_basics.h>

#include <array>
#include <atomic>
#include <cstdint>
#include <memory>
#include <vector>

namespace phazite::devices
{
class Sampler final : public Processor
{
public:
    static constexpr const char* typeID = "phaziteSampler";
    static constexpr int maxVoices = 16;
    static constexpr int firstSliceNote = 36, maxSlices = 64; // slices on the notes from 36 up, as a drum sampler's pads

    // In the order of the description's parameters, as the editor shows them. Positions in the sound (the markers) are parts
    // of its length, from 0 to 1.
    enum Parameter
    {
        mode, // a Mode
        root, // the note that plays the sound at its own pitch
        transpose,
        fine,
        start,
        startRandom, // how far past the start marker a note may start, at random: at full, anywhere in what it plays
        end,
        reverse,
        loopOn,
        loopStart,
        loopEnd,
        loopCrossfade, // a part of the loop's length, crossfaded at its seam
        playback,      // One-Shot's and Slice's: to the end (Trigger), or while the note is held (Gate)
        fadeIn,        // One-Shot's and Slice's
        fadeOut,       // before the end, and as a gated note lets go
        sliceBy,       // a SliceBy
        sensitivity,   // how many of its transients slice it, from the strongest only to all of them
        sliceDivision, // a note value (dsp/NoteValues.h), slicing by beats
        sliceCount,    // slicing into equal parts
        playThrough,   // a slice plays on past its end, to the end of the sound
        choke,         // a slice cuts off the one playing
        attack,        // Classic's amp envelope
        decay,
        sustain,
        release,
        attackCurve, // how each stage bends (dsp::Adsr::setCurves())
        decayCurve,
        releaseCurve,
        keyTime, // how much shorter the amp envelope's times are each octave up from the root (longer below it): at full, half
        filterOn,
        filterType, // a dsp::FilterMode
        cutoff,
        resonance,
        filterSlope,
        keyTracking,
        filterVelocity, // how far a softer note's cutoff falls: at full, four octaves at velocity 0
        filterEnvelope,
        filterEnvelopeOn,
        filterAttack,
        filterDecay,
        filterSustain,
        filterRelease,
        filterAttackCurve,
        filterDecayCurve,
        filterReleaseCurve,
        lfoOn,
        lfoShape,
        lfoTarget,
        lfoRate,
        lfoDepth,
        voiceMode,
        glide,
        bendRange,
        velocity,
        level,
        numParameters
    };

    enum class Mode
    {
        classic,
        oneShot,
        slice
    };

    enum class SliceBy
    {
        transients,
        beats,
        equal,
        manual // only the slices put by hand
    };

    enum class LfoTarget
    {
        pitch,  // up to a semitone either way
        cutoff, // up to two octaves either way
        level   // tremolo
    };

    static const DeviceInfo info;

    // A sound it plays, at its own sample rate, in mono or stereo, with where its hits begin (SampleAnalysis.h) and, for a
    // loop that says, how many beats it lasts (0 for one that doesn't); and the sound an octave, two and three octaves down,
    // each at half the rate of the one before (dsp::SincReader::halve()), which a voice pitched up an octave or more reads,
    // stepping over fewer samples for the same sound (makeOctaves()). A seamless sound is one loop, which goes on from its
    // end into its start (dsp/SpectralLoop.h makes such): what reads between its samples near either end reads round, so
    // that a loop over the whole of it has no seam at any pitch. Its length is a multiple of 2^numOctaves samples.
    static constexpr int numOctaves = 3;

    struct Sound
    {
        juce::AudioBuffer<float> audio;
        double sampleRate = 48000.0;
        std::vector<Onset> onsets;
        double beats = 0.0;
        bool seamless = false;
        std::array<juce::AudioBuffer<float>, numOctaves> octaves;
    };

    // Makes a sound's octaves from its audio, before anything plays it: a seamless sound's read round its ends, as it plays.
    // Not on the audio thread: a minute of stereo sound takes about 90 ms, less than half the time detectOnsets() takes.
    static void makeOctaves (Sound&);

    // The slices the user put in by hand, and where the slices it found were taken away, as parts of the sound's length from
    // 0 to 1, each in order.
    struct ManualSlices
    {
        std::vector<float> added, removed;
    };

    // Where the sound's slices are, in its samples: count slices, each from bounds[i] to bounds[i + 1]; and which were put
    // in by hand.
    struct Slices
    {
        std::array<int, maxSlices + 1> bounds {};
        std::array<bool, maxSlices + 1> byHand {};
        int count = 0;
    };

    // The slices of what a sound plays (from its start marker to its end) for the parameters' values: at the transients as
    // strong as the sensitivity takes, each beat division at the sound's own tempo (or the song's, for a sound that doesn't
    // say how many beats it lasts), a bar's as long as the song's bar (barLength, in beats), in equal parts or none, less those
    // taken away, with those put in by hand; at most maxSlices, the first at the start. Two closer than samplesApart are
    // one. Real-time safe: the audio thread finds a note's slice with it, the editor draws them and the model edits and
    // writes them.
    static Slices getSlices (const Sound&, const ManualSlices*, std::span<const float> parameters, double tempo, double barLength) noexcept;
    static constexpr int samplesApart = 64;

    Sampler();
    ~Sampler() override;

    // Message thread. What it plays: a sound (nullptr: its default, the first of its factory sounds, FactorySamples.h, which
    // a new sampler plays), and the slices changed by hand (nullptr: none). What it no longer plays is let go of by a later
    // call, once the audio thread can't be using it.
    void setSound (std::shared_ptr<const Sound>);
    void setManualSlices (std::shared_ptr<const ManualSlices>);

    // Message thread: the sound and the slices changed by hand it plays now, for drawing them; the slices nullptr for none.
    // And the sound held, for what draws it over several paints: the sampler lets go of a sound once it plays another.
    const Sound* getSound() const noexcept { return playingSound.get(); }
    std::shared_ptr<const Sound> holdSound() const noexcept { return playingSound; }
    const ManualSlices* getManualSlices() const noexcept { return playingSlices.get(); }

    // Plays a note at the next block as if it came in, and lets it go: for the editor (a slice clicked, the sound played).
    // Message thread, lock-free. One that waited longer than longestAuditionWait for a block is dropped, as the drum
    // sampler's pads are.
    void audition (int note, float strength); // a velocity, from 0 to 1
    void stopAudition (int note);
    bool isWaitingToPlay() const noexcept override;

    // How many voices are sounding, for tests and meters. Any thread.
    int getActiveVoices() const noexcept { return activeVoices.load (std::memory_order_relaxed); }

    // What its editor shows playing, once a block (devices/core/LiveValue.h): where each voice is in the sound (from 0 to 1,
    // below 0 for a voice that plays nothing); the newest voice's amp and filter envelopes (from 0 to 1), the cutoff it
    // plays (in hertz; 0 while none plays or the filter is off) and its slice (below 0 for none); where the LFO is in its
    // cycle; and the song's tempo, which slicing by beats goes by for a sound that doesn't say its own.
    struct Shown
    {
        std::array<LiveValue, maxVoices> positions;
        LiveValue amp, filterEnvelope, cutoff, slice { -1.0f }, lfoPhase, tempo { 120.0f }, barLength { 4.0f };

        Shown()
        {
            for (auto& position : positions)
                position.set (-1.0f);
        }
    };

    const Shown& getShown() const noexcept { return shown; }

    // The filter's response at a frequency, as a gain, for the parameters' values with its cutoff at a frequency: for its
    // editor.
    static double getFilterMagnitude (std::span<const float> parameters, double cutoffHertz, double frequency, double sampleRate);

    void prepare (double sampleRate, int maximumBlockSize) override;
    void reset() override;
    Played process (const ProcessContext&) override;
    double getTailSeconds() const override;
    void releaseUnused() override { retired.freePassed (clearBlocks.load()); }

private:
    static constexpr int controlStep = 16; // samples between updates of pitch, filter and LFO
    static constexpr int maxHeld = 16;     // keys mono mode remembers, to go back to

    struct Voice
    {
        int note = -1;
        bool held = false;      // its key is down
        bool sustained = false; // its key is up but the sustain pedal holds it
        bool oneShot = false;   // plays to its end, whatever its note does (One-Shot's or a slice's Trigger)
        bool fades = false;     // its fades shape it rather than the amp envelope (One-Shot, Slice)
        const Sound* sound = nullptr;
        int slice = -1; // the slice it plays, in Slice mode

        // What it plays, in samples of its sound counted the way it plays them (from the end back, reversed): from its
        // start to its end, the loop between loopStart and loopEnd, its seam crossfaded over fadeLength before loopEnd.
        bool reversed = false, loops = false;
        double position = 0.0, regionStart = 0.0, regionEnd = 0.0;
        double startAt = 0.0; // where its note began: regionStart, or past it at random (startRandom)
        double loopStartAt = 0.0, loopEndAt = 0.0, fadeLength = 0.0;
        double step = 1.0; // samples of its sound for each one it plays, set each control step
        int fadeIn = 0;    // samples of a short fade at a start in the middle of the sound, so that it doesn't click

        float velocity = 1.0f, velocityGain = 1.0f;
        float timeScale = 1.0f;              // its amp envelope's times, against as set, by its key (keyTime)
        float pitch = 60.0f, target = 60.0f; // in semitones, gliding to the target
        float slidePerSample = 0.0f;         // while it slides there evenly (a slide or portamento note): semitones a sample
        std::uint64_t started = 0;           // when it began, so that the oldest is taken first
        dsp::Adsr amp, filterEnvelope;
        std::array<dsp::MultimodeFilter, 2> filters;
        dsp::FilterSettings filterSettings {};
        bool filterIsSet = false;
        float filterEnvelopeLevel = 0.0f;
        float fade = 1.0f, fadeStep = 0.0f; // fading out: taken for another note, its sound swapped, or cut as playback stopped
        bool stepPending = true;            // it (re)started since the last control step: its values are due
        int age = 0;                        // the samples since its note began (up to a limit)
    };

    double sampleRate = 44100.0;
    static constexpr double stealFadeSeconds = 0.003; // a voice taken for another note fades out over this
    static constexpr double stopFadeSeconds = 0.01;   // a note that had only just begun when playback stopped, over this
    static constexpr double justBegunSeconds = 0.1;   // how young that is
    static constexpr double portamentoSeconds = 0.1;  // a portamento note's glide while Glide is off
    static constexpr int declickSamples = 32;         // a fade at a start or an end in the middle of the sound

    // A new note takes a free voice, or else the one ringing out longest (let go of by its key and the pedal), or else the
    // oldest, as the synths' do; a copy of a voice taken fades out where nothing does, or where the quietest did
    // (VoicePool.h).
    struct VoiceRules
    {
        static bool isFree (const Voice& voice) noexcept { return ! voice.amp.isActive(); }

        static bool takesBefore (const Voice& a, const Voice& b) noexcept
        {
            const auto aRingsOut = ! a.held && ! a.sustained, bRingsOut = ! b.held && ! b.sustained;
            return aRingsOut != bRingsOut ? aRingsOut : a.started < b.started;
        }

        static float getLoudness (const Voice& voice) noexcept { return voice.fade * voice.amp.getLevel(); }
    };

    // The first maxVoices play notes; the rest fade out what voices played when other notes took them (stealVoice()), each
    // where it was copied, so that a chord, or a slice that chokes several, fades each of them out.
    VoicePool<Voice, VoiceRules, (size_t) maxVoices> voices;
    HeldKeys<maxHeld> heldKeys; // mono mode's
    float lastNote = -1.0f;     // where a new note glides from
    float bend = 0.0f;
    bool pedalDown = false, songPlaying = false;
    int shownMode = -1;                            // the mode and the voices' mode as the last block played
    double songTempo = 120.0, songBarLength = 4.0; // as the block being processed began, a bar's length in beats
    dsp::Lfo lfo;
    dsp::ControlGrid grid { controlStep };     // the control steps, on the song's own grid while it plays
    std::array<float, controlStep> stepLfo {}; // the LFO's values over the step under way
    dsp::SincReader reader;
    dsp::Random startPlaces; // where notes start at random (startRandom), the same every time
    std::atomic<float> tailSeconds { 0.05f };
    // In seconds: how long its voices that play to their sounds' ends last, each from its start to its end at its step now,
    // the longest; its tail while it is longer than tailSeconds (process()).
    std::atomic<float> playingTail { 0.0f };
    std::atomic<int> activeVoices { 0 };
    Shown shown;

    // What the audio thread plays: the message thread's own of it (playingSound, playingSlices), the one it gave last until
    // the audio thread takes it as a block begins (pending; no slices given as a stand-in, noSlices, so that what is pending
    // is never nothing), what the audio thread plays (current), and what the message thread let go of until the audio thread
    // can't be using it. One given and replaced before the audio thread took it is freed at once (setSound()). A voice
    // plays the sound it began with until it ends: one of a sound swapped out fades out over a few milliseconds, however
    // short the blocks, and reads it meanwhile. So what the audio thread took is freed once a block has ended, which began
    // after it was swapped out, with no voice on any sound but the one taken as it began: the blocks that end so are counted
    // (clearBlocks), the message thread's count after it gave a sound taken before none of them can have begun (sequentially
    // consistent), and it is freed then (releaseUnused()).
    inline static const ManualSlices noSlices {};
    std::atomic<const Sound*> pendingSound { nullptr };
    std::atomic<const ManualSlices*> pendingSlices { nullptr };
    const Sound* currentSound = nullptr;
    const ManualSlices* currentSlices = nullptr;
    std::atomic<std::uint64_t> clearBlocks { 0 };
    static_assert (std::atomic<std::uint64_t>::is_always_lock_free);
    std::shared_ptr<const Sound> playingSound;
    std::shared_ptr<const ManualSlices> playingSlices;
    Retiring<std::shared_ptr<const void>> retired; // each until the second clear block from when it went (Retiring.h)

    // The notes the editor played and let go of, each with when (Clock::getMillisecondCounter()).
    struct Audition
    {
        int note = -1;
        float velocity = 0.0f; // 0 lets it go
        juce::uint32 playedAt = 0;
    };

    static constexpr int auditionSlots = 64;
    static constexpr int longestAuditionWait = 250; // ms: longer than an audio device's longest blocks last
    juce::AbstractFifo auditionFifo { auditionSlots };
    std::array<Audition, auditionSlots> auditions {};

    void handle (const NoteEvent&, std::span<const float> parameters);
    void startNote (int note, float velocity, std::span<const float> parameters, bool portamento = false);
    void startSlice (int note, float velocity, std::span<const float> parameters);
    void placeVoice (Voice&, const Sound&, int from, int to, std::span<const float> parameters, bool loops) const noexcept;
    void moveStart (Voice&, std::span<const float> parameters) noexcept;
    void setAmp (Voice&, std::span<const float> parameters) noexcept;
    void startVoice (Voice&, float velocity, std::span<const float> parameters);
    void slideTo (int note, float seconds);
    void stopNote (int note, std::span<const float> parameters);
    void releaseVoice (Voice&);
    void letGoOf (int note);  // the voice its key or the pedal still holds, if any, lets go as its key coming up would
    void stealVoice (Voice&); // what it plays fades out from a copy of it, so that it can start another note
    void readAt (const Voice&, double position, float& left, float& right) const noexcept;
    void render (float* left, float* right, int numSamples, std::span<const float> parameters, bool playing, std::int64_t songSample);
};

// Its enum of its parameters, which editors name them by (DeviceParameter.h).
template <>
inline constexpr bool namesParameters<Sampler::Parameter> = true;
} // namespace phazite::devices
