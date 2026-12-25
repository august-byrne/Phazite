// SPDX-License-Identifier: AGPL-3.0-or-later
#include "internal/Playback.h"
#include "internal/Recording.h"
#include "internal/Take.h"
#include "internal/Tempo.h"
#include "model/arrangement/internal/AudioClips.h"
#include "model/arrangement/internal/Clips.h"
#include "model/arrangement/internal/Sections.h"
#include "model/arrangement/internal/Tracks.h"
#include "model/base/internal/Schema.h"
#include "model/base/internal/SectionsValue.h"
#include "model/base/internal/SongOwnValue.h"
#include "model/commands/CommandRegistry.h"
#include "model/commands/internal/Undo.h"
#include "model/playback/internal/PlaybackHost.h"
#include "model/playback/internal/PlaybackSession.h"

#include <PhaziteText/model-commands.h>
#include <PhaziteText/model-transport.h>
#include <algorithm>
#include <utility>

namespace phazite
{
namespace words = ::phazite::text::model::transport;
namespace categories = ::phazite::text::model::commands::categories;

namespace
{
    // Whether the loop follows the song, held only once it changed, so a project that never looped anything else has nothing
    // new to save (SongOwnValue.h: SongOutside::loopFollowsSong).
    void setLoopFollowsSong (SongOutside& outside, bool follows)
    {
        if (outside.loopFollowsSong.value_or (true) != follows)
            outside.loopFollowsSong = follows;
    }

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

BeatRange getSongLoopBeats (const Song& song)
{
    // At least a bar long: a song without clips loops its first bar.
    const auto bars = getBars (song);
    const auto firstBarEnd = bars.getBarStart (bars.getBarAt (BeatPosition()) + 1);
    return { BeatPosition(), BeatPosition::max (getSongEnd (song), firstBarEnd) };
}

bool doesLoopFollowSong (const Song& song)
{
    return getSongOutside (song).loopFollowsSong.value_or (true);
}

void loopSong (Song& song)
{
    // How the song plays, not an undo step: outside the history.
    auto outside = getSongOutside (song);
    setLoopFollowsSong (outside, true);
    outside.loopStart.reset();
    outside.loopEnd.reset();
    outside.loop = true;
    setSongOutside (song, std::move (outside));
}

void loopBeats (Song& song, BeatRange range)
{
    // Its ends within the song's most beats, as their descriptions bound them (Schema.h: loopStart, loopEnd); nothing where
    // that leaves no range.
    const auto start = juce::jlimit (0.0, schema::maxBeats, range.getStart().inBeats());
    const auto end = juce::jlimit (0.0, schema::maxBeats, range.getEnd().inBeats());

    if (range.isEmpty() || ! (end > start))
        return;

    auto outside = getSongOutside (song);
    setLoopFollowsSong (outside, false);
    outside.loopStart = start;
    outside.loopEnd = end;
    outside.loop = true;
    setSongOutside (song, std::move (outside));
}

BeatRange getLoopBeats (const Song& song)
{
    const auto outside = getSongOutside (song);

    if (outside.loopFollowsSong.value_or (true) || ! outside.loopStart.has_value() || ! outside.loopEnd.has_value())
        return getSongLoopBeats (song);

    return { BeatPosition::fromBeats (*outside.loopStart), BeatPosition::fromBeats (*outside.loopEnd) };
}

std::optional<BeatRange> getLoop (const Song& song)
{
    return isLoopOn (song) ? std::optional (getLoopBeats (song)) : std::nullopt;
}

std::optional<BeatRange> getLoopSetAside (const Song& song)
{
    return isLoopOn (song) || doesLoopFollowSong (song) ? std::nullopt : std::optional (getLoopBeats (song));
}

std::optional<std::pair<double, double>> getLoopBeatRange (const Song& song)
{
    if (! isLoopOn (song))
        return {};

    const auto beats = getLoopBeats (song);
    return std::pair { beats.getStart().inBeats(), beats.getEnd().inBeats() };
}

void loopBeatRange (Song& song, double startBeat, double endBeat)
{
    if (endBeat > startBeat)
        loopBeats (song, { BeatPosition::fromBeats (std::max (0.0, startBeat)), BeatPosition::fromBeats (endBeat) });
}

bool isLoopOn (const Song& song)
{
    return getSongOutside (song).loop;
}

void toggleLoop (Song& song)
{
    auto outside = getSongOutside (song);
    outside.loop = ! outside.loop;
    setSongOutside (song, std::move (outside));
}

bool isLoopingSong (const Song& song)
{
    return isLoopOn (song) && doesLoopFollowSong (song);
}

void loopSelection (Song& song, const RangeSelection& range)
{
    if (range.isEmpty())
    {
        loopSong (song);
        return;
    }

    loopBeats (song, range.getRange());
    startAtLoop (song);
}

void loopSections (Song& song, const std::vector<Section>& sections)
{
    if (sections.empty())
        return;

    loopBeats (song, getSectionsRange (sections));
    startAtLoop (song);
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

bool startAtLoop (Song& song)
{
    const auto loop = getLoop (song);

    if (! loop.has_value() || doesLoopFollowSong (song) || isSongPlaying (song) || (isPunchOn (song) && canPunch (song)))
        return false;

    movePlayhead (song, loop->getStart());
    return true;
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

void stopPlaying (Song& song)
{
    auto* session = findPlayingSession (song);

    if (session == nullptr)
        return;

    auto take = session->releaseTake();
    session->stop();

    // A take recorded through Phazite's engine (Take.h), ended at once; its clips are a Record step of their own, after the
    // drag under way if there is one (a stop by a key during a drag, or by itself: a write that failed, the audio device
    // starting again), which its Escape would otherwise take back.
    if (take != nullptr)
    {
        take->end();
        session->placeTake (std::move (take));
    }
}

void playOrStop (Song& song)
{
    if (isSongPlaying (song))
    {
        stopAndReturn (song);
    }
    else if (auto* session = findPlayingSession (song))
    {
        session->locate (getPlayStartBeat (song));
        session->play();
    }
}

void playOrPause (Song& song)
{
    if (isSongPlaying (song))
        stopPlaying (song);
    else if (auto* session = findPlayingSession (song))
        session->play();
}

void stopAndReturn (Song& song)
{
    stopPlaying (song);

    // What rings on after the stop rings on as it was where the song stopped (its automation stays there) until it plays
    // again or the playhead is put elsewhere.
    if (auto* session = findPlayingSession (song))
        session->returnTo (getPlayStartBeat (song));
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

BeatPosition getHeardPlayheadBeat (const Song& song, double milliseconds)
{
    const auto* session = findPlayingSession (song);
    return session != nullptr ? session->getHeardPlayhead (milliseconds) : getPlayStartBeat (song);
}

bool isLowLatencyOn (const PlaybackHost& host)
{
    return host.isLowLatency();
}

void toggleLowLatency (PlaybackHost& host)
{
    host.setLowLatency (! host.isLowLatency());
}

//==============================================================================
void addTransportCommands (CommandRegistry& registry, Selection& selection, PlaybackHost& host)
{
    const auto hasSong = [&selection] { return selection.getSong() != nullptr; };

    // As in FL Studio and Ableton Live, stopping goes back to where playback started, so that a part can be heard
    // again and again while it is tweaked; Play / Pause goes on from where it stopped. Both work over plug-in windows.
    registry.add ({ .id = "transport.playStop",
                    .name = words::commands::transport::playStop::name,
                    .category = categories::transport,
                    .description = words::commands::transport::playStop::description,
                    .synonyms = phazite::splitSynonyms (words::commands::transport::playStop::synonyms),
                    .perform = withSong (selection, playOrStop),
                    .isEnabled = hasSong,
                    .overPlugins = true });

    registry.add ({ .id = "transport.playPause",
                    .name = words::commands::transport::playPause::name,
                    .category = categories::transport,
                    .description = words::commands::transport::playPause::description,
                    .synonyms = phazite::splitSynonyms (words::commands::transport::playPause::synonyms),
                    .perform = withSong (selection, playOrPause),
                    .isEnabled = hasSong,
                    .overPlugins = true });

    registry.add ({ .id = "transport.goToStart",
                    .name = words::commands::transport::goToStart::name,
                    .category = categories::transport,
                    .description = words::commands::transport::goToStart::description,
                    .synonyms = phazite::splitSynonyms (words::commands::transport::goToStart::synonyms),
                    .perform = withSong (selection, goToStart),
                    .isEnabled = hasSong,
                    .movesPlayhead = true });

    registry.add ({ .id = "transport.goToEnd",
                    .name = words::commands::transport::goToEnd::name,
                    .category = categories::transport,
                    .description = words::commands::transport::goToEnd::description,
                    .synonyms = phazite::splitSynonyms (words::commands::transport::goToEnd::synonyms),
                    .perform = withSong (selection, goToEnd),
                    .isEnabled = hasSong,
                    .movesPlayhead = true });

    registry.add ({ .id = "transport.previousSection",
                    .name = words::commands::transport::previousSection::name,
                    .category = categories::transport,
                    .description = words::commands::transport::previousSection::description,
                    .synonyms = phazite::splitSynonyms (words::commands::transport::previousSection::synonyms),
                    .perform = withSong (selection, goToPreviousSection),
                    .isEnabled = ifSong (selection, hasSectionsToGoTo),
                    .movesPlayhead = true });

    registry.add ({ .id = "transport.nextSection",
                    .name = words::commands::transport::nextSection::name,
                    .category = categories::transport,
                    .description = words::commands::transport::nextSection::description,
                    .synonyms = phazite::splitSynonyms (words::commands::transport::nextSection::synonyms),
                    .perform = withSong (selection, goToNextSection),
                    .isEnabled = ifSong (selection, hasSectionsToGoTo),
                    .movesPlayhead = true });

    // As Cubase's Constrain Delay Compensation and Studio One's Low Latency Monitoring do (docs/design.md, section 20).
    registry.add ({ .id = "transport.lowLatency",
                    .name = words::commands::transport::lowLatency::name,
                    .category = categories::transport,
                    .description = words::commands::transport::lowLatency::description,
                    .synonyms = phazite::splitSynonyms (words::commands::transport::lowLatency::synonyms),
                    .perform = [&host] { toggleLowLatency (host); },
                    .isEnabled = hasSong,
                    .isTicked = [&host] { return isLowLatencyOn (host); } });
}

void addLoopCommands (CommandRegistry& registry, Selection& selection, RangeSelection& range)
{
    const auto hasSong = [&selection] { return selection.getSong() != nullptr; };

    registry.add ({ .id = "transport.loop",
                    .name = words::commands::transport::loop::name,
                    .category = categories::transport,
                    .description = words::commands::transport::loop::description,
                    .synonyms = phazite::splitSynonyms (words::commands::transport::loop::synonyms),
                    .perform = withSong (selection, toggleLoop),
                    .isEnabled = hasSong,
                    .isTicked = ifSong (selection, isLoopOn) });

    registry.add ({ .id = "transport.loopSelection",
                    .name = words::commands::transport::loopSelection::name,
                    .category = categories::transport,
                    .description = words::commands::transport::loopSelection::description,
                    .synonyms = phazite::splitSynonyms (words::commands::transport::loopSelection::synonyms),
                    .perform = withSong (selection, [&range] (Song& song) { loopSelection (song, range); }),
                    .isEnabled = hasSong });

    registry.add ({ .id = "section.loop",
                    .name = words::commands::section::loop::name,
                    .category = categories::section,
                    .description = words::commands::section::loop::description,
                    .synonyms = phazite::splitSynonyms (words::commands::section::loop::synonyms),
                    .perform = withSong (selection, [&selection] (Song& song) { loopSections (song, getSelectedSections (selection)); }),
                    .isEnabled = [&selection] { return hasSelectedSections (selection); } });

    registry.add ({ .id = "transport.loopSong",
                    .name = words::commands::transport::loopSong::name,
                    .category = categories::transport,
                    .description = words::commands::transport::loopSong::description,
                    .synonyms = phazite::splitSynonyms (words::commands::transport::loopSong::synonyms),
                    .perform = withSong (selection, loopSong),
                    .isEnabled = hasSong,
                    .isTicked = ifSong (selection, isLoopingSong) });
}
} // namespace phazite
