// SPDX-License-Identifier: AGPL-3.0-or-later
#include "internal/Recording.h"
#include "internal/AudioRecorder.h"
#include "internal/Playback.h"
#include "internal/Take.h"
#include "model/arrangement/internal/ClipTakes.h"
#include "model/arrangement/internal/Tracks.h"
#include "model/base/Toggles.h"
#include "model/commands/CommandRegistry.h"
#include "model/commands/internal/Undo.h"
#include "model/transport/internal/LiveTrack.h"
#include "model/transport/internal/Loop.h"
#include "model/transport/internal/Playhead.h"
#include "model/transport/internal/Tempo.h"
#include "player/engine/internal/AudioIO.h"
#include "player/playback/internal/PlaybackSession.h"

#include <PhaziteText/model-commands.h>
#include <PhaziteText/player-transport.h>
#include <vector>

namespace phazite
{
namespace words = ::phazite::text::player::transport;
namespace categories = ::phazite::text::model::commands::categories;

bool canRecord (const Song& song)
{
    const auto* session = findPlayingSession (song);
    return session != nullptr && ((getLiveMidiTrack (song).isValid() && session->recordsLiveTrack()) || session->getRecorder().canRecord());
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

    if (session->isPlaying())
    {
        session->startTake();
        return;
    }

    auto& audio = session->getAudioIO();

    if (const auto from = findRecordFrom (song, audio, getPlayStartBeat (song)); session->startTake (from))
    {
        session->locate (from.plays);
        session->play (audio.isCountInOn());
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

void recordAgain (Song& song)
{
    if (! canRecordAgain (song))
        return;

    auto* session = findPlayingSession (song);
    auto& audio = session->getAudioIO();

    if (! session->startTakeAgain (findRecordFrom (song, audio, session->getTake()->getBeginning()), audio.isCountInOn()))
        stopAndReturn (song);
}

bool canRecordAgain (const Song& song)
{
    return isRecording (song) && canRecord (song);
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

bool isPreRollOn (const AudioIO& audio)
{
    return audio.isPreRollOn();
}

void setPreRollOn (AudioIO& audio, bool on)
{
    audio.setPreRollOn (on);
}

void togglePreRoll (AudioIO& audio)
{
    setPreRollOn (audio, ! isPreRollOn (audio));
}

RecordFrom findRecordFrom (const Song& song, const AudioIO& audio, BeatPosition begins)
{
    if (! isPreRollOn (audio))
        return { begins, begins };

    const auto bars = getBars (song);
    const auto rollInto = [&bars] (BeatPosition beat)
    { return BeatPosition::max (BeatPosition(), bars.getPlaceAfter (beat, -(double) preRollBars)); };

    if (isPunching (song))
        return { begins, BeatPosition::min (begins, rollInto (getLoopBeats (song).getStart())) };

    if (isLoopOn (song) && ! doesLoopFollowSong (song)) // as a take loops (Take::start())
    {
        const auto range = getLoopBeats (song);

        if (begins >= range.getEnd())
            begins = range.getStart();

        if (begins > range.getStart())
            return { begins, rollInto (begins), BeatPosition::max (rollInto (begins), range.getStart()) };
    }

    return { begins, rollInto (begins), begins };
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

    // Over plug-in windows too, as Stop: a take goes wrong while the player looks at an amp's.
    registry.add ({ .id = "transport.recordAgain",
                    .name = words::commands::transport::recordAgain::name,
                    .category = categories::transport,
                    .description = words::commands::transport::recordAgain::description,
                    .synonyms = phazite::splitSynonyms (words::commands::transport::recordAgain::synonyms),
                    .perform = withSong (selection, recordAgain),
                    .isEnabled = ifSong (selection, canRecordAgain),
                    .overPlugins = true });

    registry.add ({ .id = "transport.preRoll",
                    .name = words::commands::transport::preRoll::name,
                    .category = categories::transport,
                    .description = words::commands::transport::preRoll::description,
                    .synonyms = phazite::splitSynonyms (words::commands::transport::preRoll::synonyms),
                    .perform = [&audio] { togglePreRoll (audio); },
                    .isTicked = [&audio] { return isPreRollOn (audio); } });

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
