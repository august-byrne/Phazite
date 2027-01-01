// SPDX-License-Identifier: AGPL-3.0-or-later
// A capture's file as the Amp takes it in: a Neural Amp Modeler file (.nam), JSON that anyone may have made, checked here
// before the library that plays it sees any of it (Capture.h).
//
// The library checks little: it reads its weights as far as its settings ask, past the end of a list too short, and asserts
// on a setting that is missing. So this reads the settings as the library does, holds each to a range, counts the weights
// they need and compares that with those the file has, and bounds the work and the memory they ask for, so that no file
// takes minutes to start or gigabytes to play; and it makes a model of its own from what it checked, with nothing else in
// it, which is all the library is given.
//
// What plays: WaveNet and LSTM (what the trainer makes), Linear, and a Sequential of them, each from one channel to one, in
// the file versions 0.5 to 0.7. Of a SlimmableContainer, which holds one amp at several sizes, the largest plays, as it does
// of a WaveNet that can be slimmed: the smaller ones save processor time at the cost of the sound, and the library changes
// between them with a lock. ConvNet doesn't play: the library allocates in every block of one.
//
// Any thread; it allocates.
#pragma once

#include <juce_core/juce_core.h>

#include <optional>

namespace phazite::devices::amp
{
// What a capture's file says of itself, for its editor: each text empty where the file doesn't say.
struct CaptureDetails
{
    juce::String name, author, gear, tone; // the gear: its maker and model
    juce::String architecture;             // the network that plays: "WaveNet"...
    double sampleRate = 48000.0;           // the rate it was trained at, and plays at; 48 kHz where the file doesn't say
    std::optional<double> loudness {};     // how loud it plays the trainer's test sound, in decibels
};

// Why a file is no capture the Amp plays.
enum class CaptureProblem
{
    none,
    notACapture,  // no JSON, or no capture's
    damaged,      // settings outside their ranges, weights that don't fit them, or a network too large to play
    otherVersion, // a file version the library doesn't know
    unsupported   // a network the Amp doesn't play (ConvNet, or one it doesn't know), or more than one channel
};

struct CheckedCapture
{
    CaptureProblem problem = CaptureProblem::notACapture;
    CaptureDetails details {};
    juce::var model {}; // what the library is given: the version, the network's name, its settings and its weights, checked
};

// A capture's JSON, as the model reads it from its file (model/base/Json.h), checked.
CheckedCapture checkCapture (const juce::var& json);

// The limits it holds a file to, for tests: a network's most channels, so that a block of maxModelFrames of it is worked
// out in less memory than the library's matrix code takes from the stack (Capture.h), and the furthest back it may listen,
// in samples, which bounds the work of starting one.
inline constexpr int mostChannels = 128;
inline constexpr int longestMemory = 1 << 18;
} // namespace phazite::devices::amp
