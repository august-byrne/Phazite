// SPDX-License-Identifier: AGPL-3.0-or-later
#include "internal/Recording.h"
#include "internal/AudioRecorder.h"
#include "internal/Playback.h"
#include "model/arrangement/internal/AudioClips.h"
#include "model/arrangement/internal/Clips.h"
#include "model/arrangement/internal/Tracks.h"
#include "model/base/Toggles.h"
#include "model/base/internal/SongOwnValue.h"
#include "model/commands/CommandRegistry.h"
#include "model/commands/internal/Undo.h"
#include "model/engine/internal/AudioIO.h"
#include "model/engine/internal/LiveInput.h"
#include "model/playback/internal/PlaybackSession.h"

#include <PhaziteText/model-commands.h>
#include <PhaziteText/model-transport.h>
#include <utility>
#include <vector>

namespace phazite
{
namespace words = ::phazite::text::model::transport;
namespace categories = ::phazite::text::model::commands::categories;

bool canRecord (const Song& song)
{
    const auto* session = findPlayingSession (song);
    return session != nullptr && ((getLiveMidiTrack (song).isValid() && session->recordsLiveTrack()) || session->getRecorder().canRecord());
}

bool isRecording (const Song& song)
{
    const auto* session = findSession (song);
    return session != nullptr && session->isRecording();
}

void startRecording (Song& song)
{
    if (isRecording (song) || ! canRecord (song))
        return;

    // Recording is an edit: with a version open in the song's place, the branch it starts is made first, before the take takes
    // its tracks, so that nothing pulls the song from under the take (model/versions/VersionsModel.h: openVersion()). Where it
    // can't be made, nothing records, and the versions say why.
    if (! Trial::makeWayForEdit (song))
        return;

    // Phazite's engine records what it plays (Take.h): from where playback starts, after the count-in, or from where the
    // song is if it plays already.
    auto* session = findPlayingSession (song);
    const auto playing = session->isPlaying();

    if (session->startTake() && ! playing)
    {
        session->locate (getPlayStartBeat (song));
        session->play (session->getAudioIO().isCountInOn());
    }
}

void stopRecording (Song& song)
{
    if (isRecording (song))
        stopAndReturn (song);
}

void toggleRecording (Song& song)
{
    if (isRecording (song))
        stopRecording (song);
    else
        startRecording (song);
}

bool canToggleRecording (const Song& song)
{
    return isRecording (song) || canRecord (song);
}

//==============================================================================
bool isOverdubOn (const AudioIO& audio)
{
    return audio.isOverdubOn();
}

void setOverdubOn (AudioIO& audio, bool on)
{
    audio.setOverdubOn (on);
}

void toggleOverdub (AudioIO& audio)
{
    setOverdubOn (audio, ! isOverdubOn (audio));
}

bool isRecordQuantizeOn (const AudioIO& audio)
{
    return audio.isRecordQuantizeOn();
}

void setRecordQuantizeOn (AudioIO& audio, bool on)
{
    audio.setRecordQuantizeOn (on);
}

void toggleRecordQuantize (AudioIO& audio)
{
    setRecordQuantizeOn (audio, ! isRecordQuantizeOn (audio));
}

//==============================================================================
bool isPunchOn (const Song& song)
{
    return getSongOutside (song).punch.value_or (false);
}

bool canPunch (const Song& song)
{
    return isLoopOn (song) && ! doesLoopFollowSong (song);
}

void setPunchOn (Song& song, bool on)
{
    // Like the loop's switch, not an undo step: outside the history, held once set (false too).
    auto outside = getSongOutside (song);
    outside.punch = on;
    setSongOutside (song, std::move (outside));
}

bool isPunching (const Song& song)
{
    return isPunchOn (song) && canPunch (song);
}

void togglePunch (Song& song)
{
    setPunchOn (song, ! isPunchOn (song));
}

//==============================================================================
namespace
{
    // The recorder of the selection's song, which its session owns, or nullptr.
    AudioRecorder* findRecorder (const Selection& selection)
    {
        auto* song = selection.getSong();
        auto* session = song != nullptr ? findSession (*song) : nullptr;
        return session != nullptr ? &session->getRecorder() : nullptr;
    }

    // The selected tracks with an input that can record audio, which arming arms, or are armed for it still (given notes or
    // an instrument while armed), which it disarms.
    std::vector<TrackID> getArmableTracks (const Selection& selection)
    {
        std::vector<TrackID> tracks;

        if (auto* song = selection.getSong(); song != nullptr)
            if (const auto* recorder = findRecorder (selection))
                for (const auto id : selection.getTracks())
                    if ((canRecordAudio (*song, id) || recorder->isArmed (id)) && ! getInputChannels (getTrackInput (*song, id)).empty())
                        tracks.push_back (id);

        return tracks;
    }

    // The selected audio clips with takes.
    std::vector<ClipID> getClipsWithTakes (const Selection& selection)
    {
        std::vector<ClipID> clips;

        if (auto* song = selection.getSong())
            for (const auto clip : getSelectedClips (selection))
                if (getClipTakeCount (*song, clip) > 1)
                    clips.push_back (clip);

        return clips;
    }
} // namespace

bool canArmSelectedTracks (const Selection& selection)
{
    return ! getArmableTracks (selection).empty();
}

bool areSelectedTracksArmed (const Selection& selection)
{
    const auto tracks = getArmableTracks (selection);
    const auto* recorder = findRecorder (selection);
    return recorder != nullptr && areAllOn (tracks, [recorder] (TrackID track) { return recorder->isArmed (track); });
}

void toggleArmSelectedTracks (const Selection& selection)
{
    if (auto* recorder = findRecorder (selection))
        toggleAll (
            getArmableTracks (selection), [recorder] (TrackID track) { return recorder->isArmed (track); },
            [recorder, &selection] (TrackID track, bool on)
            {
                if (! on || canRecordAudio (*selection.getSong(), track)) // none armed that can't record
                    recorder->setArmed (track, on);
            });
}

bool canStepTakes (const Selection& selection)
{
    return ! getClipsWithTakes (selection).empty();
}

void stepTakes (const Selection& selection, int direction)
{
    // The takes lie one after another in the clip's file, each as long as the range they were recorded round.
    if (auto* song = selection.getSong())
        for (const auto clip : getClipsWithTakes (selection))
            playTake (*song, clip, juce::jlimit (1, getClipTakeCount (*song, clip), getClipTake (*song, clip) + direction));
}

//==============================================================================
void addRecordingCommands (CommandRegistry& registry, Selection& selection, AudioIO& audio)
{
    registry.add ({ .id = "transport.record",
                    .name = words::commands::transport::record::name,
                    .category = categories::transport,
                    .description = words::commands::transport::record::description,
                    .synonyms = phazite::splitSynonyms (words::commands::transport::record::synonyms),
                    .perform = withSong (selection, toggleRecording),
                    .isEnabled = ifSong (selection, canToggleRecording),
                    .isTicked = ifSong (selection, isRecording) });

    registry.add ({ .id = "transport.overdub",
                    .name = words::commands::transport::overdub::name,
                    .category = categories::transport,
                    .description = words::commands::transport::overdub::description,
                    .synonyms = phazite::splitSynonyms (words::commands::transport::overdub::synonyms),
                    .perform = [&audio] { toggleOverdub (audio); },
                    .isTicked = [&audio] { return isOverdubOn (audio); } });

    registry.add ({ .id = "transport.quantizeRecordings",
                    .name = words::commands::transport::quantizeRecordings::name,
                    .category = categories::transport,
                    .description = words::commands::transport::quantizeRecordings::description,
                    .synonyms = phazite::splitSynonyms (words::commands::transport::quantizeRecordings::synonyms),
                    .perform = [&audio] { toggleRecordQuantize (audio); },
                    .isTicked = [&audio] { return isRecordQuantizeOn (audio); } });

    registry.add ({ .id = "transport.punch",
                    .name = words::commands::transport::punch::name,
                    .category = categories::transport,
                    .description = words::commands::transport::punch::description,
                    .synonyms = phazite::splitSynonyms (words::commands::transport::punch::synonyms),
                    .perform = withSong (selection, togglePunch),
                    .isEnabled = ifSong (selection, canPunch),
                    .isTicked = ifSong (selection, isPunching) });

    registry.add ({ .id = "track.arm",
                    .name = words::commands::track::arm::name,
                    .category = categories::track,
                    .description = words::commands::track::arm::description,
                    .synonyms = phazite::splitSynonyms (words::commands::track::arm::synonyms),
                    .perform = [&selection] { toggleArmSelectedTracks (selection); },
                    .isEnabled = [&selection] { return canArmSelectedTracks (selection); },
                    .isTicked = [&selection] { return areSelectedTracksArmed (selection); } });

    registry.add ({ .id = "clip.previousTake",
                    .name = words::commands::clip::previousTake::name,
                    .category = categories::clip,
                    .description = words::commands::clip::previousTake::description,
                    .synonyms = phazite::splitSynonyms (words::commands::clip::previousTake::synonyms),
                    .perform = [&selection] { stepTakes (selection, -1); },
                    .isEnabled = [&selection] { return canStepTakes (selection); },
                    .undoTarget = undoTargetOf (selection) });

    registry.add ({ .id = "clip.nextTake",
                    .name = words::commands::clip::nextTake::name,
                    .category = categories::clip,
                    .description = words::commands::clip::nextTake::description,
                    .synonyms = phazite::splitSynonyms (words::commands::clip::nextTake::synonyms),
                    .perform = [&selection] { stepTakes (selection, 1); },
                    .isEnabled = [&selection] { return canStepTakes (selection); },
                    .undoTarget = undoTargetOf (selection) });
}
} // namespace phazite
