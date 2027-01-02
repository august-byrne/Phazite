// SPDX-License-Identifier: AGPL-3.0-or-later
// An audio clip as the audio clip editor reaches it, by ID (src/song/arrangement/AudioClipModel.h): its file and where
// all of it plays, its gain, pitch, reverse and following the song's tempo, each change one undo step; what the selection
// asks the editor dock to show; Normalize; and the Reverse, Follow Tempo and Normalize commands for the selected clips.
#include "TestEngine.h"
#include "TestTracks.h"
#include "UiTestHelpers.h"
#include "UndoCheck.h"
#include "song/arrangement/AudioClipModel.h"
#include "song/arrangement/PlaylistModel.h"
#include "song/arrangement/internal/AudioClips.h"
#include "song/arrangement/internal/Clips.h"
#include "song/arrangement/internal/Selection.h"
#include "song/arrangement/internal/Tracks.h"
#include "song/base/GridSettings.h"
#include "song/base/internal/Schema.h"
#include "song/commands/CommandRegistry.h"
#include "song/commands/SongGesture.h"
#include "song/commands/internal/Undo.h"
#include "song/mixer/MixerModel.h"
#include "song/mixer/internal/Mixer.h"
#include "song/notes/NotesModel.h"
#include "song/project/ProjectContext.h"
#include "song/project/internal/Project.h"
#include "song/project/internal/ProjectContext.h"
#include "song/transport/internal/Tempo.h"

#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <vector>

namespace
{
phazite::BeatPosition beat (double beats)
{
    return phazite::BeatPosition::fromBeats (beats);
}

// An open project at 120 BPM (a beat is half a second) with tracks A and B: A with a MIDI clip from beat 4 to 8, and B
// with an audio clip from beat 0 to 8, a sine 4 seconds long.
struct Song
{
    Song()
    {
        const auto tracks = phazite::ensureTracks (*song, 2);
        a = tracks[0];
        b = tracks[1];
        setSong (context, song.get());

        midi = phazite::insertMidiClip (*song, a, { beat (4.0), beat (8.0) }, nullptr);
        REQUIRE (midi.isValid());

        const auto file = phazite::test::writeSound (temp.folder.getChildFile ("Tone.wav"), 4.0);
        const auto imported = phazite::importFiles (context, { file.getFullPathName() }, b, beat (0.0));
        REQUIRE (imported.size() == 1);
        audio = imported[0];
        song->getHistory().clear();
    }

    ~Song() { setSong (context, nullptr); }

    phazite::AudioClipInfo get() const
    {
        const auto info = phazite::getAudioClip (context, audio);
        REQUIRE (info.has_value());
        return *info;
    }

    juce::String describeUndo() const { return phazite::describeUndo (song.get()); }

    phazite::test::TemporaryFolder temp;
    phazite::Song::Ptr song = phazite::createSong();
    phazite::ProjectContext context { phazite::test::getEngineContext() };
    phazite::TrackID a, b;
    phazite::ClipID midi, audio;
};
} // namespace

TEST_CASE ("An audio clip by ID: its file, where all of it plays, and how")
{
    Song song;
    const auto info = song.get();
    CHECK (info.clip.id == song.audio);
    CHECK (info.clip.track == song.b);
    CHECK (info.fileName == juce::String ("Tone.wav"));
    CHECK (info.sampleRate == doctest::Approx (44100.0));
    CHECK (info.channels == 1);
    CHECK (info.seconds == doctest::Approx (4.0));
    CHECK (info.content.getStart().inBeats() == doctest::Approx (0.0));
    CHECK (info.content.getEnd().inBeats() == doctest::Approx (8.0));
    CHECK (info.gain == doctest::Approx (0.0f));
    CHECK (info.pitch == doctest::Approx (0.0f));
    CHECK_FALSE (info.reversed);
    CHECK_FALSE (info.followsTempo);
    CHECK (info.tempo == doctest::Approx (0.0));
    CHECK (info.state == phazite::AudioState::ready);

    // Trimmed, the clip plays less of its file, which plays where it did.
    phazite::trimClipStart (song.context, song.audio, beat (2.0));
    CHECK (song.get().clip.range.getStart().inBeats() == doctest::Approx (2.0));
    CHECK (song.get().content.getStart().inBeats() == doctest::Approx (0.0));

    // A MIDI clip isn't one, and neither is nothing.
    CHECK_FALSE (phazite::getAudioClip (song.context, song.midi).has_value());
    CHECK_FALSE (phazite::getAudioClip (song.context, {}).has_value());
}

TEST_CASE ("An audio clip's end stops where its audio does, though its start was trimmed")
{
    Song song;
    phazite::trimClipStart (song.context, song.audio, beat (2.0)); // a second of the file off its start
    phazite::trimClipEnd (song.context, song.audio, beat (12.0));
    CHECK (song.get().clip.range.getEnd().inBeats() == doctest::Approx (8.0)); // not 10: the file ends there
}

TEST_CASE ("An audio clip's gain and pitch change as undo steps of their own, within the editor's range")
{
    Song song;
    auto& context = song.context;

    phazite::setClipGain (context, song.audio, 6.0f);
    CHECK (song.get().gain == doctest::Approx (6.0f));
    CHECK (song.describeUndo() == juce::String ("Undo Change Clip Gain"));
    phazite::setClipGain (context, song.audio, 100.0f);
    CHECK (song.get().gain == doctest::Approx (phazite::maxClipGain));
    phazite::setClipGain (context, song.audio, -100.0f);
    CHECK (song.get().gain == doctest::Approx (phazite::minClipGain));
    phazite::undo (*song.song);
    phazite::undo (*song.song);
    CHECK (song.get().gain == doctest::Approx (6.0f));

    // In semitones, with cents as hundredths, the clip keeping its length.
    phazite::setClipPitch (context, song.audio, 2.15f);
    CHECK (song.get().pitch == doctest::Approx (2.15f));
    CHECK (song.get().clip.range.getEnd().inBeats() == doctest::Approx (8.0));
    CHECK (song.describeUndo() == juce::String ("Undo Change Clip Pitch"));
    phazite::setClipPitch (context, song.audio, -100.0f);
    CHECK (song.get().pitch == doctest::Approx (-phazite::maxClipPitch));

    // A drag of a field is one step, however many values it sets.
    {
        phazite::SongGesture drag (context, "Change Clip Gain");

        for (const auto gain : { 1.0f, 2.0f, 3.0f })
            phazite::setClipGain (context, song.audio, gain);
    }

    CHECK (song.get().gain == doctest::Approx (3.0f));
    phazite::undo (*song.song);
    CHECK (song.get().gain == doctest::Approx (6.0f));
}

TEST_CASE ("The inspector's edits change an audio clip's gain and pitch with its start and length, and leave a MIDI clip's be")
{
    Song song;
    auto& context = song.context;
    const std::vector clips { song.audio, song.midi };

    // By an amount: the audio clip's gain; set: its pitch, as one undo step for both clips.
    phazite::changeClips (context, clips, phazite::ClipProperty::gain, -3.0);
    CHECK (song.get().gain == doctest::Approx (-3.0f));
    phazite::setClipsTo (context, clips, phazite::ClipProperty::pitch, 5.0);
    CHECK (song.get().pitch == doctest::Approx (5.0f));
    CHECK (song.describeUndo() == juce::String ("Undo Change Clip Pitch"));

    // Moved together, as far as the earlier (the audio clip, at the song's start) can go: not at all, back.
    phazite::changeClips (context, clips, phazite::ClipProperty::start, -2.0);
    CHECK (song.get().clip.range.getStart().inBeats() == doctest::Approx (0.0));
    CHECK (phazite::getClip (context, song.midi)->range.getStart().inBeats() == doctest::Approx (4.0));

    // Set, the earlier goes there and the other with it; each length becomes the one set.
    phazite::setClipsTo (context, clips, phazite::ClipProperty::start, 2.0);
    CHECK (song.get().clip.range.getStart().inBeats() == doctest::Approx (2.0));
    CHECK (phazite::getClip (context, song.midi)->range.getStart().inBeats() == doctest::Approx (6.0));
    phazite::setClipsTo (context, clips, phazite::ClipProperty::length, 2.0);
    CHECK (song.get().clip.range.getLength().inBeats() == doctest::Approx (2.0));
    CHECK (phazite::getClip (context, song.midi)->range.getLength().inBeats() == doctest::Approx (2.0));
    CHECK (song.describeUndo() == juce::String ("Undo Change Clip Length"));
}

TEST_CASE ("The inspector's edits change an audio clip's fades, in seconds, within the clip, each as one undo step")
{
    Song song; // the clip is 8 beats, 4 seconds, long
    auto& context = song.context;
    const std::vector clips { song.audio, song.midi };
    phazite::test::UndoCheck undo (*song.song);
    const auto fade = [&] (bool fadeIn) { return phazite::getClipFadeSeconds (context, song.audio, fadeIn); };
    CHECK (fade (true) == doctest::Approx (0.0));

    undo.check ("a fade in set", [&] { phazite::setClipsTo (context, clips, phazite::ClipProperty::fadeIn, 0.5); });
    CHECK (fade (true) == doctest::Approx (0.5));
    CHECK (song.get().clip.fadeIn == doctest::Approx (0.125)); // a part of its length, as the playlist draws it
    CHECK (song.describeUndo() == juce::String ("Undo Change Fade In"));

    undo.check ("a fade out set", [&] { phazite::setClipsTo (context, clips, phazite::ClipProperty::fadeOut, 1.0); });
    CHECK (fade (false) == doctest::Approx (1.0));
    CHECK (song.describeUndo() == juce::String ("Undo Change Fade Out"));

    undo.check ("a fade in made longer", [&] { phazite::changeClips (context, clips, phazite::ClipProperty::fadeIn, 0.25); });
    CHECK (fade (true) == doctest::Approx (0.75));

    // No shorter than nothing.
    phazite::changeClips (context, clips, phazite::ClipProperty::fadeIn, -10.0);
    CHECK (fade (true) == doctest::Approx (0.0));

    // The MIDI clip has none.
    CHECK (phazite::getClipFadeSeconds (context, song.midi, true) == doctest::Approx (0.0));
    undo.walkBackAndForth();
}

TEST_CASE ("A reversed clip plays the same part of its audio, backwards, where it is")
{
    Song song;
    auto& context = song.context;

    // The clip plays the file from half a second in, for two and a half seconds.
    phazite::trimClipStart (context, song.audio, beat (1.0));
    phazite::trimClipEnd (context, song.audio, beat (6.0));
    song.song->getHistory().clear();

    phazite::setClipReversed (context, song.audio, true);
    CHECK (song.get().reversed);
    CHECK (song.describeUndo() == juce::String ("Undo Reverse Clip"));
    CHECK (song.get().clip.range.getStart().inBeats() == doctest::Approx (1.0));
    CHECK (song.get().clip.range.getEnd().inBeats() == doctest::Approx (6.0));

    // Backwards, the file's last second (which the clip doesn't play) comes first: the clip starts two beats into it.
    CHECK (song.get().content.getStart().inBeats() == doctest::Approx (-1.0));
    CHECK (song.get().content.getEnd().inBeats() == doctest::Approx (7.0));

    // Phazite renders the file reversed in the background; the clip is silent until the render is ready.
    CHECK (song.get().state != phazite::AudioState::missing);
    CHECK (phazite::test::dispatchMessagesUntil ([&song] { return song.get().state == phazite::AudioState::ready; }));

    phazite::undo (*song.song);
    CHECK_FALSE (song.get().reversed);
    CHECK (song.get().content.getStart().inBeats() == doctest::Approx (0.0));

    phazite::redo (*song.song);
    CHECK (song.get().reversed);
    CHECK (song.get().content.getStart().inBeats() == doctest::Approx (-1.0));

    phazite::setClipReversed (context, song.audio, false);
    CHECK_FALSE (song.get().reversed);
    CHECK (song.describeUndo() == juce::String ("Undo Play Clip Forwards"));
    CHECK (song.get().content.getStart().inBeats() == doctest::Approx (0.0));
}

TEST_CASE ("A clip that follows the tempo keeps its start and its audio, and its own tempo stretches it")
{
    Song song;
    auto& context = song.context;
    phazite::trimClipStart (context, song.audio, beat (2.0)); // it plays the file from a second in
    song.song->getHistory().clear();

    // From the song's tempo, so nothing changes yet.
    phazite::setClipFollowsTempo (context, song.audio, true);
    CHECK (song.describeUndo() == juce::String ("Undo Follow Tempo"));
    CHECK (song.get().followsTempo);
    CHECK (song.get().tempo == doctest::Approx (120.0));
    CHECK (song.get().clip.range.getStart().inBeats() == doctest::Approx (2.0));
    CHECK (song.get().clip.range.getEnd().inBeats() == doctest::Approx (8.0));
    CHECK (song.get().content.getStart().inBeats() == doctest::Approx (0.0));
    CHECK (song.get().content.getEnd().inBeats() == doctest::Approx (8.0));

    // The time in the file that plays at a beat, which the waveforms draw: a second in where the clip starts.
    const auto& model = *song.song;
    REQUIRE (phazite::isAudioClip (model, song.audio));
    CHECK (phazite::getFileTimeAt (model, song.audio, beat (2.0)) == doctest::Approx (1.0));
    CHECK (phazite::getFileTimeAt (model, song.audio, beat (0.0)) == doctest::Approx (0.0)); // trimmed off

    // Played at 60 BPM, the audio plays twice as fast in the song, and the clip ends sooner.
    phazite::setClipTempo (context, song.audio, 60.0);
    CHECK (song.describeUndo() == juce::String ("Undo Change Clip Tempo"));
    CHECK (song.get().tempo == doctest::Approx (60.0));
    CHECK (song.get().clip.range.getStart().inBeats() == doctest::Approx (2.0));
    CHECK (song.get().clip.range.getEnd().inBeats() == doctest::Approx (5.0));
    CHECK (song.get().content.getStart().inBeats() == doctest::Approx (1.0));
    CHECK (song.get().content.getEnd().inBeats() == doctest::Approx (5.0));
    CHECK (phazite::getFileTimeAt (model, song.audio, beat (2.0)) == doctest::Approx (1.0)); // the same audio
    CHECK (phazite::getFileTimeAt (model, song.audio, beat (3.0)) == doctest::Approx (2.0)); // a beat a second
    phazite::setClipTempo (context, song.audio, 1000.0);
    CHECK (song.get().tempo == doctest::Approx (phazite::maxClipTempo));
    phazite::undo (*song.song);

    // At its own speed again, from where it starts.
    phazite::setClipFollowsTempo (context, song.audio, false);
    CHECK (song.describeUndo() == juce::String ("Undo Stop Following Tempo"));
    CHECK_FALSE (song.get().followsTempo);
    CHECK (song.get().tempo == doctest::Approx (0.0));
    CHECK (song.get().clip.range.getStart().inBeats() == doctest::Approx (2.0));
    CHECK (song.get().clip.range.getEnd().inBeats() == doctest::Approx (8.0));
    CHECK (song.get().content.getStart().inBeats() == doctest::Approx (0.0));

    phazite::undo (*song.song);
    CHECK (song.get().followsTempo);
    CHECK (song.get().clip.range.getEnd().inBeats() == doctest::Approx (5.0));

    // A tempo setting changes nothing while the clip plays at its own speed.
    phazite::undo (*song.song);
    phazite::undo (*song.song);
    CHECK_FALSE (song.get().followsTempo);
    phazite::setClipTempo (context, song.audio, 90.0);
    CHECK (song.get().clip.range.getEnd().inBeats() == doctest::Approx (8.0));
}

TEST_CASE ("Where one of a track's audio clips ends or fades into the next, the one at that beat is the one that plays from there")
{
    Song song;
    auto& context = song.context;
    constexpr int numBars = 16;
    constexpr double tempo = 124.0, barSeconds = 240.0 / tempo;
    phazite::setTempo (*song.song, tempo);
    const auto file = phazite::test::writeSound (song.temp.folder.getChildFile ("Loop.wav"), 2.0);
    const auto tracks = phazite::ensureTracks (*song.song, 8);
    auto track = tracks.begin() + 2; // after the song's own

    // Loops a bar long, one after the other: how long each plays, and how many beats after the one before it starts. Its end is
    // worked out in seconds, which puts it right where the next one starts, or a hair before or past it; a file's, of whole
    // samples, is up to one of them past it, where a copy put on its end starts then; and one may fade into the next for a few
    // milliseconds, as an edit or a punch-in leaves it.
    struct Row
    {
        double seconds, beatsApart;
    };

    const auto wholeSamples = std::ceil (barSeconds * 44100.0) / 44100.0;

    for (const auto& row :
         { Row { barSeconds, 4.0 }, Row { barSeconds + 1.0e-9, 4.0 }, Row { barSeconds - 1.0e-9, 4.0 }, Row { wholeSamples, 4.0 },
           Row { wholeSamples, wholeSamples * tempo / 60.0 }, Row { barSeconds + 0.005, 4.0 } })
    {
        CAPTURE (row.seconds);
        CAPTURE (row.beatsApart);
        std::vector<phazite::ClipID> loops;

        for (int bar = 0; bar < numBars; ++bar)
        {
            auto loop = phazite::makeAudioClip (*song.song, "Loop", file, beat (row.beatsApart * bar), { 0.0, row.seconds });
            loop.track = *track;
            loops.push_back (phazite::addClip (*song.song, loop));
        }

        for (int bar = 0; bar < numBars; ++bar)
        {
            CAPTURE (bar);
            CHECK (phazite::getAudioClipNearest (context, *track, beat (4.0 * bar)) == loops[(size_t) bar]);
            CHECK (phazite::getAudioClipNearest (context, *track, beat (4.0 * bar + 3.99)) == loops[(size_t) bar]);
        }

        CHECK (phazite::getAudioClipNearest (context, *track, beat (4.0 * numBars)) == loops.back()); // the nearest
        ++track;
    }
}

TEST_CASE ("The selection says which editor the dock's first tab shows, and which audio clip")
{
    Song song;
    auto& context = song.context;
    auto& selection = context.getSongSelection();

    // Nothing chosen yet, as a project opens: the lower panel's track is the first (MixerModel.h: getShownChannel()), whose
    // clips are MIDI, which the clip editor shows as the Devices view shows its devices.
    CHECK (phazite::getClipTypeToEdit (context) == phazite::ClipType::midi);

    selection.add (song.midi);
    CHECK (phazite::getClipTypeToEdit (context) == phazite::ClipType::midi);
    CHECK_FALSE (phazite::getAudioClipToEdit (context, beat (0.0)).has_value());

    // MIDI clips win: the piano roll shows them.
    selection.add (song.audio);
    CHECK (phazite::getClipTypeToEdit (context) == phazite::ClipType::midi);

    selection.clear();
    selection.add (song.audio);
    CHECK (phazite::getClipTypeToEdit (context) == phazite::ClipType::audio);
    CHECK (phazite::getAudioClipToEdit (context, beat (0.0)) == song.audio);

    // A track: its audio clip, the one at the playhead or the nearest; a track without audio clips shows in the piano roll.
    selection.clear();
    selection.add (song.b);
    CHECK (phazite::getClipTypeToEdit (context) == phazite::ClipType::audio);
    CHECK (phazite::getAudioClipToEdit (context, beat (20.0)) == song.audio);
    CHECK (phazite::getAudioClipNearest (context, song.b, beat (3.0)) == song.audio);
    CHECK_FALSE (phazite::getAudioClipNearest (context, song.a, beat (3.0)).has_value());

    selection.clear();
    selection.add (song.a);
    CHECK (phazite::getClipTypeToEdit (context) == phazite::ClipType::midi);
    CHECK_FALSE (phazite::getAudioClipToEdit (context, beat (0.0)).has_value());

    // Whether the selection asks for an editor by what it names (isClipEditorAskedFor()): its clips, MIDI ones first; a track
    // or nothing asks for neither, which then shows the lower panel's track.
    using phazite::ClipType;
    CHECK_FALSE (phazite::isClipEditorAskedFor (context, ClipType::midi));
    CHECK_FALSE (phazite::isClipEditorAskedFor (context, ClipType::audio));
    selection.selectOnly (song.audio);
    CHECK (phazite::isClipEditorAskedFor (context, ClipType::audio));
    CHECK_FALSE (phazite::isClipEditorAskedFor (context, ClipType::midi));
    selection.add (song.midi);
    CHECK (phazite::isClipEditorAskedFor (context, ClipType::midi));
    CHECK_FALSE (phazite::isClipEditorAskedFor (context, ClipType::audio));
    selection.clear();
    CHECK_FALSE (phazite::isClipEditorAskedFor (context, ClipType::midi));
    CHECK_FALSE (phazite::isClipEditorAskedFor (context, ClipType::audio));
}

TEST_CASE ("The clip editor applies to what is selected, but a folder or the master, which hold no clips")
{
    // The owner, 2026-12-04: the lower panel's tabs "could show up when you click on something that uses them". The clip
    // editor's tab follows this.
    Song song;
    auto& context = song.context;
    auto& selection = context.getSongSelection();
    CHECK (phazite::clipEditorApplies (context)); // nothing selected: the editor keeps what it showed

    selection.selectOnly (song.a);
    CHECK (phazite::clipEditorApplies (context));
    selection.selectOnly (song.midi);
    CHECK (phazite::clipEditorApplies (context));

    // A folder holds no clips; a track that has none yet can.
    const auto folder = phazite::groupIntoFolder (*song.song, { song.a }, nullptr);
    const auto empty = phazite::test::addTrackNamed (*song.song, "Reverb");
    selection.selectOnly (folder);
    CHECK_FALSE (phazite::clipEditorApplies (context));
    selection.selectOnly (empty);
    CHECK (phazite::clipEditorApplies (context));

    // With no track selected, a selected device's channel says: the master's and a folder's don't, a track's does.
    const auto addReverb = [&context] (phazite::TrackID channel)
    {
        for (const auto& type : phazite::getDeviceTypes (context))
            if (type.identity.identifier == juce::String ("phaziteReverb"))
                phazite::addEffect (context, channel, type);

        const auto effects = phazite::getEffects (context, channel);
        REQUIRE_FALSE (effects.empty());
        return effects.back().id;
    };

    selection.selectOnly (addReverb ({}));
    CHECK_FALSE (phazite::clipEditorApplies (context));
    selection.selectOnly (addReverb (folder));
    CHECK_FALSE (phazite::clipEditorApplies (context));

    // Nothing selected: the lower panel keeps the track it showed (MixerModel.h: getShownChannel()), the folder, which holds
    // none still.
    selection.clear();
    CHECK_FALSE (phazite::clipEditorApplies (context));

    selection.selectOnly (addReverb (song.b));
    CHECK (phazite::clipEditorApplies (context));

    // Nothing selected again, the track kept; and no project: nothing to hide it for.
    selection.clear();
    CHECK (phazite::clipEditorApplies (context));
    setSong (context, nullptr);
    CHECK (phazite::clipEditorApplies (context));
    setSong (context, song.song.get());
}

TEST_CASE ("The clip editor doesn't apply to a song of folders alone, whose first the lower panel shows, but waits for "
           "the first track in a song without any")
{
    // The lower panel shows one track (MixerModel.h: getShownChannel()); with nothing chosen, the first that holds clips, else
    // the first of any kind, else the master. The clip editor's tab follows what it shows, chosen or not: a folder
    // holds no clips; the master shown for want of any track (a song without tracks) keeps the tab, empty.
    auto song = phazite::createSong();
    phazite::ProjectContext context { phazite::test::getEngineContext() };
    setSong (context, song.get());
    auto& selection = context.getSongSelection();

    phazite::deleteTracks (*song, phazite::getTrackIDs (*song), nullptr);
    REQUIRE (phazite::getTrackIDs (*song).empty());
    CHECK (phazite::getShownChannel (context) == phazite::TrackID());
    CHECK (phazite::clipEditorApplies (context));

    // Two folders, nothing selected, nothing chosen: the first shows, and the clip editor doesn't apply.
    const auto folder = phazite::insertFolder (*song, {}, nullptr);
    const auto second = phazite::insertFolder (*song, folder, nullptr);
    REQUIRE (folder.isValid());
    REQUIRE (second.isValid());
    selection.clear();
    CHECK_FALSE (phazite::getChosenChannel (context).has_value());
    CHECK (phazite::getShownChannel (context) == folder);
    CHECK_FALSE (phazite::clipEditorApplies (context));

    // The second selected, then nothing: it is kept, and still holds none.
    selection.selectOnly (second);
    CHECK_FALSE (phazite::clipEditorApplies (context));
    selection.clear();
    CHECK (phazite::getShownChannel (context) == second);
    CHECK_FALSE (phazite::clipEditorApplies (context));

    // A track added: it shows where nothing is chosen, and the clip editor applies to it.
    const auto track = phazite::insertTrack (*song, second, nullptr);
    REQUIRE (track.isValid());
    selection.selectOnly (track);
    selection.clear();
    CHECK (phazite::getShownChannel (context) == track);
    CHECK (phazite::clipEditorApplies (context));
    setSong (context, nullptr);
}

TEST_CASE ("A device of a track selected asks the clip editor for that track's clips, as the track selected does")
{
    // The owner, 2026-12-17: the lower panel shows one track, the clip editor's and the Devices view's alike.
    Song song;
    auto& context = song.context;
    auto& selection = context.getSongSelection();
    const auto addReverb = [&context] (phazite::TrackID channel)
    {
        for (const auto& type : phazite::getDeviceTypes (context))
            if (type.identity.identifier == juce::String ("phaziteReverb"))
                phazite::addEffect (context, channel, type);

        const auto effects = phazite::getEffects (context, channel);
        REQUIRE_FALSE (effects.empty());
        return effects.back().id;
    };

    // The audio track's: its audio clip, at the beat or the nearest; the MIDI track's: the piano roll.
    selection.selectOnly (addReverb (song.b));
    CHECK (phazite::getClipTypeToEdit (context) == phazite::ClipType::audio);
    CHECK (phazite::getAudioClipToEdit (context, beat (20.0)) == song.audio);
    selection.selectOnly (addReverb (song.a));
    CHECK (phazite::getClipTypeToEdit (context) == phazite::ClipType::midi);
    CHECK_FALSE (phazite::getAudioClipToEdit (context, beat (0.0)).has_value());

    // Nothing selected: the panel keeps the MIDI track, the piano roll's; after the audio clip, the audio track, whose clip the
    // audio clip editor shows still (the selection asks it for none: it follows the panel's track itself).
    selection.clear();
    CHECK (phazite::getClipTypeToEdit (context) == phazite::ClipType::midi);
    selection.selectOnly (song.audio);
    selection.clear();
    CHECK (phazite::getShownChannel (context) == std::optional (song.b));
    CHECK (phazite::getClipTypeToEdit (context) == phazite::ClipType::audio);
    CHECK_FALSE (phazite::getAudioClipToEdit (context, beat (0.0)).has_value());
}

TEST_CASE ("Notes selected are those still there, for the clip editor as for the piano roll")
{
    // One rule of what "notes selected" means (Notes.h: hasSelectedNotes(), getSelectedNotes()): a note that is gone counts no
    // more for the clip editor's choice than for the piano roll's.
    Song song;
    auto& context = song.context;
    auto& selection = context.getSongSelection();
    phazite::NoteRef note;

    {
        const phazite::UndoStep step (*song.song, "Add Note");
        note = phazite::addNote (context, song.midi, 60, beat (5.0), phazite::BeatDuration::fromBeats (1.0), 100);
    }

    REQUIRE (note.isValid());
    selection.selectOnly (song.b); // the audio track: the audio clip editor
    REQUIRE (phazite::getClipTypeToEdit (context) == phazite::ClipType::audio);
    selection.setNoteClips ({ song.midi });
    selection.selectNotes ({ note });
    REQUIRE (selection.getNotes() == std::vector { note });
    CHECK (phazite::getClipTypeToEdit (context) == phazite::ClipType::midi);

    // The note deleted, still named by the selection: none selected, and the lower panel's track says.
    phazite::undo (*song.song);
    REQUIRE (selection.getNotes().empty());
    CHECK (phazite::getClipTypeToEdit (context) == phazite::ClipType::audio);
}

namespace
{
// Writes a WAV file of a sine at 220 Hz, a part of it at each level (as a share of full scale), each part some seconds long.
juce::File writeLevels (const juce::File& file, std::initializer_list<std::pair<double, float>> parts)
{
    constexpr double sampleRate = 44100.0;
    juce::AudioBuffer<float> buffer (1, 0);

    for (const auto& [seconds, level] : parts)
    {
        const auto start = buffer.getNumSamples(), length = (int) (seconds * sampleRate);
        buffer.setSize (1, start + length, true);

        for (int i = 0; i < length; ++i)
            buffer.setSample (0, start + i,
                              level * (float) std::sin (juce::MathConstants<double>::twoPi * 220.0 * (start + i) / sampleRate));
    }

    file.getParentDirectory().createDirectory();
    std::unique_ptr<juce::OutputStream> stream = std::make_unique<juce::FileOutputStream> (file);
    auto writer = juce::WavAudioFormat().createWriterFor (
        stream, juce::AudioFormatWriterOptions {}.withSampleRate (sampleRate).withNumChannels (1).withBitsPerSample (24));
    REQUIRE (writer != nullptr);
    writer->writeFromAudioSampleBuffer (buffer, 0, buffer.getNumSamples());
    return file;
}

// Imports a file onto track B at a beat, as a new clip.
phazite::ClipID importAt (Song& song, const juce::File& file, double start)
{
    const auto imported = phazite::importFiles (song.context, { file.getFullPathName() }, song.b, beat (start));
    REQUIRE (imported.size() == 1);
    return imported[0];
}

float getGain (Song& song, phazite::ClipID clip)
{
    const auto info = phazite::getAudioClip (song.context, clip);
    REQUIRE (info.has_value());
    return info->gain;
}

// Normalize's work, which reads the clip's audio in the background (known bug 123), waited for.
void waitForAudioWork (const phazite::ProjectContext& context)
{
    REQUIRE (phazite::test::runTimersUntil ([&context] { return ! phazite::isReadingAudio (context); }));
}

void normalize (phazite::ProjectContext& context, phazite::ClipID clip)
{
    phazite::normalizeClip (context, clip);
    waitForAudioWork (context);
}

// The gain Normalize gives a clip that peaks at a level (a share of full scale).
float normalizedGainFor (float peak)
{
    return phazite::normalizedPeak - juce::Decibels::gainToDecibels (peak);
}
} // namespace

TEST_CASE ("Normalize sets an audio clip's gain from the loudest peak of the part of its file it plays, as one undo step")
{
    Song song;
    auto& context = song.context;

    // The tone peaks at a quarter of full scale, -12 dB: its gain goes up by 11 dB, to play its peak at -1 dB.
    CHECK (phazite::getClipPeak (*song.song, song.audio).value_or (0.0f) == doctest::Approx (0.25f).epsilon (0.001));
    phazite::normalizeClip (context, song.audio);
    CHECK (song.get().gain == doctest::Approx (0.0f)); // its audio is read in the background, the step made after
    waitForAudioWork (context);
    CHECK (song.get().gain == doctest::Approx (normalizedGainFor (0.25f)).epsilon (0.001));
    CHECK (song.describeUndo() == juce::String ("Undo Normalize Clip"));
    phazite::undo (*song.song);
    CHECK (song.get().gain == doctest::Approx (0.0f));

    // Whatever the gain was: the file is loud for 2 seconds (4 beats at 120 BPM), then quiet for 2. Only the part a clip
    // plays counts, so a clip trimmed to the quiet part goes up further.
    const auto loudThenQuiet = writeLevels (song.temp.folder.getChildFile ("Loud then quiet.wav"), { { 2.0, 0.9f }, { 2.0, 0.1f } });
    const auto whole = importAt (song, loudThenQuiet, 16.0);
    phazite::setClipGain (context, whole, 6.0f);
    normalize (context, whole);
    CHECK (getGain (song, whole) == doctest::Approx (normalizedGainFor (0.9f)).epsilon (0.001));

    const auto quietPart = importAt (song, loudThenQuiet, 32.0);
    phazite::trimClipStart (context, quietPart, beat (36.0));
    normalize (context, quietPart);
    CHECK (getGain (song, quietPart) == doctest::Approx (normalizedGainFor (0.1f)).epsilon (0.001));

    // Within the editor's range: a clip too quiet for it goes up as far as it can, and a silent one, which has no peak, and a
    // MIDI clip keep their gains, with no undo step.
    const auto nearlySilent = importAt (song, writeLevels (song.temp.folder.getChildFile ("Whisper.wav"), { { 1.0, 0.0005f } }), 48.0);
    normalize (context, nearlySilent);
    CHECK (getGain (song, nearlySilent) == doctest::Approx (phazite::maxClipGain));

    const auto silent = importAt (song, writeLevels (song.temp.folder.getChildFile ("Silence.wav"), { { 1.0, 0.0f } }), 56.0);
    const auto steps = song.describeUndo();
    normalize (context, silent);
    normalize (context, song.midi);
    CHECK (getGain (song, silent) == doctest::Approx (0.0f));
    CHECK (song.describeUndo() == steps);
}

TEST_CASE ("Normalize is a command for the selected audio clips, each from its own peak, as one undo step")
{
    Song song;
    auto& context = song.context;
    phazite::CommandRegistry registry;
    phazite::addSelectionCommands (registry, getSelection (context), getRangeSelection (context), &context);
    const auto* normalize = registry.find ("clip.normalize");
    REQUIRE (normalize != nullptr);

    context.getSongSelection().add (song.midi);
    CHECK_FALSE (normalize->isEnabled());

    // Two audio clips at different levels: each plays its peak at -1 dB.
    const auto loud = importAt (song, writeLevels (song.temp.folder.getChildFile ("Loud.wav"), { { 1.0, 0.8f } }), 16.0);
    context.getSongSelection().add (song.audio);
    context.getSongSelection().add (loud);
    CHECK (normalize->isEnabled());
    CHECK (registry.invoke ("clip.normalize"));
    waitForAudioWork (context);
    CHECK (song.get().gain == doctest::Approx (normalizedGainFor (0.25f)).epsilon (0.001));
    CHECK (getGain (song, loud) == doctest::Approx (normalizedGainFor (0.8f)).epsilon (0.001));
    CHECK (song.describeUndo() == juce::String ("Undo Normalize"));

    phazite::undo (*song.song);
    CHECK (song.get().gain == doctest::Approx (0.0f));
    CHECK (getGain (song, loud) == doctest::Approx (0.0f));
}

TEST_CASE ("Reverse and Follow Tempo are commands for the selected audio clips")
{
    Song song;
    auto& context = song.context;
    phazite::CommandRegistry registry;
    phazite::addSelectionCommands (registry, getSelection (context), getRangeSelection (context), &context);
    const auto* reverse = registry.find ("clip.reverse");
    const auto* follow = registry.find ("clip.followTempo");
    REQUIRE (reverse != nullptr);
    REQUIRE (follow != nullptr);

    // Nothing to act on with only a MIDI clip selected.
    context.getSongSelection().add (song.midi);
    CHECK_FALSE (reverse->isEnabled());
    CHECK_FALSE (follow->isEnabled());

    context.getSongSelection().add (song.audio);
    CHECK (reverse->isEnabled());
    CHECK_FALSE (reverse->isTicked());
    CHECK (registry.invoke ("clip.reverse"));
    CHECK (song.get().reversed);
    CHECK (reverse->isTicked());
    CHECK (song.describeUndo() == juce::String ("Undo Reverse"));

    CHECK (registry.invoke ("clip.followTempo"));
    CHECK (song.get().followsTempo);
    CHECK (follow->isTicked());

    // Again, they turn off.
    CHECK (registry.invoke ("clip.reverse"));
    CHECK_FALSE (song.get().reversed);
    CHECK (registry.invoke ("clip.followTempo"));
    CHECK_FALSE (song.get().followsTempo);
}

TEST_CASE ("A slip keeps the part a clip plays inside its file, as long as it was, backwards or forwards")
{
    // Reversed, a slip cut the part at the file's start, so that it shrank, down to no length; forwards it ran past the
    // file's end into silence (known bug 47).
    Song song;
    auto& context = song.context;
    phazite::trimClipStart (context, song.audio, beat (1.0));
    phazite::trimClipEnd (context, song.audio, beat (6.0)); // half a second in, for two and a half seconds
    song.song->getHistory().clear();
    phazite::test::UndoCheck undo (*song.song);

    const auto part = [&song] { return phazite::getFilePart (*phazite::getClipValue (*song.song, song.audio)); };
    const auto slip = [&song, &context] (double beats)
    {
        const phazite::UndoStep step (*song.song, "Slip Clip");
        phazite::slipClip (context, song.audio, phazite::getSlipOffset (context, song.audio), beat (20.0), beat (20.0 + beats));
    };

    const auto checkPart = [&part] (double start)
    {
        CHECK (part().start == doctest::Approx (start));
        CHECK (part().end - part().start == doctest::Approx (2.5));
    };

    SUBCASE ("Forwards")
    {
        undo.check ("slipped far earlier", [&] { slip (-20.0); });
        checkPart (1.5); // its end at the file's
        undo.check ("slipped far later", [&] { slip (20.0); });
        checkPart (0.0);
    }

    SUBCASE ("Reversed")
    {
        undo.check ("reversed", [&] { phazite::setClipReversed (context, song.audio, true); });
        undo.check ("slipped far earlier", [&] { slip (-20.0); });
        checkPart (0.0); // backwards, what plays after its part is the file's start
        undo.check ("slipped far later", [&] { slip (20.0); });
        checkPart (1.5);
    }

    CHECK (song.get().clip.range.getStart().inBeats() == doctest::Approx (1.0));
    CHECK (song.get().clip.range.getEnd().inBeats() == doctest::Approx (6.0));
    undo.walkBackAndForth();
}

TEST_CASE ("A clip that plays more than its whole file can't slip: the part it plays stays as it is, backwards too")
{
    // Its part longer than its file: a slip held it at the file's start, and reversed cut it at the file's start
    // (part.start below 0).
    Song song;
    auto& context = song.context;
    auto clip = *phazite::getClipValue (*song.song, song.audio);
    const auto fileLength = phazite::getClipFileLength (*song.song, song.audio);
    REQUIRE (fileLength == doctest::Approx (4.0));
    clip.fileStart = 0.0;
    clip.fileEnd = fileLength + 1.0;
    phazite::setClip (*song.song, clip);
    song.song->getHistory().clear();

    const auto part = [&song] { return phazite::getFilePart (*phazite::getClipValue (*song.song, song.audio)); };
    const auto slip = [&song, &context] (double beats)
    {
        const phazite::UndoStep step (*song.song, "Slip Clip");
        phazite::slipClip (context, song.audio, phazite::getSlipOffset (context, song.audio), beat (20.0), beat (20.0 + beats));
    };

    const auto checkPart = [&part, fileLength]
    {
        CHECK (part().start == doctest::Approx (0.0));
        CHECK (part().end == doctest::Approx (fileLength + 1.0));
    };

    for (const auto reversed : { false, true })
    {
        CAPTURE (reversed);
        phazite::setClipReversed (context, song.audio, reversed);
        slip (-3.0);
        checkPart();
        slip (3.0);
        checkPart();
    }
}

namespace
{
// Whether what a waveform is given of a clip gives, at each of these beats, exactly the time in its file that the clip plays
// there, as the editor asks it.
bool givesTheTimesPlayed (const phazite::ClipWaveformInfo& info, const phazite::ProjectContext& context, phazite::ClipID clip,
                          std::initializer_list<double> beats)
{
    REQUIRE (info.fileTimeAt != nullptr);

    for (const auto each : beats)
        if (! juce::exactlyEqual (info.fileTimeAt (beat (each)), phazite::getAudioTimeAt (context, clip, beat (each))))
            return false;

    return true;
}
} // namespace

TEST_CASE ("What a waveform draws of an audio clip: its file, where it is, how it plays it, and where the file plays along the song")
{
    Song song;
    auto& context = song.context;
    auto& model = *song.song;
    phazite::trimClipStart (context, song.audio, beat (2.0)); // it plays the file from a second in

    // A plain clip: the file as recorded, a beat of the song half a second of it; under one tempo, one tempo change, at the
    // song's start, and no ramps.
    auto info = phazite::getClipWaveformInfo (context, song.audio);
    REQUIRE (info.has_value());
    CHECK (info->file == phazite::getClipFile (model, song.audio));
    CHECK (info->file.getFileName() == juce::String ("Tone.wav"));
    CHECK (info->beats.getStart().inBeats() == doctest::Approx (2.0));
    CHECK (info->beats.getEnd().inBeats() == doctest::Approx (8.0));
    CHECK_FALSE (info->reversed);
    CHECK (info->gain == doctest::Approx (0.0f));
    CHECK (info->warpBeats.empty());
    CHECK (info->tempoChanges == std::vector<phazite::BeatPosition> { beat (0.0) });
    CHECK (info->tempoRamps.empty());
    CHECK (info->fileTimeAt (beat (2.0)) == doctest::Approx (1.0));
    CHECK (info->fileTimeAt (beat (6.0)) == doctest::Approx (3.0));
    CHECK (givesTheTimesPlayed (*info, context, song.audio, { -1.0, 0.0, 2.0, 3.3, 8.0, 12.0 }));

    // Quieter and backwards: the file still as recorded, the part it plays from its end.
    phazite::setClipGain (context, song.audio, -6.0f);
    phazite::setClipReversed (context, song.audio, true);
    info = phazite::getClipWaveformInfo (context, song.audio);
    REQUIRE (info.has_value());
    CHECK (info->file.getFileName() == juce::String ("Tone.wav"));
    CHECK (info->reversed);
    CHECK (info->gain == doctest::Approx (-6.0f));
    CHECK (info->fileTimeAt (beat (2.0)) == doctest::Approx (4.0));
    CHECK (info->fileTimeAt (beat (6.0)) == doctest::Approx (2.0));
    CHECK (givesTheTimesPlayed (*info, context, song.audio, { 0.0, 2.0, 3.3, 8.0 }));
    phazite::setClipReversed (context, song.audio, false);

    // Stretched: following the tempo from 60 BPM, a beat a second of the file; under one tempo it still plays at one ratio.
    phazite::setClipFollowsTempo (context, song.audio, true);
    phazite::setClipTempo (context, song.audio, 60.0);
    info = phazite::getClipWaveformInfo (context, song.audio);
    REQUIRE (info.has_value());
    CHECK (info->beats.getEnd().inBeats() == doctest::Approx (5.0));
    CHECK (info->fileTimeAt (beat (3.0)) == doctest::Approx (2.0));
    CHECK (givesTheTimesPlayed (*info, context, song.audio, { 0.0, 2.0, 3.5, 5.0, 9.0 }));

    // Warped: a marker moved, the audio either side of it stretched to fit; its beats named, and no tempo changes, as the clip
    // follows them.
    REQUIRE (phazite::addWarpMarker (context, song.audio, 2.0));
    phazite::moveWarpMarker (context, song.audio, 2.0, beat (4.0));
    const auto markers = phazite::getWarpMarkers (context, song.audio);
    REQUIRE_FALSE (markers.empty());
    info = phazite::getClipWaveformInfo (context, song.audio);
    REQUIRE (info.has_value());
    REQUIRE (info->warpBeats.size() == markers.size());

    for (size_t i = 0; i < markers.size(); ++i)
        CHECK (info->warpBeats[i].inBeats() == doctest::Approx (markers[i].beat.inBeats()));

    CHECK (std::find (info->warpBeats.begin(), info->warpBeats.end(), beat (4.0)) != info->warpBeats.end());
    CHECK (info->tempoChanges.empty());
    CHECK (info->fileTimeAt (beat (4.0)) == doctest::Approx (2.0));
    CHECK (givesTheTimesPlayed (*info, context, song.audio, { 2.0, 2.5, 3.0, 4.0, 4.5, 6.0 }));

    // A MIDI clip has none, and neither has nothing.
    CHECK_FALSE (phazite::getClipWaveformInfo (context, song.midi).has_value());
    CHECK_FALSE (phazite::getClipWaveformInfo (context, {}).has_value());
}

TEST_CASE ("What a waveform draws of an audio clip along the song's tempo changes and ramps, and of one whose file is missing")
{
    Song song;
    auto& context = song.context;
    auto& model = *song.song;

    // 120 BPM ramping to 60 at beat 4, then holding, and 90 at beat 6.
    const auto ramp = phazite::addTempoChange (model, beat (0.0), 120.0);
    phazite::addTempoChange (model, beat (4.0), 60.0);
    phazite::addTempoChange (model, beat (6.0), 90.0);
    phazite::setTempoCurve (model, ramp, phazite::tempoRamp);
    REQUIRE (phazite::getTempoChanges (model).size() == 3);

    // A clip that plays the song's seconds: where the tempo changes, and where it ramps; its times as the editor's.
    REQUIRE_FALSE (phazite::followsTempoChanges (model, song.audio));
    auto info = phazite::getClipWaveformInfo (context, song.audio);
    REQUIRE (info.has_value());
    CHECK (info->tempoChanges == std::vector<phazite::BeatPosition> { beat (0.0), beat (4.0), beat (6.0) });
    REQUIRE (info->tempoRamps.size() == 1);
    CHECK (info->tempoRamps[0].getStart().inBeats() == doctest::Approx (0.0));
    CHECK (info->tempoRamps[0].getEnd().inBeats() == doctest::Approx (4.0));
    CHECK (givesTheTimesPlayed (*info, context, song.audio, { 0.0, 1.0, 2.5, 4.0, 5.0, 6.0, 7.5 }));

    // One that follows them plays its file along the beats: no tempo changes to cut its waveform at.
    phazite::setClipFollowsTempo (context, song.audio, true);
    REQUIRE (phazite::followsTempoChanges (model, song.audio));
    info = phazite::getClipWaveformInfo (context, song.audio);
    REQUIRE (info.has_value());
    CHECK (info->tempoChanges.empty());
    CHECK (info->tempoRamps.empty());
    CHECK (givesTheTimesPlayed (*info, context, song.audio, { 0.0, 1.0, 2.5, 4.0, 5.0, 6.0, 7.5 }));

    // Its file gone: still the file it plays, where the clip is.
    const auto file = phazite::getClipFile (model, song.audio);
    REQUIRE (file.deleteFile());
    info = phazite::getClipWaveformInfo (context, song.audio);
    REQUIRE (info.has_value());
    CHECK (info->file == file);
    CHECK_FALSE (info->file.existsAsFile());
    CHECK (info->beats == phazite::getClipRange (model, song.audio));
    CHECK (givesTheTimesPlayed (*info, context, song.audio, { 0.0, 4.0, 7.5 }));
}

TEST_CASE ("The most of an audio clip's samples a beat plays, where it plays them fastest: what the audio clip editor zooms in to")
{
    Song s;

    // At its own speed, two beats a second: 22,050 samples a beat; nothing for a MIDI clip.
    CHECK (phazite::getMostSamplesPerBeat (s.context, s.audio) == doctest::Approx (22050.0));
    CHECK (phazite::getMostSamplesPerBeat (s.context, s.midi) == doctest::Approx (0.0));

    // Following the tempo with a warp marker at a second dragged from beat 2 to beat 1: that second plays in a beat.
    REQUIRE (phazite::addWarpMarker (s.context, s.audio, 1.0));
    phazite::moveWarpMarker (s.context, s.audio, 1.0, beat (1.0));
    CHECK (phazite::getMostSamplesPerBeat (s.context, s.audio) == doctest::Approx (44100.0).epsilon (0.001));

    // Not following it, at its own speed under a tempo that halves from beat 4: a beat there is a second of it.
    phazite::setClipFollowsTempo (s.context, s.audio, false);
    CHECK (phazite::getMostSamplesPerBeat (s.context, s.audio) == doctest::Approx (22050.0).epsilon (0.001));
    phazite::addTempoChange (*s.song, beat (4.0), 60.0);
    CHECK (phazite::getMostSamplesPerBeat (s.context, s.audio) == doctest::Approx (44100.0).epsilon (0.001));
}

TEST_CASE ("Both halves of a split clip with warp markers play one file, wherever it is split")
{
    // So that where a loop ends at the split, the one half plays on from where the other leaves off. Hits a little late, each put on its
    // sixteenth, as Quantize Audio does: at some tempos one of them falls halfway between two of the places that a file is named by.
    const phazite::test::TemporaryFolder temp;

    // By a name that no other test gives a file: the folder has the path that the one of the test before had, and the disk is asked
    // about a path once a second (getFileIdentity()), so another's would be taken for this one until that second is over.
    const auto sound = phazite::test::writeSound (temp.folder.getChildFile ("Hits to split.wav"), 12.0);

    struct Form
    {
        double tempo;
        bool isReversed;
    };

    for (const auto& form : { Form { 112.0, false }, Form { 128.0, true }, Form { 120.0, false }, Form { 174.0, true } })
    {
        CAPTURE (form.tempo);

        for (int split = 1; split < 16; ++split)
        {
            CAPTURE (split);
            const auto song = phazite::createSong (temp.folder.getChildFile ("Song.phazite"));
            phazite::setTempo (*song, form.tempo);
            phazite::ClipID clip;

            {
                const phazite::UndoStep step (*song, "Clip");
                auto made = phazite::makeAudioClip (*song, "Clip", sound, beat (0.0), { 0.0, 10.0 });
                made.track = phazite::ensureTracks (*song, 1)[0];
                clip = phazite::addClip (*song, made);
                phazite::setClipFollowsTempo (*song, clip, true);
                phazite::setClipReversed (*song, clip, form.isReversed);
                std::vector<double> hits;

                for (int i = 1; i < 60; ++i)
                    hits.push_back (i * 15.0 / form.tempo + 0.004 * (i % 3));

                const phazite::GridLines sixteenths ({ .level = 7 }, phazite::getBars (phazite::getTempoMapValue (*song)));
                phazite::quantizeClipAudio (*song, clip, hits, sixteenths, 1.0);
            }

            const auto after = phazite::splitClips (*song, { clip }, beat (split));
            REQUIRE (after.size() == 1);
            CHECK (phazite::getPlayedFile (*song, clip).getFileName() == phazite::getPlayedFile (*song, after[0]).getFileName());
        }
    }

    // Nor does a last digit tell two files apart, of the stretch (here of 90.5 BPM at 102.4) or of a place in the sound or in its
    // render, where that is halfway between two that files are named by.
    const auto song = phazite::createSong (temp.folder.getChildFile ("Song.phazite"));
    juce::StringArray names;

    for (const auto digit : { -1, 0, 1 })
    {
        const auto moved = [digit] (double place) { return digit == 0 ? place : std::nextafter (place, place + digit); };
        phazite::stretch::Settings settings;
        settings.timeRatio = moved (0.8837890625);
        settings.timeMap = { { moved (0.1234565), moved (0.2345675) }, { 10.0, 11.0 } };
        names.addIfNotAlreadyThere (phazite::getRenderFileOf (*song, "Tone", settings).getFileName());
    }

    CHECK (names.size() == 1);
}

TEST_CASE ("The most samples a beat of an audio clip plays, played backwards, and along a tempo that ramps: its fastest end")
{
    Song s;

    // Backwards, as many as forwards.
    phazite::setClipReversed (s.context, s.audio, true);
    CHECK (phazite::getMostSamplesPerBeat (s.context, s.audio) == doctest::Approx (22050.0).epsilon (0.001));
    phazite::setClipReversed (s.context, s.audio, false);

    // At its own speed under a tempo ramping from 120 BPM at the song's start to 30 at beat 40: most where the clip's audio
    // ends, its slowest tempo, as many as play in a beat there.
    phazite::setClipFollowsTempo (s.context, s.audio, false);
    phazite::addTempoChange (*s.song, beat (40.0), 30.0);
    phazite::setTempoCurve (*s.song, 0, phazite::tempoRamp);
    const auto end = s.get().content.getEnd();
    REQUIRE (end < beat (40.0));
    constexpr double step = 1.0e-4;
    const auto atEnd = (phazite::getFileTimeAt (*s.song, s.audio, end)
                        - phazite::getFileTimeAt (*s.song, s.audio, end - phazite::BeatDuration::fromBeats (step)))
                       / step * 44100.0;
    REQUIRE (atEnd > 22050.0 * 1.05);
    CHECK (phazite::getMostSamplesPerBeat (s.context, s.audio) == doctest::Approx (atEnd).epsilon (0.002));
}
