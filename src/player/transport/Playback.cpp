// SPDX-License-Identifier: AGPL-3.0-or-later
#include "internal/Playback.h"
#include "internal/Take.h"
#include "model/commands/CommandRegistry.h"
#include "model/commands/internal/Undo.h"
#include "model/transport/internal/Playhead.h"
#include "player/playback/internal/PlaybackHost.h"
#include "player/playback/internal/PlaybackSession.h"

#include <PhaziteText/model-commands.h>
#include <PhaziteText/player-transport.h>
#include <utility>

namespace phazite
{
namespace words = ::phazite::text::player::transport;
namespace categories = ::phazite::text::model::commands::categories;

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
} // namespace phazite
