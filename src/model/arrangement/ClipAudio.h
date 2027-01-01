// SPDX-License-Identifier: AGPL-3.0-or-later
// What an audio clip plays, read whole for what works on its sound: a model that listens to it (services/AudioToMidi.h). It
// is the sound as the clip plays it in the song: the part of the file it plays, stretched along the song's tempo, warped,
// pitched and backwards as the clip is, so that a second of it is a second of the song from the clip's start. It is before the
// clip's gain and fades and before the track: those change how loud it is, not what is in it, and quiet notes under a fade
// would be lost for nothing.
//
// In two steps, as the song is the message thread's and a file is too long to read there: takeClipAudio() asks the song what
// the clip plays, and readClipAudio() or readClipAudioMono() reads that on any thread but the audio's. Before the change that
// comes of it, stillPlays() says whether the clip still plays what was read.
#pragma once

#include "model/base/IDs.h"

#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_core/juce_core.h>

#include <functional>
#include <memory>
#include <optional>
#include <vector>

namespace phazite
{
class ProjectContext;
struct ClipRenderToMake; // internal/ClipRenders.h

// What a clip plays, as the song said when it was asked: nothing in it reads the song. Copied freely, to any thread.
struct ClipAudioSource
{
    ClipID clip {};
    juce::String name {}; // the clip's, for what tells the user of the work
    juce::File file {};   // what plays: the clip's file, or Phazite's render of it
    double offset = 0.0;  // where in that file the clip starts, in seconds
    double length = 0.0;  // how long the clip is, in seconds of the song

    // The render still to be made, where the clip plays one that isn't there yet: whoever reads it makes it first, or waits for
    // the project's own making of it.
    std::shared_ptr<const ClipRenderToMake> render {};
};

// Nothing for a clip that isn't an audio clip of the open project's. Message thread.
std::optional<ClipAudioSource> takeClipAudio (const ProjectContext&, ClipID);

// Whether the clip is still there and plays the same, wherever in the song it is now. Message thread.
bool stillPlays (const ProjectContext&, const ClipAudioSource&);

// The longest clip these read, in seconds: half an hour, as all of it is held in memory at once (690 MB in stereo at 48 kHz).
inline constexpr double longestClipAudio = 1800.0;

struct ClipAudio
{
    juce::AudioBuffer<float> samples {};
    double sampleRate = 0.0; // what plays keeps its file's own
};

using ClipAudioStop = std::function<bool()>;            // asked about once a second of the sound
using ClipAudioProgress = std::function<void (double)>; // told how far it has come, from 0 to 1

// All of it, in the file's channels at the file's rate. It fails with words for the user; and once shouldStop says so, with
// nothing worth telling, as whoever stopped it knows. Any thread but the message thread and the audio's.
juce::Result readClipAudio (const ClipAudioSource&, ClipAudio&, const ClipAudioStop& shouldStop = {}, const ClipAudioProgress& = {});

// The same with its channels mixed into one (their mean), at a rate of the caller's: as many samples as the clip's length in
// seconds holds at it. Only this one channel is held in memory.
juce::Result readClipAudioMono (const ClipAudioSource&, double sampleRate, std::vector<float>&, const ClipAudioStop& shouldStop = {},
                                const ClipAudioProgress& = {});
} // namespace phazite
