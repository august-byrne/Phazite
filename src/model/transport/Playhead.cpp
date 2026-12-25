// SPDX-License-Identifier: AGPL-3.0-or-later
#include "internal/Playhead.h"
#include "internal/Take.h"
#include "internal/Tempo.h"
#include "model/arrangement/internal/Clips.h"
#include "model/arrangement/internal/Sections.h"
#include "model/base/internal/SectionsValue.h"
#include "model/base/internal/SongOwnValue.h"
#include "model/playback/internal/PlaybackSession.h"

#include <algorithm>
#include <memory>
#include <utility>

namespace phazite
{
namespace
{
    constexpr double onSectionStart = 1.0e-3; // beats: a playhead this near a section's start is on it, as it stands on a sample
} // namespace

BeatPosition getSongEnd (const Song& song)
{
    const auto lastClipEnd = getClipsEnd (song);

    if (lastClipEnd <= BeatPosition())
        return {}; // no clips: the song ends where it starts

    // To the end of the bar the last clip ends in.
    const auto bars = getBars (song);
    const auto bar = bars.getBarAt (lastClipEnd);
    const auto start = bars.getBarStart (bar);
    return lastClipEnd.inBeats() - start.inBeats() > 1.0e-6 ? bars.getBarStart (bar + 1) : start;
}

BeatPosition getPlayStartBeat (const Song& song)
{
    return BeatPosition::fromBeats (getSongOutside (song).playStart);
}

void setPlayStart (Song& song, BeatPosition position)
{
    // The song's start isn't written (SongOwnValue.h: writeSongOwnProperties()): a project that never played from elsewhere has
    // nothing new to save. Outside the history.
    auto outside = getSongOutside (song);
    outside.playStart = std::max (0.0, position.inBeats());
    setSongOutside (song, std::move (outside));
}

void movePlayhead (Song& song, BeatPosition position)
{
    setPlayStart (song, position);

    auto* session = findPlayingSession (song);

    if (session == nullptr)
        return;

    if (! session->isRecording())
    {
        session->locate (position);
        return;
    }

    // While it records, recording goes on from there, as Ableton Live's does after a jump: what was recorded so far is kept
    // as Stop keeps it, a Record step of its own (after the drag under way, if there is one, which its Escape would otherwise
    // take back), and another take starts where the playhead lands.
    session->locateWhileRecording (position,
                                   [session] (std::unique_ptr<Take> take)
                                   {
                                       take->end();
                                       session->placeTake (std::move (take));
                                   });
}

void goToStart (Song& song)
{
    movePlayhead (song, BeatPosition());
}

void goToEnd (Song& song)
{
    movePlayhead (song, getSongEnd (song));
}

void goToNextSection (Song& song)
{
    const auto playhead = getPlayheadBeat (song) + BeatDuration::fromBeats (onSectionStart);

    for (const auto& section : getSections (song)) // by their starts
        if (section.range.getStart() > playhead)
        {
            movePlayhead (song, section.range.getStart());
            return;
        }
}

void goToPreviousSection (Song& song)
{
    constexpr double pressedAgain = 1.0; // seconds, while the song plays
    auto playhead = getPlayheadBeat (song);

    if (isSongPlaying (song))
        playhead = toBeats (song, std::max (0.0, toSeconds (song, playhead) - pressedAgain));

    playhead -= BeatDuration::fromBeats (onSectionStart);

    if (playhead <= BeatPosition())
        return; // at the song's start

    auto target = BeatPosition();

    for (const auto& section : getSections (song))
        if (section.range.getStart() < playhead)
            target = section.range.getStart();

    movePlayhead (song, target);
}

bool hasSectionsToGoTo (const Song& song)
{
    return ! getSectionsValue (song).sections.empty();
}

bool isSongPlaying (const Song& song)
{
    const auto* session = findPlayingSession (song);
    return session != nullptr && session->isPlaying();
}

BeatPosition getPlayheadBeat (const Song& song)
{
    const auto* session = findPlayingSession (song);
    return session != nullptr ? session->getPlayhead() : getPlayStartBeat (song);
}

bool isRecording (const Song& song)
{
    const auto* session = findSession (song);
    return session != nullptr && session->isRecording();
}
} // namespace phazite
