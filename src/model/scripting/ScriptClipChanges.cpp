// SPDX-License-Identifier: AGPL-3.0-or-later
#include "internal/ScriptArguments.h"
#include "internal/ScriptChanges.h"
#include "model/arrangement/internal/AudioClips.h"
#include "model/arrangement/internal/Clips.h"
#include "model/automation/internal/Automation.h"
#include "model/base/internal/Schema.h"
#include "model/notes/internal/Notes.h"

#include <PhaziteText/model-scripting.h>
#include <algorithm>
#include <cstdint>
#include <map>
#include <set>
#include <vector>

namespace phazite::script
{
namespace words = ::phazite::text::model::scripting;

namespace
{
    // Where a clip goes: its track and its range there.
    struct Place
    {
        ClipID clip;
        TrackID track;
        BeatRange range;
    };

    BeatRange getSpan (const std::vector<Place>& places)
    {
        auto start = places.front().range.getStart();
        auto end = places.front().range.getEnd();

        for (const auto& place : places)
        {
            start = BeatPosition::min (start, place.range.getStart());
            end = BeatPosition::max (end, place.range.getEnd());
        }

        return { start, end };
    }

    std::vector<Place> getPlaces (const Song& song, const std::vector<ClipID>& clips)
    {
        std::vector<Place> places;
        places.reserve (clips.size());

        for (const auto clip : clips)
            places.push_back ({ clip, getClipTrack (song, clip), getClipRange (song, clip) });

        return places;
    }

    CommandValue describeClips (const std::vector<ClipID>& clips)
    {
        auto out = CommandValue::makeRecord();
        out.set ("clips", toList (clips));
        return out;
    }

    // A MIDI clip an argument names, or why not.
    ClipID findMidiClip (const Song& song, const CommandValue& arguments, std::optional<CommandResult>& failed)
    {
        const auto raw = getWhole (arguments, "clip").value_or (0);
        const auto clip = findClipID (song, raw);

        if (! clip.isValid())
            failed = noClip (raw);
        else if (! isMidiClip (song, clip))
            failed = CommandResult::failure (words::errors::audioClip (raw));

        return clip;
    }

    CommandResult noNote (std::int64_t raw, ClipID clip)
    {
        return CommandResult::failure (words::errors::noNote (raw, (std::int64_t) clip.getRaw()));
    }

    // The notes a clip plays, by their IDs as a script gives them.
    std::map<std::int64_t, NoteData> getNotesByID (const Song& song, ClipID clip)
    {
        std::map<std::int64_t, NoteData> notes;

        for (const auto& note : getClipNotesPlayed (song, clip))
            notes.emplace ((std::int64_t) note.id.getRaw(), note);

        return notes;
    }

    // not user text in the block below: the shapes a script names
    std::optional<FadeCurve> findFadeShape (const juce::String& name)
    {
        if (name == "linear")
            return linearFade;

        if (name == "convex")
            return convexFade;

        if (name == "concave")
            return concaveFade;

        if (name == "sCurve")
            return sCurveFade;

        return std::nullopt;
    }
} // namespace

const juce::StringArray& getFadeShapeNames()
{
    // not user text: the names a script gives them
    static const juce::StringArray names { "linear", "convex", "concave", "sCurve" };
    return names;
}

CommandResult moveClips (Song& song, const CommandValue& arguments)
{
    std::optional<CommandResult> failed;
    const auto clips = findClips (song, getList (arguments, "clips"), failed);

    if (failed.has_value())
        return *failed;

    const auto start = getNumber (arguments, "start");
    const auto trackRaw = getWhole (arguments, "track");

    if (! start.has_value() && ! trackRaw.has_value())
        return CommandResult::failure (words::errors::startOrTrack);

    TrackID track;

    if (trackRaw.has_value())
    {
        track = findTrackID (song, *trackRaw);

        if (! track.isValid())
            return noTrack (*trackRaw);
    }

    const auto places = getPlaces (song, clips);
    const auto distance = start.has_value() ? BeatPosition::fromBeats (*start) - getSpan (places).getStart() : BeatDuration();
    auto moved = places;

    for (auto& place : moved)
    {
        place.track = track.isValid() ? track : place.track;
        place.range = { place.range.getStart() + distance, place.range.getLength() };

        if (reachesPastSongEnd (place.range.getStart(), place.range.getLength()))
            return pastSongEnd ("start"); // not user text: an argument's name

        // Those that stay on it aren't asked, but the clips brought onto a track must be of one kind among themselves too.
        if (track.isValid()
            && (! canTrackHold (song, track, isMidiClip (song, place.clip), clips)
                || isMidiClip (song, place.clip) != isMidiClip (song, clips.front())))
            return CommandResult::failure (words::errors::cantHoldClip (*trackRaw, (std::int64_t) place.clip.getRaw()));

        if (auto refused = refuseOverlap (song, place.track, place.range, clips))
            return *refused;
    }

    // Clips of several tracks brought onto one mustn't lie on each other there, unless they did before.
    for (size_t i = 0; i < moved.size(); ++i)
        for (size_t j = 0; j < i; ++j)
            if (moved[i].track == moved[j].track && places[i].track != places[j].track && moved[i].range.overlaps (moved[j].range))
                return CommandResult::failure (words::errors::clipOverlaps (describeNumber (moved[i].range.getStart().inBeats()),
                                                                            describeNumber (moved[i].range.getEnd().inBeats()),
                                                                            (std::int64_t) moved[i].track.getRaw()));

    // Those that stay on their track in time alone, with the automation under them, as by hand; those brought to another
    // track without theirs, which is their old track's.
    std::vector<ClipID> staying;

    for (size_t i = 0; i < moved.size(); ++i)
        if (moved[i].track == places[i].track)
            staying.push_back (moved[i].clip);

    if (! staying.empty())
        nudgeClips (song, staying, distance);

    for (size_t i = 0; i < moved.size(); ++i)
        if (moved[i].track != places[i].track)
            moveClip (song, moved[i].clip, moved[i].range.getStart(), moved[i].track);

    return CommandResult::success (describeClips (clips));
}

CommandResult duplicateClips (Song& song, const CommandValue& arguments)
{
    std::optional<CommandResult> failed;
    const auto clips = findClips (song, getList (arguments, "clips"), failed);

    if (failed.has_value())
        return *failed;

    const auto places = getPlaces (song, clips);
    const auto span = getSpan (places);
    const auto times = (int) getWhole (arguments, "times").value_or (1);
    const auto asAliases = getSwitch (arguments, "aliases").value_or (false);
    const auto startBeats = getNumber (arguments, "start");
    const auto first = startBeats.has_value() ? BeatPosition::fromBeats (*startBeats) : span.getEnd();

    // Every copy's place checked before any is made: each time after the one before, as far as the clips span.
    std::vector<BeatDuration> distances;

    for (int i = 0; i < times; ++i)
    {
        distances.push_back (first - span.getStart() + span.getLength() * (double) i);

        for (const auto& place : places)
        {
            const BeatRange range { place.range.getStart() + distances.back(), place.range.getLength() };

            if (reachesPastSongEnd (range.getStart(), range.getLength()))
                return pastSongEnd (startBeats.has_value() ? "start" : "times"); // not user text: an argument's name

            if (auto refused = refuseOverlap (song, place.track, range, {}))
                return *refused;
        }
    }

    std::vector<AutomationStretch> stretches;

    for (const auto& place : places)
        stretches.push_back ({ place.track, place.range });

    std::vector<ClipID> copies;

    for (const auto distance : distances)
    {
        const auto made = copyClips (song, clips, asAliases); // where the originals are, in their order

        for (size_t i = 0; i < made.size(); ++i)
            moveClip (song, made[i], getClipRange (song, made[i]).getStart() + distance, getClipTrack (song, made[i]));

        moveAutomation (song, stretches, distance, true);
        copies.insert (copies.end(), made.begin(), made.end());
    }

    return CommandResult::success (describeClips (copies));
}

CommandResult deleteClips (Song& song, const CommandValue& arguments)
{
    std::optional<CommandResult> failed;
    const auto clips = findClips (song, getList (arguments, "clips"), failed);

    if (failed.has_value())
        return *failed;

    phazite::deleteClips (song, clips, false);
    return CommandResult::success (describeClips (clips));
}

CommandResult splitClips (Song& song, const CommandValue& arguments)
{
    std::optional<CommandResult> failed;
    const auto clips = findClips (song, getList (arguments, "clips"), failed);

    if (failed.has_value())
        return *failed;

    const auto at = getNumber (arguments, "at").value_or (0.0);
    const auto made = phazite::splitClips (song, clips, BeatPosition::fromBeats (at));

    if (made.empty())
        return CommandResult::failure (words::errors::nothingToSplit (describeNumber (at)));

    return CommandResult::success (describeClips (made));
}

CommandResult trimClip (Song& song, const CommandValue& arguments)
{
    const auto raw = getWhole (arguments, "clip").value_or (0);
    const auto clip = findClipID (song, raw);

    if (! clip.isValid())
        return noClip (raw);

    const auto start = getNumber (arguments, "start");
    const auto end = getNumber (arguments, "end");
    const auto range = getClipRange (song, clip);
    const BeatRange wanted { start.has_value() ? BeatPosition::fromBeats (*start) : range.getStart(),
                             end.has_value() ? BeatPosition::fromBeats (*end) : range.getEnd() };

    if (! start.has_value() && ! end.has_value())
        return CommandResult::failure (words::errors::startOrEnd);

    if (wanted.getEnd() <= wanted.getStart())
        return CommandResult::failure (words::errors::endBeforeStart);

    if (auto refused = refuseOverlap (song, getClipTrack (song, clip), wanted, { clip }))
        return *refused;

    // The edge that moves away from the other first, so that neither passes it on the way.
    if (end.has_value() && wanted.getEnd() > range.getEnd())
        trimClipEnd (song, clip, wanted.getEnd());

    if (start.has_value())
        trimClipStart (song, clip, wanted.getStart());

    if (end.has_value() && wanted.getEnd() <= range.getEnd())
        trimClipEnd (song, clip, wanted.getEnd());

    const auto now = getClipRange (song, clip);
    auto out = CommandValue::makeRecord();
    out.set ("clip", toValue (clip));
    out.set ("start", toValue (now.getStart()));
    out.set ("length", toValue (now.getLength()));
    return CommandResult::success (std::move (out));
}

CommandResult renameClips (Song& song, const CommandValue& arguments)
{
    std::optional<CommandResult> failed;
    const auto clips = findClips (song, getList (arguments, "clips"), failed);

    if (failed.has_value())
        return *failed;

    const auto name = getText (arguments, "name").value_or (juce::String());

    if (auto refused = refuseLongName (name.trim()))
        return *refused;

    phazite::renameClips (song, clips, name);
    return CommandResult::success (describeClips (clips));
}

CommandResult setClipsMuted (Song& song, const CommandValue& arguments)
{
    std::optional<CommandResult> failed;
    const auto clips = findClips (song, getList (arguments, "clips"), failed);

    if (failed.has_value())
        return *failed;

    // Those that aren't yet as asked, which are all alike, so that the switch turns each.
    const auto muted = getSwitch (arguments, "muted").value_or (true);
    std::vector<ClipID> toSwitch;

    for (const auto clip : clips)
        if (const auto value = getClipValue (song, clip); value.has_value() && value->muted != muted)
            toSwitch.push_back (clip);

    if (! toSwitch.empty())
        toggleClipsMuted (song, toSwitch);

    auto out = describeClips (clips);
    out.set ("muted", muted);
    return CommandResult::success (std::move (out));
}

CommandResult makeClipsUnique (Song& song, const CommandValue& arguments)
{
    std::optional<CommandResult> failed;
    const auto clips = findClips (song, getList (arguments, "clips"), failed);

    if (failed.has_value())
        return *failed;

    phazite::makeClipsUnique (song, clips);
    return CommandResult::success (describeClips (clips));
}

CommandResult setClipAudio (Song& song, const CommandValue& arguments)
{
    const auto raw = getWhole (arguments, "clip").value_or (0);
    const auto clip = findClipID (song, raw);

    if (! clip.isValid())
        return noClip (raw);

    if (! isAudioClip (song, clip))
        return CommandResult::failure (words::errors::midiClip (raw));

    if (arguments.size() <= 1) // the clip alone
        return CommandResult::failure (words::errors::nothingToSet);

    if (const auto gain = getNumber (arguments, "gain"))
        setClipGain (song, clip, (float) *gain);

    if (const auto pitch = getNumber (arguments, "pitch"))
        setClipPitch (song, clip, (float) *pitch);

    if (const auto reversed = getSwitch (arguments, "reversed"))
        setClipReversed (song, clip, *reversed);

    if (const auto follows = getSwitch (arguments, "followsTempo"))
        setClipFollowsTempo (song, clip, *follows);

    if (const auto fadeIn = getNumber (arguments, "fadeIn"))
        setClipFade (song, clip, true, *fadeIn);

    if (const auto fadeOut = getNumber (arguments, "fadeOut"))
        setClipFade (song, clip, false, *fadeOut);

    if (const auto shape = findFadeShape (getText (arguments, "fadeShape").value_or (juce::String())))
        setFadeShape (song, { clip }, *shape);

    auto out = CommandValue::makeRecord();
    out.set ("clip", toValue (clip));
    out.set ("gain", toValue (getClipGain (song, clip)));
    out.set ("pitch", toValue (getClipPitch (song, clip)));
    out.set ("reversed", isClipReversed (song, clip));
    return CommandResult::success (std::move (out));
}

//==============================================================================
CommandResult changeNotes (Song& song, const CommandValue& arguments)
{
    std::optional<CommandResult> failed;
    const auto clip = findMidiClip (song, arguments, failed);

    if (failed.has_value())
        return *failed;

    const auto clipStart = getClipRange (song, clip).getStart();
    const auto notes = getNotesByID (song, clip);
    const auto list = getList (arguments, "notes");

    if (list.size() == 0)
        return CommandResult::failure (words::errors::noneGiven);

    // Each note once, a later change of the same one on top of the one before.
    std::map<std::int64_t, NoteData> placed;
    std::map<std::int64_t, int> velocities;
    std::set<std::int64_t> changed;

    for (int i = 0; i < list.size(); ++i)
    {
        const auto& change = list[i];
        const auto path = "notes[" + juce::String (i) + "]"; // not user text: an argument's path
        const auto raw = getWhole (change, "note").value_or (0);
        const auto found = notes.find (raw);

        if (found == notes.end())
            return noNote (raw, clip);

        const auto before = placed.find (raw);
        auto note = before != placed.end() ? before->second : found->second;
        const auto length = getNumber (change, "length");
        changed.insert (raw);

        if (length.has_value() && *length <= 0.0)
            return CommandResult::failure (words::errors::notPositive (path + ".length"));

        note.pitch = (int) getWhole (change, "pitch").value_or (note.pitch);
        note.length = length.has_value() ? BeatDuration::fromBeats (*length) : note.length;

        if (const auto start = getNumber (change, "start"))
            note.start = clipStart + BeatDuration::fromBeats (*start);

        if (reachesPastSongEnd (note.start, note.length))
            return pastSongEnd (path);

        if (note.pitch != found->second.pitch || note.start != found->second.start || note.length != found->second.length)
            placed.insert_or_assign (raw, note);
        else
            placed.erase (raw);

        if (const auto velocity = getWhole (change, "velocity"))
            velocities.insert_or_assign (raw, (int) *velocity);
    }

    std::vector<NoteData> places;

    for (const auto& [raw, note] : placed)
        places.push_back (note);

    if (! places.empty())
        placeNotes (song, places);

    std::map<int, std::vector<NoteRef>> alike; // the notes to set to each velocity

    for (const auto& [raw, velocity] : velocities)
        alike[velocity].push_back (notes.at (raw).getRef());

    for (const auto& [velocity, refs] : alike)
        setNoteVelocities (song, refs, velocity);

    // The notes asked to start where their clip doesn't play, which stay inside it (placeNotes()).
    const auto now = getNotesByID (song, clip);
    const auto didNotFit = std::count_if (placed.begin(), placed.end(),
                                          [&now] (const auto& each)
                                          {
                                              const auto found = now.find (each.first);
                                              return found != now.end() && found->second.start != each.second.start;
                                          });

    auto out = CommandValue::makeRecord();
    out.set ("clip", toValue (clip));
    out.set ("notes", (int) changed.size());
    out.set ("didNotFit", (int) didNotFit);
    return CommandResult::success (std::move (out));
}

CommandResult deleteNotes (Song& song, const CommandValue& arguments)
{
    std::optional<CommandResult> failed;
    const auto clip = findMidiClip (song, arguments, failed);

    if (failed.has_value())
        return *failed;

    const auto notes = getNotesByID (song, clip);
    const auto list = getList (arguments, "notes");
    std::map<std::int64_t, NoteRef> gone; // each once, however often it is given

    if (list.size() == 0)
        return CommandResult::failure (words::errors::noneGiven);

    for (int i = 0; i < list.size(); ++i)
    {
        const auto raw = list[i].asInteger().value_or (0);
        const auto found = notes.find (raw);

        if (found == notes.end())
            return noNote (raw, clip);

        gone.insert_or_assign (raw, found->second.getRef());
    }

    std::vector<NoteRef> refs;

    for (const auto& [raw, ref] : gone)
        refs.push_back (ref);

    phazite::deleteNotes (song, refs);

    auto out = CommandValue::makeRecord();
    out.set ("clip", toValue (clip));
    out.set ("notes", (int) gone.size());
    return CommandResult::success (std::move (out));
}
} // namespace phazite::script
