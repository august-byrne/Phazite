// SPDX-License-Identifier: AGPL-3.0-or-later
// A busy song of any number of tracks, for what measures the engine's and the model's cost as a song grows: the 100-track
// benchmark (Benchmarks.cpp), the speed gates (BenchmarkGates.cpp, PerformanceGateTests.cpp) and the long run
// (LongRun.cpp). Built through the model as the UI builds a song (TestSong.h), its notes through TestClips.h for speed.
// Every track plays all the way through, so that none sleeps:
// - an instrument, in turn a Synth, an FM synth, a Drum Sampler and a Sampler, each playing a part that
//   suits it (chords on every beat, a bass line in eighths, a beat with sixteenth hats);
// - an EQ and a compressor after it; every third track a saturator too, and every fifth a chorus;
// - a send to a reverb on a track of its own from every track, and to a delay on another from every other track;
// - its tracks in buses of up to ten, each bus with a compressor of its own;
// - the volume of every fourth track automated (a fade down and up over each 16 beats), and the cutoff of every Synth.
#pragma once

#include "TestSong.h"

#include <functional>
#include <vector>

namespace phazite::test
{
struct BenchmarkSong
{
    std::vector<TrackID> tracks;       // the tracks that play, in their order
    std::vector<TrackID> buses;        // a bus for each ten
    std::vector<DeviceID> instruments; // the tracks', in their order
    std::vector<ClipID> clips;         // a clip on each track, the length of the song
    TrackID reverbTrack, delayTrack;
    double lengthBeats = 0.0;
};

// Builds it into a test song (whose first track becomes the first of them), at 120 BPM, its clips as long as asked, and
// clears its undo history.
BenchmarkSong buildBenchmarkSong (TestSong&, int numTracks, double lengthBeats = 64.0);

// A key track that ducks so many others, as a kick keys a compressor on each: the key (the first track) a Synth playing
// chords through an EQ and a reverb, the tracks it ducks each a Synth playing chords through an EQ and a compressor that
// listens to the key. At a block's start the key alone can play; the others become ready together after it.
BenchmarkSong buildDuckedSong (TestSong&, int numDucked, double lengthBeats = 64.0);

// Plays so many blocks of what Phazite's engine plays now (the open project, on a device an EnginePlayback opened, at its
// block size) one after another on the calling thread, as the audio device's thread would, and returns how long each
// took, in seconds.
std::vector<double> timeEngineBlocks (int count, int blockSize);

// Plays so many blocks of it as an audio device asks for them: on a thread of its own at the priority of the engine's
// workers (devices/core/AudioThreads.h), each block started at its time, one block's length after the one before (at
// once if that time has passed), spinning until then; how long each took, in seconds, and how many ended after their
// time was up (the block after it due), a dropout. Meanwhile, if given, what the calling thread does about every 20 ms
// until they are played, told how many times it did so before: what is played live as the song plays.
struct LiveBlockTimes
{
    std::vector<double> times;
    int late = 0;
};

LiveBlockTimes timeEngineBlocksLive (int count, int blockSize, double sampleRate, const std::function<void (int)>& meanwhile = {});

// A percentile of times (0.5 for the median, 1 for the most), and their mean.
double percentileOf (std::vector<double> times, double fraction);
double meanOf (const std::vector<double>& times);
} // namespace phazite::test
