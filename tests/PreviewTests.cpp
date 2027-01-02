// SPDX-License-Identifier: AGPL-3.0-or-later
// The browser's previews (src/player/engine/Preview.h) and the files they play, which a preview lets go of once it is over:
// on Windows no folder moves while one of its files is open, and a sound pack is replaced and removed by moving its folder.
#include "RealTimePlayback.h"
#include "TestEngine.h"
#include "TestHelpers.h"
#include "UiTestHelpers.h"
#include "engine/audio/AudioFile.h"
#include "player/engine/Preview.h"
#include "player/engine/internal/EngineContext.h"
#include "player/engine/internal/Preview.h"
#include "player/playback/internal/PlaybackHost.h"
#include "song/project/ProjectContext.h"
#include "song/project/internal/Project.h"
#include "song/project/internal/ProjectContext.h"

#include <memory>

namespace
{
phazite::engine::Engine& getPreviews()
{
    return phazite::getPlaybackHost (phazite::test::getEngineContext()).getPreviewEngine();
}

// The file the previews' plan reads, which only the plan keeps.
std::weak_ptr<phazite::engine::AudioFile> getFilePlayed()
{
    const auto* plan = getPreviews().getPlan();
    REQUIRE (plan != nullptr);
    REQUIRE_FALSE (plan->strips.empty());
    REQUIRE (plan->strips.front().audio.size() == 1);
    return plan->strips.front().audio.front().file;
}

// Whether the folder moves, and comes back: on Windows, once none of its files is open. Waited for, as the thread that reads
// the previews' files may close one a moment after the plan let go of it.
bool canMove (const juce::File& folder)
{
    const auto away = folder.getSiblingFile (folder.getFileName() + " (away)");
    const auto moves = [] (const juce::File& from, const juce::File& to)
    { return phazite::test::runTimersUntil ([&] { return from.moveFileTo (to); }); };
    return moves (folder, away) && moves (away, folder);
}

// A MIDI file of one note, which previews over a bar, over and over.
void writeMidiNote (const juce::File& file)
{
    juce::MidiMessageSequence notes;
    notes.addEvent (juce::MidiMessage::noteOn (1, 60, 0.8f), 0.0);
    notes.addEvent (juce::MidiMessage::noteOff (1, 60), 960.0);
    juce::MidiFile midi;
    midi.setTicksPerQuarterNote (960);
    midi.addTrack (notes);
    juce::FileOutputStream out (file);
    REQUIRE (out.openedOk());
    REQUIRE (midi.writeTo (out));
}
} // namespace

TEST_CASE ("A preview lets go of its file once its sound has ended, was stopped, or gave way to another that still plays")
{
    // On a device that plays all the while, as the app's does: what the audio thread may still be playing isn't let go of.
    const phazite::test::RealTimePlayback device;
    phazite::test::TemporaryFolder temp;
    const auto pack = temp.folder.getChildFile ("Pack"), own = temp.folder.getChildFile ("Own");
    const auto kick = pack.getChildFile ("Kick.wav"), loop = pack.getChildFile ("Break 120 BPM.wav"),
               notes = own.getChildFile ("Notes.mid");
    phazite::test::writeSound (kick, 0.1);
    phazite::test::writeSound (loop, 4.0);
    REQUIRE (own.createDirectory());
    writeMidiNote (notes);

    const phazite::Song::Ptr song = phazite::createSong();
    phazite::ProjectContext context (phazite::test::getEngineContext());
    setSong (context, song.get());
    const auto previewer = phazite::createPreviewer (phazite::test::getEngineContext());
    const auto waitUntilLetGo = [] (const std::weak_ptr<phazite::engine::AudioFile>& file)
    { return phazite::test::runTimersUntil ([&file] { return file.expired(); }); };

    // A one-shot, heard to its end.
    REQUIRE (previewer->play (kick, context));
    auto file = getFilePlayed();
    CHECK_FALSE (file.expired());
    CHECK (waitUntilLetGo (file));
    CHECK_FALSE (previewer->isPlaying());
    CHECK (canMove (pack));

    // A loop in time with the song, stopped while it plays; and one stopped before it has begun.
    REQUIRE (previewer->play (loop, context));
    REQUIRE (previewer->isInTime());
    REQUIRE (phazite::test::runTimersUntil ([] { return getPreviews().isPlaying(); }));
    file = getFilePlayed();
    previewer->stop();
    CHECK (waitUntilLetGo (file));
    CHECK (canMove (pack));

    REQUIRE (previewer->play (loop, context));
    file = getFilePlayed();
    previewer->stop();
    CHECK (waitUntilLetGo (file));
    CHECK (canMove (pack));

    // A one-shot that gives way to a MIDI file, which plays on over and over.
    REQUIRE (previewer->play (kick, context));
    file = getFilePlayed();
    REQUIRE (previewer->play (notes, context));
    CHECK (waitUntilLetGo (file));
    CHECK (previewer->isPlaying());
    CHECK (previewer->getFile() == notes);
    CHECK (canMove (pack));

    // Stopped, the MIDI file's notes ring out: what plays them stays until the next sound.
    previewer->stop();
    REQUIRE (previewer->play (kick, context));
    CHECK (waitUntilLetGo (getFilePlayed()));
}
