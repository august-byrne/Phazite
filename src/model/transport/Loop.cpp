// SPDX-License-Identifier: AGPL-3.0-or-later
#include "internal/Loop.h"
#include "internal/Playhead.h"
#include "internal/Tempo.h"
#include "model/arrangement/internal/Sections.h"
#include "model/base/internal/Schema.h"
#include "model/base/internal/SongOwnValue.h"
#include "model/commands/CommandRegistry.h"
#include "model/commands/internal/Undo.h"

#include <PhaziteText/model-commands.h>
#include <PhaziteText/model-transport.h>
#include <algorithm>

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
} // namespace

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

bool startAtLoop (Song& song)
{
    const auto loop = getLoop (song);

    if (! loop.has_value() || doesLoopFollowSong (song) || isSongPlaying (song) || (isPunchOn (song) && canPunch (song)))
        return false;

    movePlayhead (song, loop->getStart());
    return true;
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
} // namespace phazite
