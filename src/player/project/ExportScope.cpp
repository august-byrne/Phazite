// SPDX-License-Identifier: AGPL-3.0-or-later
#include "internal/ExportScope.h"
#include "model/arrangement/internal/Clips.h"
#include "model/arrangement/internal/Sections.h"
#include "model/arrangement/internal/Tracks.h"
#include "model/base/WholeFile.h"
#include "model/base/internal/SongValues.h"
#include "model/mixer/internal/SoundLoops.h"
#include "model/project/internal/MidiFileWriter.h"
#include "model/transport/internal/Loop.h"
#include "model/transport/internal/Playhead.h"
#include "model/transport/internal/Tempo.h"

#include <PhaziteText/player-project.h>

#include <algorithm>
#include <utility>

namespace phazite
{
namespace words = ::phazite::text::player::project;

namespace
{
    constexpr int longestPartName = 60; // in a file's name, letters

    // When a channel has something to play: its clips' times, and those of the channels whose sound comes into it.
    std::vector<BeatRange> getPlayingTimes (const Song& song, TrackID channel)
    {
        std::vector<BeatRange> times;

        for (const auto from : getTracksFeeding (song, channel))
            for (const auto& clip : getClipValues (song, from))
                if (! clip.muted)
                    times.push_back (getLiveClipRange (song, clip));

        return times;
    }

    bool playsIn (const std::vector<BeatRange>& times, BeatRange range)
    {
        return std::any_of (times.begin(), times.end(), [range] (BeatRange time) { return time.overlaps (range); });
    }

    SongPart::Extent describeExtent (const Song& song, const Bars& bars, BeatRange range)
    {
        SongPart::Extent extent;
        extent.firstBar = bars.getBarAt (range.getStart()) + 1;
        extent.lastBar = std::max (extent.firstBar, bars.getBarAt (range.getEnd() - BeatDuration::fromBeats (1.0e-6)) + 1);
        extent.seconds = toSeconds (song, range.getEnd()) - toSeconds (song, range.getStart());
        return extent;
    }

    // A section's name as a file's name can have it.
    juce::String makeFileName (const juce::String& name)
    {
        const auto usable = makeUsableFileName (name.trim()).substring (0, longestPartName).trimEnd();
        return usable.isNotEmpty() ? usable : juce::String (words::sharing::unnamedSection);
    }

    // What a file's name says of a part, each part's its own: numbered from the second of a name on, whatever its case, as
    // Windows and macOS take one for the other.
    juce::String takeFreeName (const juce::String& name, juce::StringArray& taken)
    {
        auto free = name;

        for (auto number = 2; taken.contains (free, true); ++number)
            free = name + " " + juce::String (number);

        taken.add (free);
        return free;
    }
} // namespace

BeatRange getExportRange (const Song& song, const std::optional<ExportPart>& part)
{
    const auto end = getSongEnd (song);

    if (! part.has_value())
        return { BeatPosition(), end };

    return part->loops ? part->range : part->range.withEnd (BeatPosition::min (part->range.getEnd(), end));
}

BeatRange getHeardRange (const Song& song, const std::optional<ExportPart>& part)
{
    const auto range = getExportRange (song, part);

    if (! part.has_value() || part->loops)
        return range;

    return range.withStart (toBeats (song, std::max (0.0, toSeconds (song, range.getStart()) - tailSeconds)));
}

bool hasSomethingToPlay (const Song& song, TrackID channel, BeatRange range)
{
    return playsIn (getPlayingTimes (song, channel), range);
}

bool reachesMaster (const Song& song, TrackID channel)
{
    const auto& tracks = getTracksValue (song);
    const auto* value = tracks.tracks.find (channel.getRaw());
    return value != nullptr && playsIntoMaster (tracks, *value) && ! isTrackMuted (song, channel, true)
           && ! isSilencedBySolo (song, channel);
}

std::vector<TrackID> getStemChannels (const Song& song, const std::optional<ExportPart>& part)
{
    std::vector<TrackID> stems;
    const auto heard = getHeardRange (song, part);

    for (const auto track : getTrackIDs (song))
        if (reachesMaster (song, track) && hasSomethingToPlay (song, track, heard))
            stems.push_back (track);

    return stems;
}

std::vector<SongPart> getSongParts (const Song& song)
{
    // When each of the song's stems plays, looked up once for all the parts (getStemChannels()).
    std::vector<std::pair<juce::String, std::vector<BeatRange>>> channels;

    for (const auto track : getTrackIDs (song))
        if (reachesMaster (song, track))
            channels.emplace_back (getTrackName (song, track), getPlayingTimes (song, track));

    const auto songEnd = getSongEnd (song);
    const auto bars = getBars (song);
    std::vector<SongPart> parts;

    const auto add = [&] (SongPart part)
    {
        if (part.range.isEmpty() || part.range.getStart() >= songEnd)
            return;

        for (const auto loops : { false, true })
        {
            const ExportPart exported { part.range, loops };
            auto& extent = loops ? part.asLoop : part.inSong;
            extent = describeExtent (song, bars, getExportRange (song, exported));

            for (const auto& [name, times] : channels)
                if (playsIn (times, getHeardRange (song, exported)))
                    extent.stems.add (name);
        }

        for (const auto& track : getMidiFileTracks (song, getExportRange (song, ExportPart { part.range })))
            part.inSong.notes.add (track.name);

        parts.push_back (std::move (part));
    };

    if (! doesLoopFollowSong (song))
        add ({ .fileName = words::exports::loop, .isLoop = true, .range = getLoopBeats (song) });

    for (const auto& section : getSections (song))
        add ({ .name = section.name.trim(), .fileName = makeFileName (section.name), .range = section.range });

    // No file is another part's, nor the same part's as a loop: first as the song has them, as most are exported.
    juce::StringArray taken;

    for (auto& part : parts)
        part.fileName = takeFreeName (part.fileName, taken);

    for (auto& part : parts)
        part.loopFileName = part.isLoop ? part.fileName : takeFreeName (words::exports::loopOf (part.fileName), taken);

    return parts;
}
} // namespace phazite
