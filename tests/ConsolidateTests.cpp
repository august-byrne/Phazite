// SPDX-License-Identifier: AGPL-3.0-or-later
// Consolidate (src/player/mixer/Freezing.h, src/model/arrangement/internal/Consolidate.h; docs/archive/recording-audit.md), as
// Ableton Live's: the selected clips on each track, or what lies in a time range selected across tracks, joined into one
// clip, a MIDI clip of the notes as they play, an audio file rendered before the track's devices, as one undo step.
#include "TestClips.h"
#include "TestDeviceValues.h"
#include "TestEngine.h"
#include "TestHelpers.h"
#include "TestTracks.h"
#include "UiTestHelpers.h"
#include "UndoCheck.h"
#include "devices/stereo/Stereo.h"
#include "model/arrangement/internal/AudioClips.h"
#include "model/arrangement/internal/Clips.h"
#include "model/arrangement/internal/Consolidate.h"
#include "model/arrangement/internal/Selection.h"
#include "model/arrangement/internal/Tracks.h"
#include "model/base/internal/Schema.h"
#include "model/base/internal/WholeState.h"
#include "model/commands/internal/Undo.h"
#include "model/mixer/internal/Freeze.h"
#include "model/mixer/internal/Mixer.h"
#include "model/notes/internal/Notes.h"
#include "model/project/ProjectContext.h"
#include "model/project/internal/Project.h"
#include "model/project/internal/ProjectContext.h"
#include "model/transport/internal/Tempo.h"
#include "player/mixer/Freezing.h"

#include <algorithm>

namespace
{
using phazite::test::at;
using phazite::test::lasting;

// A saved project at 120 BPM (a beat is half a second) with two tracks, Keys and Bass, open in a context of its own.
struct Song
{
    Song()
    {
        juce::String error;
        project = phazite::Project::create (temp.folder, "Song", error);
        REQUIRE (project != nullptr);
        auto& song = getSong();
        const auto tracks = phazite::ensureTracks (song, 2);
        keys = tracks[0];
        bass = tracks[1];
        phazite::setTrackName (song, keys, "Keys");
        phazite::setTrackName (song, bass, "Bass");
        REQUIRE (project->save().wasOk());
        song.getHistory().clear();
        setSong (context, &song);
    }

    ~Song()
    {
        host.shown = nullptr;
        setSong (context, nullptr);
    }

    phazite::Song& getSong() const { return project->getSong(); }

    // The notes of a track's clips, each as a song beat, a length and a pitch, in time order.
    std::vector<phazite::NoteData> getNotes (phazite::TrackID track) const
    {
        std::vector<phazite::NoteData> notes;

        for (const auto clip : phazite::getClips (getSong(), track))
            for (const auto& note : phazite::getClipNotes (getSong(), clip))
                notes.push_back (note);

        std::sort (notes.begin(), notes.end(), [] (const auto& a, const auto& b) { return a.start < b.start; });
        return notes;
    }

    // Consolidates the selection with its command's function, as the app does, and waits for a render.
    void consolidate()
    {
        host.finished.clear();
        phazite::consolidateSelection (context, host);

        if (host.shown != nullptr)
            REQUIRE (phazite::test::dispatchMessagesUntil ([this] { return ! host.finished.isEmpty(); }));
    }

    phazite::test::TemporaryFolder temp;
    std::unique_ptr<phazite::Project> project;
    phazite::ProjectContext context { phazite::test::getEngineContext() };
    phazite::test::TestProgressHost host;
    phazite::TrackID keys, bass;
};

// The RMS level of a stretch of a file's left channel, in seconds.
double getLevel (const juce::File& file, double start, double end)
{
    juce::AudioFormatManager formats;
    formats.registerBasicFormats();
    const std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (file));
    REQUIRE (reader != nullptr);
    juce::AudioBuffer<float> audio ((int) reader->numChannels, (int) reader->lengthInSamples);
    REQUIRE (reader->read (&audio, 0, audio.getNumSamples(), 0, true, true));
    const auto first = juce::roundToInt (start * reader->sampleRate);
    return audio.getRMSLevel (0, first, juce::roundToInt (end * reader->sampleRate) - first);
}
} // namespace

TEST_CASE ("Consolidate joins a track's selected MIDI clips into one, their notes as they play, as one undo step")
{
    Song song;
    auto& model = song.getSong();

    // A clip from beat 0 to 4 whose second note rings past its end (the clip grows with it, and is trimmed back), and one
    // from 8 to 12 trimmed at its start, so that its first note starts before it and plays from its start.
    const auto first = phazite::test::addMidiClip (model, song.keys, { at (0.0), at (4.0) });
    phazite::test::addMidiNote (model, first, 60, at (1.0), lasting (1.0), 90);
    phazite::test::addMidiNote (model, first, 62, at (3.5), lasting (2.0));
    phazite::trimClipEnd (model, first, at (4.0));
    const auto second = phazite::test::addMidiClip (model, song.keys, { at (6.0), at (12.0) });
    const auto onSeven = phazite::test::addMidiNote (model, second, 64, at (1.5), lasting (1.0));
    phazite::test::addMidiNote (model, second, 65, at (3.0), lasting (1.0));
    phazite::setNoteChannels (model, { onSeven }, 7); // and the mod wheel on channel 4: each keeps its MIDI channel
    phazite::addControl (model, first, at (2.0), phazite::ControlKind::controller, 1, 60, 4);
    phazite::trimClipStart (model, second, at (8.0)); // its note at beat 7.5 now plays from 8
    REQUIRE (phazite::getClipRange (model, first) == phazite::BeatRange (at (0.0), at (4.0)));
    REQUIRE (phazite::getClipRange (model, second) == phazite::BeatRange (at (8.0), at (12.0)));
    model.getHistory().clear();

    auto& selection = getSelection (song.context);
    selection.selectOnly (first);
    selection.addToSelection (second);
    REQUIRE (phazite::canConsolidateSelection (song.context));
    CHECK_FALSE (phazite::doesConsolidateRender (song.context)); // notes alone: no render
    song.consolidate();
    CHECK (song.host.shown == nullptr);

    // One clip from the first's start to the last's end, selected, its notes where and as long as they played.
    const auto clips = phazite::getClips (model, song.keys);
    REQUIRE (clips.size() == 1);
    CHECK (phazite::getClipRange (model, clips[0]) == phazite::BeatRange (at (0.0), at (12.0)));
    CHECK (selection.getClips() == std::vector { clips[0] });

    const auto notes = song.getNotes (song.keys);
    REQUIRE (notes.size() == 4);
    CHECK (notes[0].start == at (1.0));
    CHECK (notes[0].length == lasting (1.0));
    CHECK (notes[0].velocity == 90);
    CHECK (notes[1].start == at (3.5));
    CHECK (notes[1].length == lasting (0.5)); // cut where its clip ended
    CHECK (notes[2].pitch == 64);
    CHECK (notes[2].start == at (8.0)); // from where its clip started
    CHECK (notes[2].length == lasting (0.5));
    CHECK (notes[2].channel == 7);
    CHECK (notes[3].start == at (9.0));
    CHECK (notes[3].channel == 1);
    const auto controls = phazite::getClipControls (model, clips[0]);
    REQUIRE (! controls.empty());
    CHECK (controls.front().channel == 4);

    CHECK (phazite::describeUndo (&model) == juce::String ("Undo Consolidate"));
    phazite::undo (model);
    CHECK (phazite::getClips (model, song.keys).size() == 2);
}

TEST_CASE ("Consolidate renders a track's audio clips before its devices into one file in the Audio folder")
{
    Song song;
    auto& model = song.getSong();

    // A sine from the start for 1.5 s, and again from 2 s quieter, on Bass through Stereo, which turns it up 6 dB.
    const auto sound = phazite::test::writeSound (song.temp.folder.getChildFile ("Sine.wav"), 2.0);
    const auto loud = phazite::test::addAudioClip (model, song.bass, "Sine", sound, 0.0, 1.5);
    const auto quiet = phazite::test::addAudioClip (model, song.bass, "Sine", sound, 2.0, 1.5);
    phazite::setClipGain (model, quiet, -6.0f);
    phazite::test::addOwnDevice (model, song.bass, phazite::devices::Stereo::typeID, { { "gain", 6.0f } });
    model.getHistory().clear();

    auto& selection = getSelection (song.context);
    selection.selectOnly (loud);
    selection.addToSelection (quiet);
    CHECK (phazite::doesConsolidateRender (song.context));

    // One undo step, exact: Undo gives both clips back as they were, Redo the clip it made (UndoCheck.h).
    phazite::test::UndoCheck undoCheck (song.context);
    undoCheck.check ("Consolidate", [&song] { song.consolidate(); });
    REQUIRE (song.host.finished == juce::StringArray { "Consolidating: ok" });

    // One audio clip from the first's start to the last's end, named as they were, its file in the project's Audio folder.
    const auto clips = phazite::getClips (model, song.bass);
    REQUIRE (clips.size() == 1);
    REQUIRE (phazite::isAudioClip (model, clips[0]));
    CHECK (phazite::getClipRange (model, clips[0]).getStart() == at (0.0));
    CHECK (phazite::getClipRange (model, clips[0]).getEnd().inBeats() == doctest::Approx (7.0).epsilon (0.001));
    CHECK (phazite::getClipName (model, clips[0]) == "Sine");
    const auto file = phazite::getClipFile (model, clips[0]);
    CHECK (file.getParentDirectory() == song.project->getAudioFolder());
    CHECK (file.getFileName() == "Bass (Consolidated).wav");

    // What the clips played, with the second's gain, without Stereo, which still plays after it; silence between.
    const auto sine = juce::Decibels::gainToDecibels (0.25 / std::sqrt (2.0));
    CHECK (juce::Decibels::gainToDecibels (getLevel (file, 0.1, 1.4)) == doctest::Approx (sine).epsilon (0.05));
    CHECK (getLevel (file, 1.55, 1.95) < 1.0e-4);
    CHECK (juce::Decibels::gainToDecibels (getLevel (file, 2.1, 3.4)) == doctest::Approx (sine - 6.0).epsilon (0.05));
    CHECK (phazite::getDevices (model, song.bass).size() == 1);
    CHECK (selection.getClips() == std::vector { clips[0] });

    // One undo step, which brings both clips back.
    CHECK (phazite::describeUndo (&model) == juce::String ("Undo Consolidate"));
    phazite::undo (model);
    CHECK (phazite::getClips (model, song.bass).size() == 2);
}

TEST_CASE ("With a time range selected across tracks, Consolidate joins what lies in it on each, cut at its edges")
{
    Song song;
    auto& model = song.getSong();

    // On each track a clip from 0 to 8 with a note on every beat; the range from beat 2 to 6 over both.
    for (const auto track : { song.keys, song.bass })
    {
        const auto clip = phazite::test::addMidiClip (model, track, { at (0.0), at (8.0) });

        for (int beat = 0; beat < 8; ++beat)
            phazite::test::addMidiNote (model, clip, 60, at (beat), lasting (0.5));
    }

    model.getHistory().clear();
    auto& range = getRangeSelection (song.context);
    range.set ({ at (2.0), at (6.0) }, { song.keys, song.bass });
    song.consolidate();

    // Each track: the part before, the joined clip over the range with the four notes in it, and the part after; the range
    // stays.
    for (const auto track : { song.keys, song.bass })
    {
        CAPTURE (phazite::getTrackName (model, track));
        auto clips = phazite::getClips (model, track);
        REQUIRE (clips.size() == 3);
        std::sort (clips.begin(), clips.end(), [&model] (auto a, auto b)
                   { return phazite::getClipRange (model, a).getStart() < phazite::getClipRange (model, b).getStart(); });
        CHECK (phazite::getClipRange (model, clips[0]) == phazite::BeatRange (at (0.0), at (2.0)));
        CHECK (phazite::getClipRange (model, clips[1]) == phazite::BeatRange (at (2.0), at (6.0)));
        CHECK (phazite::getClipRange (model, clips[2]) == phazite::BeatRange (at (6.0), at (8.0)));

        auto joined = phazite::getClipNotes (model, clips[1]);
        std::sort (joined.begin(), joined.end(), [] (const auto& a, const auto& b) { return a.start < b.start; });

        // What a failure says (known bug 204: twice in CI's release builds the joined clip held no notes, never here): the
        // notes of the parts before and after, and the joined clip's children as the song holds them, whole.
        const auto joinedState = phazite::copyWholeClip (model, clips[1]);
        CAPTURE (phazite::getClipNotes (model, clips[0]).size());
        CAPTURE (phazite::getClipNotes (model, clips[2]).size());
        CAPTURE (joinedState.isValid());
        CAPTURE (joinedState.getNumChildren());
        CAPTURE (joinedState.toXmlString().toStdString());
        REQUIRE (joined.size() == 4);

        for (size_t i = 0; i < joined.size(); ++i)
            CHECK (joined[i].start == at (2.0 + (double) i));
    }

    CHECK (range.getRange() == phazite::BeatRange (at (2.0), at (6.0)));
    CHECK (phazite::describeUndo (&model) == juce::String ("Undo Consolidate"));
}

TEST_CASE ("The steps of a join over part of a MIDI clip, each checked: the notes read, the range cleared, the clip made, its notes set")
{
    // In CI's Windows release builds the range's case above found the joined clip without notes, and no build elsewhere
    // did (known bug 204). The same steps as consolidatePart() takes (model/arrangement/Consolidate.cpp), one at a time,
    // named the step: the part of the clip in the range, made as BeatRange (std::max (...), std::min (...)) of what the
    // ranges' getters return, came out empty there. Kept, so that a failure names its step again.
    Song song;
    auto& model = song.getSong();
    const auto clip = phazite::test::addMidiClip (model, song.keys, { at (0.0), at (8.0) });

    for (int beat = 0; beat < 8; ++beat)
        phazite::test::addMidiNote (model, clip, 60, at (beat), lasting (0.5));

    const phazite::BeatRange range (at (2.0), at (6.0));
    const auto read = phazite::getClipNotes (model, clip);
    REQUIRE (read.size() == 8);

    // Cut at the range's edges, as consolidatePart() cuts them.
    const auto clipRange = phazite::getClipRange (model, clip);
    CHECK (clipRange == phazite::BeatRange (at (0.0), at (8.0)));
    const auto played = clipRange.getIntersectionWith (range);
    CHECK (played == range);
    std::vector<phazite::NoteData> notes;

    for (auto note : read)
    {
        const auto from = phazite::BeatPosition::max (note.start, played.getStart()),
                   to = phazite::BeatPosition::min (note.getEnd(), played.getEnd());
        CAPTURE (note.start.inBeats());
        CAPTURE (note.getEnd().inBeats());
        CAPTURE (from.inBeats());
        CAPTURE (to.inBeats());
        CHECK ((to <= from) == (note.start < at (2.0) || note.start >= at (6.0)));

        if (to <= from)
            continue;

        note.start = from;
        note.length = to - from;
        note.id = {};
        notes.push_back (note);
    }

    CHECK (notes.size() == 4);

    {
        const phazite::UndoStep step (model, "Join by Hand");
        phazite::clearClipsIn (model, song.keys, range);
        CHECK (phazite::getClips (model, song.keys).size() == 2);
        CHECK (phazite::test::holdsExactTrackOrder (model));

        const auto joined = phazite::insertMidiClip (model, song.keys, range, nullptr, "Joined");
        REQUIRE (joined.isValid());
        CHECK (phazite::getClips (model, song.keys).size() == 3);
        CHECK (phazite::test::holdsExactTrackOrder (model));
        REQUIRE (phazite::getClipValue (model, joined).has_value());
        CHECK (phazite::getClipTrack (model, joined) == song.keys);
        const auto aliases = phazite::getAliasClips (model, joined);
        REQUIRE (aliases.size() == 1);
        CHECK (aliases.front() == joined);

        for (auto& note : notes)
            note.clip = joined;

        phazite::setClipNotes (model, joined, notes);
        const auto joinedState = phazite::copyWholeClip (model, joined); // whole: its notes beside the tree
        CAPTURE (joinedState.toXmlString().toStdString());
        CHECK (joinedState.getNumChildren() == 4);
        CHECK (phazite::getClipNotes (model, joined).size() == 4);
        CHECK (phazite::test::holdsExactTrackOrder (model));
    }

    // And consolidatePart() itself, on the other track, without the command around it.
    const auto other = phazite::test::addMidiClip (model, song.bass, { at (0.0), at (8.0) });

    for (int beat = 0; beat < 8; ++beat)
        phazite::test::addMidiNote (model, other, 60, at (beat), lasting (0.5));

    phazite::ConsolidatePart part { song.bass, range };
    part.midi = true;
    const auto made = phazite::consolidatePart (model, part, {});
    REQUIRE (made.size() == 1);
    CAPTURE (phazite::copyWholeClip (model, made.front()).toXmlString().toStdString());
    CHECK (phazite::getClipNotes (model, made.front()).size() == 4);
}

TEST_CASE ("Consolidate on a track that holds both notes and audio keeps both: each joined clip goes back")
{
    // A song opened from a file may hold a track with both (the rule, canTrackHold(), is the model's edits'); Consolidate
    // doesn't change what kinds a track holds. Until the review of known bug 235 the joined MIDI clip went in where the
    // range had been cleared, and the joined audio, which the rule refused then, was gone; with audio left outside the
    // range, the MIDI clip was refused too.
    Song song;
    auto& model = song.getSong();
    const auto sound = phazite::test::writeSound (song.temp.folder.getChildFile ("Sine.wav"), 8.0);
    const auto addAudio = [&] (double startSeconds, double seconds)
    {
        auto clip = phazite::makeAudioClip (model, "Sine", sound, phazite::toBeats (model, startSeconds), { 0.0, seconds });
        clip.track = song.keys;
        return phazite::addClipAsGiven (model, clip);
    };

    const auto notes = phazite::test::addMidiClip (model, song.keys, { at (0.0), at (8.0) });
    REQUIRE (notes.isValid());
    phazite::test::addMidiNote (model, notes, 60, at (1.0), lasting (1.0));
    const auto inRange = addAudio (0.0, 4.0), outside = addAudio (4.0, 4.0); // beats 0 to 8, and 8 to 16
    REQUIRE (inRange.isValid());
    REQUIRE (outside.isValid());

    phazite::ConsolidatePart part { song.keys, { at (0.0), at (8.0) } };
    part.midi = part.audio = true;
    const auto rendered = phazite::test::writeSound (song.temp.folder.getChildFile ("Joined.wav"), 4.0);
    std::vector<phazite::ClipID> made;

    {
        const phazite::UndoStep step (model, "Consolidate");
        made = phazite::consolidatePart (model, part, rendered);
    }

    REQUIRE (made.size() == 2);
    CHECK (phazite::getClipValue (model, made[0])->isMidi());
    CHECK (phazite::getClipNotes (model, made[0]).size() == 1);
    CHECK (phazite::getClipValue (model, made[1])->isAudio());
    CHECK (phazite::getClipTrack (model, made[1]) == song.keys);
    const auto clips = phazite::getClips (model, song.keys);
    CHECK (clips.size() == 3);
    CHECK (std::find (clips.begin(), clips.end(), outside) != clips.end());
}

TEST_CASE ("With nothing selected, Consolidate can't, and says why")
{
    Song song;
    phazite::test::addMidiClip (song.getSong(), song.keys, { at (0.0), at (4.0) });
    CHECK_FALSE (phazite::canConsolidateSelection (song.context));
    song.consolidate();
    CHECK (song.host.finished == juce::StringArray { "Consolidating: Select the clips to join, or a time range across tracks." });
}
