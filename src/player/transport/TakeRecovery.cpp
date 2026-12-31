// SPDX-License-Identifier: AGPL-3.0-or-later
#include "internal/TakeRecovery.h"
#include "internal/AudioRecorder.h"
#include "internal/Take.h"
#include "internal/TakeJournal.h"
#include "model/arrangement/internal/AudioClips.h"
#include "model/arrangement/internal/Clips.h"
#include "model/arrangement/internal/Tracks.h"
#include "model/base/Song.h"
#include "model/base/internal/Schema.h"
#include "model/commands/internal/Undo.h"
#include "model/project/internal/Project.h"
#include "model/project/internal/SongLoader.h"
#include "player/playback/internal/PlaybackSession.h"

#include <PhaziteText/player-playback.h>
#include <algorithm>
#include <map>
#include <memory>
#include <optional>
#include <utility>

namespace phazite
{
namespace
{
    // A take that a crash left, to be put back: its journal, and the file that holds it; how many frames of sound each of its
    // inputs' files plays, 0 for one that can't be used; and whether one of those had sound that is lost.
    struct LeftTake
    {
        juce::File file;
        TakeJournal journal;
        std::vector<std::int64_t> frames;
        bool lostSound = false;
    };

    // The tracks a take recorded onto, by the names they had: live MIDI's only where something was played on it.
    void addTrackNames (const TakeJournal& take, juce::StringArray& names)
    {
        if (take.midi.has_value() && ! take.played.empty())
            names.addIfNotAlreadyThere (take.midi->name);

        for (const auto& input : take.inputs)
            names.addIfNotAlreadyThere (input.track.name);
    }

    // Whether the song that was opened has a take's clips, or had them and the user took them out (TakeRecovery.h). One that
    // was set aside is in none of the songs its clips were made in, so that for it their count of IDs says nothing.
    bool hasTake (const std::vector<juce::File>& played, const juce::File& recordings, const TakeJournal& take,
                  std::uint64_t idCountAsOpened)
    {
        return (! take.isSetAside && take.placed.has_value() && idCountAsOpened > *take.placed)
               || std::any_of (take.inputs.begin(), take.inputs.end(), [&] (const TakeJournal::Input& input)
                               { return std::find (played.begin(), played.end(), recordings.getChildFile (input.file)) != played.end(); });
    }

    // What is left to do with the journal of a take that can't be put back as things are, tried until it returns that it is
    // done (TakeJournals::keepTrying()): it says that its take had to wait, or goes, where it couldn't be read before and the
    // song that opened, whose clips played these files, has the take after all.
    struct WaitingJournal
    {
        juce::File file;
        std::vector<juce::File> played;
        juce::File recordings;
        std::uint64_t idCountAsOpened = 0;
        std::optional<TakeJournal> take {}; // once it could be read

        bool operator()()
        {
            if (! file.existsAsFile())
                return true; // the song has another file since, and what it left behind went

            if (! take.has_value())
                take = readTakeJournal (file);

            if (! take.has_value())
                return false;

            if (hasTake (played, recordings, *take, idCountAsOpened))
                return file.deleteFile();

            return ! take->start.has_value() || take->isSetAside || addToJournal (file, *take, TakeFate::waits, idCountAsOpened);
        }
    };

    // What is left of a take that hadn't started as far as it had written down: files that hold nothing (the count-in), which
    // go, and its journal with them. A file with more sound than a start takes to be written down within (the window stood
    // still meanwhile) stays, and its track is named, once. All of it stays for the next time while a file is held.
    void clearUnstarted (const juce::File& recordings, const juce::File& file, TakeJournal& take, juce::StringArray& lostSound)
    {
        juce::StringArray tracks;

        for (const auto& input : take.inputs)
        {
            const auto soundFile = recordings.getChildFile (input.file);
            const auto sound = mendWavFile (soundFile);

            if (sound.state == TakeSound::State::held)
                return;

            if (sound == TakeSound { TakeSound::State::plays, 0 })
                soundFile.deleteFile();
            else if ((double) sound.frames >= take.rate)
                tracks.addIfNotAlreadyThere (input.track.name);
        }

        if (tracks.isEmpty())
            file.deleteFile();
        else if (addToJournal (file, take, TakeFate::setAside))
            lostSound.mergeArray (tracks);
    }

    // Has each of a take's sound files play all it holds (mendWavFile()), and says how much that is; false where one is held.
    // One that holds nothing goes, unless the take had got so far that there was sound to hold: that is lost, as it is where a
    // file is none that a take writes, and its track is named.
    bool findSounds (const juce::File& recordings, LeftTake& take, juce::StringArray& lostSound)
    {
        juce::StringArray tracks;

        for (const auto& input : take.journal.inputs)
        {
            const auto file = recordings.getChildFile (input.file);
            const auto sound = mendWavFile (file);
            const auto isEmpty = sound == TakeSound { TakeSound::State::plays, 0 };

            if (sound.state == TakeSound::State::held)
                return false;

            if (sound.state == TakeSound::State::unreadable || (isEmpty && take.journal.length > 0))
                tracks.addIfNotAlreadyThere (input.track.name);
            else if (isEmpty)
                file.deleteFile();

            take.frames.push_back (sound.frames);
        }

        take.lostSound = ! tracks.isEmpty();
        lostSound.mergeArray (tracks);
        return true;
    }

    // Whether a take isn't to be put back: one that was set aside before; one that never started, whose files go; and one that
    // was tried too often, which is set aside now.
    bool leaveOut (const juce::File& recordings, const juce::File& file, TakeJournal& take, RecoveredTakes& recovered)
    {
        if (take.isSetAside)
            return true;

        if (! take.start.has_value())
        {
            clearUnstarted (recordings, file, take, recovered.lostSound);
            return true;
        }

        if (take.tries < mostRecoveries)
            return false;

        addToJournal (file, take, TakeFate::setAside);
        addTrackNames (take, take.inputs.empty() ? recovered.notesSetAside : recovered.setAside);
        return true;
    }

    // Those to put back, in the order they were recorded, and what is to be said of the others. The journals of those the song
    // has go; those of the others stay: a take set aside, and one that waits for the next opening.
    std::vector<LeftTake> findTakesLeft (PlaybackSession& session, std::uint64_t idCountAsOpened, RecoveredTakes& recovered)
    {
        const auto& song = session.getSong();
        std::vector<LeftTake> left;
        std::vector<juce::File> played;
        const auto files = Project::findTakeJournals (song.getFile());
        const auto recordings = getRecordingsFolder (song);

        if (files.empty())
            return left;

        for (const auto clip : getAudioClips (song))
            played.push_back (getClipFile (song, clip));

        const auto wait = [&] (const juce::File& file, std::optional<TakeJournal> journal)
        {
            recovered.isOneWaiting = true;
            recovered.journalsLeft.push_back (file);
            session.getJournals().keepTrying (WaitingJournal { file, played, recordings, idCountAsOpened, std::move (journal) });
        };

        for (const auto& file : files)
        {
            auto journal = readTakeJournal (file);

            if (! journal.has_value())
            {
                wait (file, {});
                continue;
            }

            LeftTake take { file, std::move (*journal), {} };

            if (hasTake (played, recordings, take.journal, idCountAsOpened))
            {
                file.deleteFile();
                continue;
            }

            if (leaveOut (recordings, file, take.journal, recovered))
            {
                if (file.existsAsFile())
                    recovered.journalsLeft.push_back (file);

                continue;
            }

            // Before any of it is touched, so that a take that stops Phazite each time isn't tried for ever: one whose try
            // can't be written down waits too.
            if (! addToJournal (file, take.journal, TakeFate::tried) || ! findSounds (recordings, take, recovered.lostSound))
            {
                wait (file, std::move (take.journal));
                continue;
            }

            left.push_back (std::move (take));
        }

        std::stable_sort (left.begin(), left.end(), [] (const LeftTake& a, const LeftTake& b) { return a.journal.made < b.journal.made; });
        return left;
    }

    // The count of IDs of the song's autosave, which the user may open the next time; 0 for none.
    std::uint64_t getIDCountOfAutosave (const juce::File& projectFile)
    {
        juce::String whyNot;
        const auto autosave = readSongFile (Project::getAutosaveFile (projectFile), whyNot);
        return autosave.has_value() ? autosave->nextID : 0;
    }
} // namespace

RecoveredTakes recoverTakes (PlaybackSession& session, std::uint64_t idCountAsOpened)
{
    auto& song = session.getSong();
    RecoveredTakes recovered;
    auto left = findTakesLeft (session, idCountAsOpened, recovered);

    if (left.empty())
        return recovered;

    const auto autosaved = getIDCountOfAutosave (song.getFile());
    const UndoStep step (song, ::phazite::text::player::playback::steps::record);

    // The track a recorded one's takes go on: that one, where the song that opened had it (and the one that opened as the take
    // had to wait: TakeJournal::waitedFrom) and it holds what is to go on it; else a new one, the same for every take of it.
    std::map<std::pair<TrackID, std::optional<std::uint64_t>>, TrackID> made;
    const auto findTrack = [&] (const TakeJournal& take, const TakeJournal::Track& recorded, bool midi)
    {
        const auto idsThere = std::min (idCountAsOpened, take.waitedFrom.value_or (idCountAsOpened));
        const auto isThere = recorded.id.getRaw() < idsThere && getTrackKind (song, recorded.id) == TrackValue::Kind::track;
        auto track = recorded.id;

        // Notes that a track can't hold any more, as it holds audio, go on another; audio does so by itself (placeTake()).
        if (! isThere || (midi && ! canTrackHold (song, track, true)))
        {
            auto& another = made[{ recorded.id, take.waitedFrom }];

            if (! another.isValid())
            {
                another = insertTrack (song, {}, nullptr);
                setTrackName (song, another, recorded.name);
            }

            track = another;
        }

        return track;
    };

    std::unique_ptr<Take> before; // which a take that went on after a jump goes on from

    for (auto& [file, journal, frames, lostSound] : left)
    {
        auto take =
            Take::recover (session, file, journal, frames, [&findTrack, &from = journal] (const TakeJournal::Track& recorded, bool midi)
                           { return findTrack (from, recorded, midi); });

        if (take == nullptr)
        {
            // It had recorded nothing; or nothing that can be used, which is said once.
            if (lostSound && addToJournal (file, journal, TakeFate::setAside))
                recovered.journalsLeft.push_back (file);
            else
                file.deleteFile();

            continue;
        }

        if (before != nullptr && journal.afterJump)
            take->followOn (*before);

        // What is saved with the take from now on has to count further than what was saved without it, which may be opened the
        // next time: all of that is from before its clips were first made, which its journal goes on saying; or, where they
        // never were, or it had to wait since, up to the autosave, which the user may have left unopened.
        if (const auto least = journal.placed.value_or (autosaved); least > song.getIDCount())
            countIDsFrom (song, least);

        take->place();

        for (const auto track : take->getTracksPlaced())
            recovered.tracks.addIfNotAlreadyThere (getTrackName (song, track));

        before = std::move (take);
    }

    return recovered;
}

std::vector<juce::File> findFilesOfJournals (const Song& song)
{
    std::vector<juce::File> files;

    for (const auto& journalFile : Project::findTakeJournals (song.getFile()))
        if (const auto journal = readTakeJournal (journalFile))
            for (const auto& input : journal->inputs)
                if (const auto file = getRecordingsFolder (song).getChildFile (input.file);
                    journal->start.has_value() || mendWavFile (file).frames == 0)
                    files.push_back (file);

    return files;
}
} // namespace phazite
