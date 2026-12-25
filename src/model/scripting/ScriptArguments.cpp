// SPDX-License-Identifier: AGPL-3.0-or-later
#include "internal/ScriptArguments.h"
#include "model/arrangement/internal/Clips.h"
#include "model/base/internal/Schema.h"

#include <PhaziteText/model-scripting.h>
#include <algorithm>

namespace phazite::script
{
namespace words = ::phazite::text::model::scripting;

namespace
{
    template <typename ID>
    std::vector<ID> findAll (const Song& song, const CommandValue& list, ID (*find) (const Song&, std::int64_t),
                             CommandResult (*none) (std::int64_t), std::optional<CommandResult>& failed)
    {
        std::vector<ID> found;

        if (list.size() == 0)
            failed = CommandResult::failure (words::errors::noneGiven);

        for (int i = 0; i < list.size(); ++i)
        {
            const auto raw = list[i].asInteger().value_or (0);
            const auto id = find (song, raw);

            if (! id.isValid())
            {
                failed = none (raw);
                return {};
            }

            if (std::find (found.begin(), found.end(), id) == found.end())
                found.push_back (id);
        }

        return found;
    }
} // namespace

CommandResult noTrack (std::int64_t raw)
{
    return CommandResult::failure (words::errors::noTrack (raw));
}

CommandResult noClip (std::int64_t raw)
{
    return CommandResult::failure (words::errors::noClip (raw));
}

CommandResult noDevice (std::int64_t raw)
{
    return CommandResult::failure (words::errors::noDevice (raw));
}

CommandResult noSection (std::int64_t raw)
{
    return CommandResult::failure (words::errors::noSection (raw));
}

std::vector<TrackID> findTracks (const Song& song, const CommandValue& list, std::optional<CommandResult>& failed)
{
    return findAll<TrackID> (song, list, findTrackID, noTrack, failed);
}

std::vector<ClipID> findClips (const Song& song, const CommandValue& list, std::optional<CommandResult>& failed)
{
    return findAll<ClipID> (song, list, findClipID, noClip, failed);
}

std::vector<DeviceID> findDevices (const Song& song, const CommandValue& list, std::optional<CommandResult>& failed)
{
    return findAll<DeviceID> (song, list, findDeviceID, noDevice, failed);
}

std::vector<SectionID> findSections (const Song& song, const CommandValue& list, std::optional<CommandResult>& failed)
{
    return findAll<SectionID> (song, list, findSectionID, noSection, failed);
}

std::optional<CommandResult> refuseLongName (const juce::String& name)
{
    if (name.length() > maxNameLength)
        return CommandResult::failure (words::errors::nameTooLong (maxNameLength));

    return std::nullopt;
}

CommandResult pastSongEnd (const juce::String& what)
{
    return CommandResult::failure (words::errors::pastSongEnd (what, describeNumber (schema::maxBeats)));
}

bool reachesPastSongEnd (BeatPosition start, BeatDuration length)
{
    return start.inBeats() + length.inBeats() > schema::maxBeats;
}

std::optional<CommandResult> refuseOverlap (const Song& song, TrackID track, BeatRange range, const std::vector<ClipID>& leaving)
{
    for (const auto other : getClips (song, track))
        if (std::find (leaving.begin(), leaving.end(), other) == leaving.end() && getClipRange (song, other).overlaps (range))
            return CommandResult::failure (words::errors::clipOverlaps (
                describeNumber (range.getStart().inBeats()), describeNumber (range.getEnd().inBeats()), (std::int64_t) track.getRaw()));

    return std::nullopt;
}
} // namespace phazite::script
