// SPDX-License-Identifier: AGPL-3.0-or-later
// Convert to MIDI and Detect Chords: the notes in an audio clip, heard by the Basic Pitch model on this computer, put into the
// song. One clip at a time: what the clip plays is read (model/arrangement/ClipAudio.h) on a thread that nothing waits for, as
// its drive may be long in answering; the model runs over it (services/BasicPitch.h) and the notes are made
// (services/BasicPitchNotes.h) on the model runner's thread; and the change to the song is made on the message thread once they
// are there, as one undo step (model/arrangement/HeardNotes.h).
//
// Meanwhile the window is held as for any command that waits for work before it changes the song
// (ProjectContext::holdForWork()): a second in, its progress window shows, with Cancel, which leaves the song as it was. A
// cancel, as a quit's, lets go of the window at once, whatever its threads are in the middle of.
#pragma once

#include "model/arrangement/ClipAudio.h"
#include "model/project/ProjectContext.h"
#include "services/BasicPitchNotes.h"
#include "services/ModelRunner.h"
#include "services/ModelStore.h"

#include <juce_core/juce_core.h>

#include <functional>
#include <memory>

namespace phazite
{
class Settings;

// What Convert to MIDI's window asks, as the settings keep it between uses.
struct AudioToMidiOptions
{
    double sensitivity = 50.0;           // from 0 to 100: how readily something heard is taken for a note
    double shortestMilliseconds = 128.0; // the shortest note kept
    bool bends = false;                  // whether notes that play alone bend the clip's pitch as they do

    // What Basic Pitch's two thresholds are at a sensitivity: its own defaults at 50, and at each end as far from them as still
    // finds some notes in a recording and not one in every noise.
    NoteFinding toFinding() const;
};

AudioToMidiOptions getAudioToMidiOptions (const Settings&);
void keepAudioToMidiOptions (Settings&, const AudioToMidiOptions&);

// Message thread.
class AudioToMidi
{
public:
    enum class Wanted
    {
        midiClip, // Convert to MIDI
        chords    // Detect Chords
    };

    // What tells the user why nothing came of it: a title and a message.
    using Tell = std::function<void (const juce::String& title, const juce::String& message)>;

    // Each must outlive it.
    AudioToMidi (ProjectContext&, ModelStore&, ModelRunner&, Tell);
    ~AudioToMidi(); // what runs is stopped and changes nothing, and isn't waited for

    // Whether the model is downloaded: if not, the caller shows its window first (ui/shell/ModelPanel.h).
    bool isModelInstalled() const;
    bool isBusy() const noexcept { return work != nullptr; }
    bool isModelAtWork() const noexcept { return run != nullptr; } // the clip's sound is read by then: for the tests

    // How many clips are being read now, one that a cancel left behind among them: the tests end once none is.
    static int getReadersUnderWay() noexcept;

    // Begins. False, with nothing begun, while it is busy, without the model, and for a clip that isn't an audio clip of the
    // open project's, which it tells the user.
    bool start (ClipID, Wanted, const NoteFinding&);

private:
    struct Work; // what its threads and this one share

    ProjectContext& context;
    ModelStore& models;
    ModelRunner& runner;
    const Tell tell;

    std::shared_ptr<Work> work; // while busy
    std::unique_ptr<ProjectContext::WorkHold> hold;
    std::unique_ptr<ModelRun> run; // once the clip's sound is read

    float getProgress() const;
    void readEnded (const juce::Result&);
    void finished (ModelRunner::End, const juce::String& error);
    void cancel (const juce::String& why);
    void letGo(); // what runs stops and tells nothing from here on, and the window is its own again
    void tellNothingCame (Wanted, const juce::String& why) const;

    JUCE_DECLARE_NON_COPYABLE (AudioToMidi)
};
} // namespace phazite
