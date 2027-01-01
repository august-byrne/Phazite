// SPDX-License-Identifier: AGPL-3.0-or-later
// Convert to MIDI and Detect Chords as the user runs them (src/services/AudioToMidi.h): the window that asks how, the work on
// the model runner's thread while the window is held, the notes put into the song with a stand-in for the model (TestModels.h),
// and what is told when nothing comes of it; and a phrase played by Phazite's FM synth, transcribed by the real model, which
// isn't in the repository: that test needs PHAZITE_TEST_MODELS (TestModels.h).
//
// What the network answers, and that it runs on no audio thread, are BasicPitchNetworkTests.cpp's. How notes are made of what
// the model hears is BasicPitchNotesTests.cpp's, what a clip plays ClipAudioTests.cpp's, and the changes to the song
// HeardNotesTests.cpp's.
#include "ButtonIntentWalk.h"
#include "RenderHarness.h"
#include "TestHelpers.h"
#include "TestModels.h"
#include "TestSong.h"
#include "UiTestHelpers.h"
#include "UndoCheck.h"
#include "devices/fm/FmSynth.h"
#include "model/arrangement/PlaylistModel.h"
#include "model/arrangement/SongSelection.h"
#include "model/chords/ChordModel.h"
#include "model/notes/NotesModel.h"
#include "services/AudioToMidi.h"
#include "services/ModelRunner.h"
#include "services/ModelStore.h"
#include "services/Settings.h"
#include "ui/shell/AudioToMidiPanel.h"

#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_cryptography/juce_cryptography.h>

#include <algorithm>
#include <cmath>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

namespace
{
using phazite::AudioToMidi;
using phazite::AudioToMidiOptions;
using phazite::ClipID;
using phazite::ModelRunner;
using phazite::ModelStore;
using phazite::NoteFinding;

// An audio clip in a song, and the feature with a file of the test's in the place of Basic Pitch's, there already.
struct Screen
{
    phazite::test::TestSong song;
    phazite::test::TemporaryFolder temp;
    phazite::Settings settings;
    ModelStore store;
    ModelRunner runner;
    std::vector<std::pair<juce::String, juce::String>> told;
    AudioToMidi audioToMidi { song.context, store, runner,
                              [this] (const juce::String& title, const juce::String& message) { told.emplace_back (title, message); } };
    ClipID clip;

    explicit Screen (const juce::MemoryBlock& model)
        : store (settings, temp.folder, { putModel (model) })
    {
        clip = song.addAudioClip (song.firstTrack, phazite::test::writeSound (song.getSoundsFolder().getChildFile ("Tone.wav"), 1.0), 0.0);
    }

    ~Screen()
    {
        if (letGo != nullptr)
            letGo->signal(); // or the runner would wait for its work without end
    }

    phazite::ModelInfo putModel (const juce::MemoryBlock& model) const
    {
        const auto file = temp.folder.getChildFile (phazite::basicPitchModel).getChildFile ("model.onnx");
        file.getParentDirectory().createDirectory();
        file.replaceWithData (model.getData(), model.getSize());
        return { .id = phazite::basicPitchModel,
                 .name = "Stand-In",
                 .fileName = "model.onnx",
                 .address = juce::URL (file),
                 .size = file.getSize(),
                 .sha256 = juce::SHA256 (file).toHexString() };
    }

    bool waitUntilDone() const
    {
        return phazite::test::dispatchMessagesUntil ([this] { return ! audioToMidi.isBusy(); });
    }

    // Work on the runner's thread that lasts until letGo is signalled: what starts while it is there waits for its turn.
    std::shared_ptr<juce::WaitableEvent> letGo;

    std::unique_ptr<phazite::ModelRun> holdRunner()
    {
        letGo = std::make_shared<juce::WaitableEvent>();
        return runner.start (
            store.find (phazite::basicPitchModel)->getFile(),
            [until = letGo] (ModelRunner::Context&)
            {
                until->wait();
                return juce::Result::ok();
            },
            [] (ModelRunner::End, const juce::String&) {});
    }
};
} // namespace

TEST_CASE ("One sensitivity moves both of Basic Pitch's thresholds, its own in the middle, and the settings keep what was chosen")
{
    const NoteFinding own;
    const auto middle = AudioToMidiOptions().toFinding();
    CHECK (middle.onsetThreshold == doctest::Approx (own.onsetThreshold));
    CHECK (middle.soundThreshold == doctest::Approx (own.soundThreshold));
    CHECK_FALSE (middle.bends);

    const auto least = AudioToMidiOptions { .sensitivity = 0.0 }.toFinding(),
               most = AudioToMidiOptions { .sensitivity = 100.0 }.toFinding();
    CHECK (least.onsetThreshold == doctest::Approx (0.9));
    CHECK (least.soundThreshold == doctest::Approx (0.5));
    CHECK (most.onsetThreshold == doctest::Approx (0.1));
    CHECK (most.soundThreshold == doctest::Approx (0.1));

    phazite::Settings settings;
    CHECK (phazite::getAudioToMidiOptions (settings).sensitivity == doctest::Approx (50.0));
    phazite::keepAudioToMidiOptions (settings, { .sensitivity = 70.0, .shortestMilliseconds = 60.0, .bends = true });
    const auto kept = phazite::getAudioToMidiOptions (settings);
    CHECK (kept.sensitivity == doctest::Approx (70.0));
    CHECK (kept.shortestMilliseconds == doctest::Approx (60.0));
    CHECK (kept.bends);
}

TEST_CASE ("Convert to MIDI's window shows the options kept, and Convert and Enter go on with what it shows")
{
    std::vector<AudioToMidiOptions> converted;
    phazite::ui::AudioToMidiPanel panel ("Piano", { .sensitivity = 30.0, .shortestMilliseconds = 200.0, .bends = true },
                                         [&converted] (const AudioToMidiOptions& options) { converted.push_back (options); });
    phazite::test::TestWindow window (panel, phazite::ui::AudioToMidiPanel::width, phazite::ui::AudioToMidiPanel::height);
    phazite::test::checkButtonIntents (panel, "Convert to MIDI's window");
    CHECK (panel.getSensitivitySlider().getValue() == doctest::Approx (30.0));
    CHECK (panel.getShortestField().getValue() == doctest::Approx (200.0));
    CHECK (panel.getBendsButton().getToggleState());

    panel.getSensitivitySlider().setValue (80.0, juce::sendNotificationSync);
    panel.getBendsButton().setToggleState (false, juce::sendNotificationSync);
    panel.getConvertButton().onClick();
    REQUIRE (converted.size() == 1);
    CHECK (converted[0].sensitivity == doctest::Approx (80.0));
    CHECK (converted[0].shortestMilliseconds == doctest::Approx (200.0));
    CHECK_FALSE (converted[0].bends);

    CHECK (panel.keyPressed (juce::KeyPress (juce::KeyPress::returnKey)));
    CHECK (converted.size() == 2);
    CHECK_FALSE (panel.keyPressed (juce::KeyPress (juce::KeyPress::escapeKey))); // the window's: it closes
}

TEST_CASE ("A clip listened to becomes a MIDI clip of what was heard, on a track of its own, as one undo step")
{
    // What the stand-in hears in a tone is dozens of notes all over the keys, which say nothing: only that they came all the
    // way, from the clip's file through the model's into the song.
    Screen s (phazite::test::makeModelFile (phazite::test::makeStandInTables()));
    phazite::test::UndoCheck undo (s.song.context);
    std::vector<ClipID> made;
    undo.check ("Convert to MIDI",
                [&]
                {
                    REQUIRE (s.audioToMidi.start (s.clip, AudioToMidi::Wanted::midiClip, AudioToMidiOptions().toFinding()));
                    REQUIRE (s.waitUntilDone());
                    made = s.song.context.getSongSelection().getClips();
                });
    CHECK (s.told.empty());
    CHECK (undo.getNumSteps() == 1);
    CHECK (phazite::getAllPlaylistTracks (s.song.context).size() == 2);
    REQUIRE (made.size() == 1);
    CHECK (made[0] != s.clip);
    CHECK (phazite::getNotes (s.song.context, made).size() > 10);
}

TEST_CASE ("The window is held while a clip is listened to, and what went wrong is told, the song as it was")
{
    Screen s (juce::MemoryBlock ("not a model", 11));
    phazite::test::UndoCheck undo (s.song.context);
    REQUIRE (s.audioToMidi.isModelInstalled());

    for (const auto wanted : { AudioToMidi::Wanted::midiClip, AudioToMidi::Wanted::chords })
    {
        s.told.clear();
        undo.check ("a model that isn't Basic Pitch",
                    [&]
                    {
                        CHECK (s.audioToMidi.start (s.clip, wanted, {}));
                        CHECK (s.audioToMidi.isBusy());
                        CHECK (s.song.context.isHoldingForWork());
                        CHECK_FALSE (s.audioToMidi.start (s.clip, wanted, {})); // one at a time
                        REQUIRE (s.waitUntilDone());
                    });
        CHECK_FALSE (s.song.context.isHoldingForWork());
        REQUIRE (s.told.size() == 1);
        CHECK (s.told[0].first == (wanted == AudioToMidi::Wanted::midiClip ? "Nothing was converted" : "No chords were written"));
        CHECK (s.told[0].second.isNotEmpty());
    }

    CHECK (undo.getNumSteps() == 0);
}

TEST_CASE ("Only an audio clip is listened to, and only with the model there")
{
    Screen s (juce::MemoryBlock ("not a model", 11));
    const auto notes = s.song.addMidiClip (s.song.addTrack ("Notes"), 0.0, 4.0);
    CHECK_FALSE (s.audioToMidi.start (notes, AudioToMidi::Wanted::midiClip, {}));
    CHECK_FALSE (s.audioToMidi.start ({}, AudioToMidi::Wanted::chords, {}));
    REQUIRE (s.told.size() == 2);
    CHECK (s.told[1] == std::pair<juce::String, juce::String> ("No chords were written", "The clip has gone since you asked."));

    s.store.find (phazite::basicPitchModel)->remove();
    CHECK_FALSE (s.audioToMidi.isModelInstalled());
    CHECK_FALSE (s.audioToMidi.start (s.clip, AudioToMidi::Wanted::midiClip, {}));
    CHECK_FALSE (s.audioToMidi.isBusy());
    CHECK_FALSE (s.song.context.isHoldingForWork());
}

TEST_CASE ("Cancel lets go of the window at once and tells nothing, and a quit says why")
{
    // At once, whatever its threads are in the middle of: a quit looks for a window that waits for the user right after it
    // cancelled the work (Main.cpp), and asks about unsaved changes only where there is none.
    Screen s (juce::MemoryBlock ("not a model", 11));
    phazite::ProjectContext::Cancel cancel;
    s.song.context.setWorkHolder (
        [&cancel] (const juce::String& title, phazite::ProjectContext::Cancel c, const phazite::ProjectContext::Progress&)
        {
            CHECK (title == "Listening to Tone");
            cancel = std::move (c);
            return std::make_unique<phazite::ProjectContext::WorkHold>();
        });

    // While the clip's sound is read, and once the model has it, which waits behind other work on the runner's thread.
    for (const auto isRead : { false, true })
    {
        for (const auto* why : { "", "Stopped, as Phazite was closing" })
        {
            CAPTURE (isRead);
            CAPTURE (why);
            const auto before = s.holdRunner();
            s.told.clear();
            REQUIRE (s.audioToMidi.start (s.clip, AudioToMidi::Wanted::midiClip, {}));
            REQUIRE (cancel != nullptr);

            if (isRead)
                REQUIRE (phazite::test::dispatchMessagesUntil ([&s] { return s.audioToMidi.isModelAtWork(); }));

            cancel (why);
            CHECK_FALSE (s.audioToMidi.isBusy());
            CHECK_FALSE (s.song.context.isHoldingForWork());
            const auto told = juce::String (why).isEmpty() ? 0u : 1u;
            CHECK (s.told.size() == told);

            // Nor does what it stopped tell anything later: work started after it ends after it.
            s.letGo->signal();
            auto ended = false;
            const auto after = s.runner.start (
                s.store.find (phazite::basicPitchModel)->getFile(), [] (ModelRunner::Context&) { return juce::Result::ok(); },
                [&ended] (ModelRunner::End, const juce::String&) { ended = true; });
            REQUIRE (phazite::test::dispatchMessagesUntil ([&ended] { return ended && AudioToMidi::getReadersUnderWay() == 0; }));
            phazite::test::dispatchPendingMessages(); // the reader's last, posted before it ended
            CHECK (s.told.size() == told);
            CHECK (phazite::getAllPlaylistTracks (s.song.context).size() == 1);
        }
    }
}

TEST_CASE ("A clip trimmed or deleted while it is listened to, or another project's in its place, gets nothing, and the user is told")
{
    Screen s (phazite::test::makeModelFile (phazite::test::makeStandInTables()));
    auto& context = s.song.context;
    const auto before = s.holdRunner();
    REQUIRE (s.audioToMidi.start (s.clip, AudioToMidi::Wanted::midiClip, AudioToMidiOptions().toFinding()));

    SUBCASE ("trimmed")
    {
        phazite::trimClipStart (context, s.clip, phazite::BeatPosition::fromBeats (0.5));
    }

    SUBCASE ("deleted")
    {
        phazite::deleteClips (context, { s.clip }, false); // not by its command, which a held window refuses
    }

    SUBCASE ("another project, whose clip has the same ID")
    {
        s.song.reopen();
        REQUIRE (phazite::getClip (context, s.clip).has_value());
    }

    const auto tracks = phazite::getAllPlaylistTracks (context).size();
    s.letGo->signal();
    REQUIRE (s.waitUntilDone());
    REQUIRE (s.told.size() == 1);
    CHECK (s.told[0].first == "Nothing was converted");
    CHECK (s.told[0].second.startsWith ("Tone went, or plays something else now"));
    CHECK (phazite::getAllPlaylistTracks (context).size() == tracks);
}

//==============================================================================
namespace
{
struct Played
{
    int pitch = 60;
    double start = 0.0, length = 1.0; // in beats, half a second each
};

juce::File writeWav (const juce::File& file, const juce::AudioBuffer<float>& audio)
{
    file.getParentDirectory().createDirectory();
    std::unique_ptr<juce::OutputStream> stream = std::make_unique<juce::FileOutputStream> (file);
    auto writer = juce::WavAudioFormat().createWriterFor (stream, juce::AudioFormatWriterOptions {}
                                                                      .withSampleRate (phazite::test::renderSampleRate)
                                                                      .withNumChannels (audio.getNumChannels())
                                                                      .withBitsPerSample (24));
    REQUIRE (writer != nullptr);
    REQUIRE (writer->writeFromAudioSampleBuffer (audio, 0, audio.getNumSamples()));
    return file;
}
} // namespace

TEST_CASE ("A phrase and a chord on the FM synth come back from the real model as the notes that were played")
{
    const auto models = phazite::test::findRealModels();

    if (models == juce::File())
        return;

    phazite::Settings settings;
    ModelStore store (settings, models); // which only reads there
    REQUIRE (store.find (phazite::basicPitchModel)->isInstalled());

    // C, E and G, then the three together, on the synth as it is made, an electric piano, whose notes end as their keys do
    // here: its release would ring on past the end that is compared.
    const std::vector<Played> phrase { { 60, 1.0, 1.0 }, { 64, 2.0, 1.0 }, { 67, 3.0, 1.0 },
                                       { 60, 5.0, 2.0 }, { 64, 5.0, 2.0 }, { 67, 5.0, 2.0 } };
    phazite::test::TestSong song;
    song.setTempo (120.0);
    const auto synth = song.setInstrument (song.firstTrack, phazite::devices::FmSynth::typeID);

    for (int op = 1; op <= phazite::devices::FmSynth::numOperators; ++op)
        song.setParameter (synth, "op" + juce::String (op) + "Release", 10.0f);

    const auto played = song.addMidiClip (song.firstTrack, 0.0, 8.0);

    for (const auto& note : phrase)
        song.addNote (played, note.pitch, note.start, note.length);

    const auto file = writeWav (song.getSoundsFolder().getChildFile ("Phrase.wav"), phazite::test::renderOffline (song.context, 4.0));
    const auto clip = song.addAudioClip (song.addTrack ("Phrase"), file, 0.0);

    ModelRunner runner;
    juce::String told;
    AudioToMidi audioToMidi (song.context, store, runner,
                             [&told] (const juce::String& title, const juce::String& message) { told << title << ": " << message; });
    const auto listen = [&] (AudioToMidi::Wanted wanted)
    {
        REQUIRE (audioToMidi.start (clip, wanted, AudioToMidiOptions().toFinding()));
        REQUIRE (phazite::test::dispatchMessagesUntil ([&audioToMidi] { return ! audioToMidi.isBusy(); }));
        INFO (told);
        REQUIRE (told.isEmpty());
    };

    listen (AudioToMidi::Wanted::midiClip);
    const auto made = song.context.getSongSelection().getClips();
    REQUIRE (made.size() == 1);
    const auto heard = phazite::getNotes (song.context, made);
    const auto isOf = [] (const phazite::NoteData& each, const Played& note)
    {
        const auto start = each.start.inBeats();
        return each.pitch == note.pitch && start > note.start - 0.5 && start < note.start + note.length;
    };
    auto quietest = 127; // of the notes that were played

    for (const auto& note : phrase)
    {
        INFO ("the note " << note.pitch << " at beat " << note.start);
        auto times = 0;
        auto start = 100.0, end = 0.0;

        for (const auto& each : heard)
        {
            if (isOf (each, note))
            {
                ++times;
                start = std::min (start, each.start.inBeats());
                end = std::max (end, (each.start + each.length).inBeats());
                quietest = std::min (quietest, each.velocity);
            }
        }

        // Once, or a second time where a note held in a chord wavers as it dies away.
        CHECK (times >= 1);
        CHECK (times <= 2);

        // In seconds: a start within 50 ms, the tolerance transcriptions are scored with (mir_eval's); an end within 100 ms,
        // about nine of the model's frames, as a sound that dies away has no sharp end to find.
        CHECK (std::abs (start - note.start) * 0.5 < 0.05);
        CHECK (std::abs (end - note.start - note.length) * 0.5 < 0.1);
    }

    // What else it hears are the notes' own harmonics, an octave or an octave and a fifth over them, and far quieter.
    for (const auto& each : heard)
    {
        if (std::any_of (phrase.begin(), phrase.end(), [&] (const Played& note) { return isOf (each, note); }))
            continue;

        INFO ("heard too: " << each.pitch << " at beat " << each.start.inBeats());
        CHECK (std::any_of (phrase.begin(), phrase.end(),
                            [&] (Played note)
                            {
                                note.pitch += 12;
                                const auto isOctave = isOf (each, note);
                                note.pitch += 7;
                                return isOctave || isOf (each, note);
                            }));
        CHECK (each.velocity < quietest * 2 / 3);
    }

    // And its chord, in the second bar, where only it sounds.
    listen (AudioToMidi::Wanted::chords);
    const auto chord = phazite::getLaneChordAt (song.context, phazite::BeatPosition::fromBeats (5.5));
    REQUIRE (chord.has_value());
    CHECK (chord->name == "C");
}
