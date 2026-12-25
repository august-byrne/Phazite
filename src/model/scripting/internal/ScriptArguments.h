// SPDX-License-Identifier: AGPL-3.0-or-later
// What the script commands' changes (ScriptChanges.h) check of their arguments beyond their kinds and ranges, which the
// registry checks (CommandRegistry::checkArguments()): that an ID names something in the song, that a name is short enough
// and a place within what a song holds, each refused in the words the strings table has for it.
#pragma once

#include "ScriptValues.h"
#include "model/commands/CommandRegistry.h"

#include <cstdint>
#include <optional>
#include <vector>

namespace phazite::script
{
CommandResult noTrack (std::int64_t raw);
CommandResult noClip (std::int64_t raw);
CommandResult noDevice (std::int64_t raw);
CommandResult noSection (std::int64_t raw);

// What a list of IDs names, each once, in its order; or, in failed, why not: the first that names nothing, or a list of none.
std::vector<TrackID> findTracks (const Song&, const CommandValue& list, std::optional<CommandResult>& failed);
std::vector<ClipID> findClips (const Song&, const CommandValue& list, std::optional<CommandResult>& failed);
std::vector<DeviceID> findDevices (const Song&, const CommandValue& list, std::optional<CommandResult>& failed);
std::vector<SectionID> findSections (const Song&, const CommandValue& list, std::optional<CommandResult>& failed);

template <typename Kind>
CommandValue toList (const std::vector<ItemID<Kind>>& ids)
{
    auto list = CommandValue::makeList();

    for (const auto id : ids)
        list.add (toValue (id));

    return list;
}

// A name longer than a script may give (maxNameLength), refused; or none.
std::optional<CommandResult> refuseLongName (const juce::String& name);

// A refusal of what reaches past the most beats a song holds (Schema.h: maxBeats), which the loader would cut it to; what
// names it is an argument's path.
CommandResult pastSongEnd (const juce::String& what);
bool reachesPastSongEnd (BeatPosition start, BeatDuration length);

// A clip's place on a track, refused where another clip that isn't among those leaving lies in it: overlapping clips all
// play (docs/design/playlist.md), which a script that counts beats wrongly would never notice.
std::optional<CommandResult> refuseOverlap (const Song&, TrackID, BeatRange, const std::vector<ClipID>& leaving);
} // namespace phazite::script
