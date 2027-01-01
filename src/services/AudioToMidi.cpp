// SPDX-License-Identifier: AGPL-3.0-or-later
#include "AudioToMidi.h"
#include "model/arrangement/HeardNotes.h"
#include "model/base/BackgroundJobs.h"
#include "services/BasicPitch.h"
#include "services/Settings.h"

#include <PhaziteText/services.h>
#include <atomic>
#include <juce_events/juce_events.h>
#include <new>
#include <utility>
#include <vector>

namespace phazite
{
namespace words = ::phazite::text::services;

namespace
{
    // How much of the progress each part of the work has, about as long as each takes: the reading is a file's (or a render's,
    // which takes longer), the notes are made in a moment.
    constexpr double readingShare = 0.15, listeningShare = 0.8;

    std::atomic<int> readersUnderWay { 0 };
} // namespace

NoteFinding AudioToMidiOptions::toFinding() const
{
    // From -1 to 1, 0 being Basic Pitch's own.
    const auto more = juce::jlimit (-1.0, 1.0, (sensitivity - 50.0) / 50.0);
    const NoteFinding own;
    return { .onsetThreshold = own.onsetThreshold - 0.4 * more, // 0.9 to 0.1
             .soundThreshold = own.soundThreshold - 0.2 * more, // 0.5 to 0.1
             .shortestMilliseconds = shortestMilliseconds,
             .bends = bends };
}

AudioToMidiOptions getAudioToMidiOptions (const Settings& settings)
{
    return { .sensitivity = settings.get (Settings::audioToMidiSensitivity),
             .shortestMilliseconds = settings.get (Settings::audioToMidiShortest),
             .bends = settings.get (Settings::audioToMidiBends) };
}

void keepAudioToMidiOptions (Settings& settings, const AudioToMidiOptions& options)
{
    settings.set (Settings::audioToMidiSensitivity, options.sensitivity);
    settings.set (Settings::audioToMidiShortest, options.shortestMilliseconds);
    settings.set (Settings::audioToMidiBends, options.bends);
}

//==============================================================================
struct AudioToMidi::Work
{
    // Set before the work starts, and only read from then on.
    ClipAudioSource source {};
    Wanted wanted = Wanted::midiClip;
    NoteFinding finding {};
    int projectNumber = 0;

    AudioToMidi* owner = nullptr; // the message thread's: whom to tell, no one once it has let go of this

    std::atomic<bool> stop { false };
    std::atomic<double> read { 0.0 }; // how much of the sound is, from 0 to 1

    // The reading thread's until it is done, then the runner's, then the message thread's.
    std::vector<float> samples {};
    std::vector<HeardNote> notes {};

    juce::Result readSound()
    {
        try
        {
            return readClipAudioMono (
                source, basicPitch::sampleRate, samples, [this] { return stop.load(); }, [this] (double done) { read = done; });
        }
        catch (const std::bad_alloc&)
        {
            return juce::Result::fail (words::models::noMemory);
        }
    }

    juce::Result listen (ModelRunner::Context& given)
    {
        NoteActivations heard;

        if (const auto listened = basicPitch::run (given.file, samples, heard, given.shouldStop, given.setProgress); listened.failed())
            return listened;

        notes = makeNotes (heard, finding, given.shouldStop);
        return juce::Result::ok();
    }
};

AudioToMidi::AudioToMidi (ProjectContext& c, ModelStore& store, ModelRunner& r, Tell t)
    : context (c),
      models (store),
      runner (r),
      tell (std::move (t))
{
}

AudioToMidi::~AudioToMidi()
{
    letGo();
}

bool AudioToMidi::isModelInstalled() const
{
    const auto* model = models.find (basicPitchModel);
    return model != nullptr && model->isInstalled();
}

bool AudioToMidi::start (ClipID clip, Wanted wanted, const NoteFinding& finding)
{
    JUCE_ASSERT_MESSAGE_THREAD

    if (isBusy() || ! isModelInstalled())
        return false;

    auto source = takeClipAudio (context, clip);

    if (! source.has_value())
    {
        tellNothingCame (wanted, words::audioToMidi::clipGone);
        return false;
    }

    work = std::make_shared<Work>();
    work->source = std::move (*source);
    work->wanted = wanted;
    work->finding = finding;
    work->projectNumber = context.getProjectNumber();
    work->owner = this;

    ++readersUnderWay;

    // The work is its threads' too, whatever goes meanwhile; nothing else of this is reached from them.
    const auto reads = runLeftBehind ("Phazite clip reader", // not user text: a thread's name
                                      [shared = work]
                                      {
                                          const auto result = shared->readSound();
                                          juce::MessageManager::callAsync (
                                              [shared, result]
                                              {
                                                  if (shared->owner != nullptr)
                                                      shared->owner->readEnded (result);
                                              });
                                          --readersUnderWay;
                                      });

    if (! reads)
    {
        --readersUnderWay;
        letGo();
        tellNothingCame (wanted, words::models::noMemory); // all that keeps a thread from starting
        return false;
    }

    hold = context.holdForWork (
        words::audioToMidi::listening (work->source.name), [this] (const juce::String& why) { cancel (why); },
        [this] { return getProgress(); });
    return true;
}

int AudioToMidi::getReadersUnderWay() noexcept
{
    return readersUnderWay.load();
}

float AudioToMidi::getProgress() const
{
    if (work == nullptr)
        return -1.0f;

    return (float) (readingShare * work->read.load() + listeningShare * (run != nullptr ? run->getProgress() : 0.0));
}

void AudioToMidi::readEnded (const juce::Result& result)
{
    if (result.failed())
    {
        finished (ModelRunner::End::failed, result.getErrorMessage());
        return;
    }

    run = runner.start (
        models.find (basicPitchModel)->getFile(), [shared = work] (ModelRunner::Context& given) { return shared->listen (given); },
        [this] (ModelRunner::End end, const juce::String& error) { finished (end, error); });
}

void AudioToMidi::cancel (const juce::String& why)
{
    const auto wanted = work->wanted;
    letGo();

    if (why.isNotEmpty())
        tellNothingCame (wanted, why);
}

void AudioToMidi::letGo()
{
    if (const auto given = std::exchange (work, nullptr))
    {
        given->owner = nullptr;
        given->stop = true;
    }

    run = nullptr;
    hold = nullptr; // at once: ProjectContext::holdForWork()
}

void AudioToMidi::tellNothingCame (Wanted wanted, const juce::String& why) const
{
    if (tell != nullptr)
        tell (wanted == Wanted::midiClip ? words::audioToMidi::nothingConverted : words::audioToMidi::noChords, why);
}

void AudioToMidi::finished (ModelRunner::End end, const juce::String& error)
{
    jassert (end != ModelRunner::End::cancelled); // letGo() lets go of what it stops, which then tells nothing
    const auto done = work;
    letGo(); // the window is its own again, and what follows happens before it takes any input

    const auto midi = done->wanted == Wanted::midiClip;

    if (end == ModelRunner::End::failed)
        tellNothingCame (done->wanted, error);
    else if (context.getProjectNumber() != done->projectNumber || ! stillPlays (context, done->source))
        tellNothingCame (done->wanted, words::audioToMidi::clipChanged (done->source.name));
    else if (midi && ! addHeardNotes (context, done->source.clip, done->notes).isValid())
        tellNothingCame (done->wanted, words::audioToMidi::noNotesHeard (done->source.name));
    else if (! midi && putHeardChords (context, done->source.clip, done->notes) == 0)
        tellNothingCame (done->wanted, words::audioToMidi::noChordsHeard (done->source.name));
}
} // namespace phazite
