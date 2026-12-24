// SPDX-License-Identifier: AGPL-3.0-or-later
#include "internal/ScriptChanges.h"
#include "engine/nodes/Channel.h"
#include "internal/ScriptArguments.h"
#include "internal/ScriptReads.h"
#include "model/arrangement/Outlines.h"
#include "model/arrangement/internal/Clips.h"
#include "model/arrangement/internal/Outlines.h"
#include "model/arrangement/internal/Sections.h"
#include "model/arrangement/internal/Tracks.h"
#include "model/automation/internal/Automation.h"
#include "model/base/internal/Schema.h"
#include "model/chords/internal/Chords.h"
#include "model/mixer/internal/Mixer.h"
#include "model/notes/internal/Notes.h"
#include "model/playback/internal/PlaybackSession.h"
#include "model/transport/TempoValues.h"
#include "model/transport/internal/Playback.h"
#include "model/transport/internal/Tempo.h"

#include <PhaziteText/model-scripting.h>
#include <algorithm>
#include <vector>

namespace phazite::script
{
namespace words = ::phazite::text::model::scripting;

namespace
{
    template <typename ID>
    bool contains (const std::vector<ID>& ids, ID id)
    {
        return std::find (ids.begin(), ids.end(), id) != ids.end();
    }

    bool hasMaster (const Song& song, const std::vector<TrackID>& tracks)
    {
        return std::any_of (tracks.begin(), tracks.end(), [&song] (TrackID track) { return isMaster (song, track); });
    }

    bool hasReturn (const Song& song, const std::vector<TrackID>& tracks)
    {
        return std::any_of (tracks.begin(), tracks.end(), [&song] (TrackID track) { return isReturnTrack (song, track); });
    }

    // Whether a track is in one of these folders, or in a folder in one.
    bool isInOneOf (const Song& song, TrackID track, const std::vector<TrackID>& folders)
    {
        for (auto folder = getParentFolder (song, track); folder.isValid(); folder = getParentFolder (song, folder))
            if (contains (folders, folder))
                return true;

        return false;
    }

    // In the song's order, and without those in a folder given too, which goes with what is in it.
    std::vector<TrackID> getOutermost (const Song& song, const std::vector<TrackID>& given)
    {
        std::vector<TrackID> tracks;

        for (const auto track : getTrackIDs (song))
            if (contains (given, track) && ! isInOneOf (song, track, given))
                tracks.push_back (track);

        return tracks;
    }

    // Whether a control the user moves writes its automation now, as the song plays.
    bool isTakingAutomation (const Song& song)
    {
        const auto* session = findSession (song);
        return session != nullptr && session->getWriter().isPassUnderWay();
    }

    CommandValue describeSection (SectionID section)
    {
        auto out = CommandValue::makeRecord();
        out.set ("section", toValue (section));
        return out;
    }

    // Where a new clip on a track starts without a start given: where its last clip ends, or the song's start.
    BeatPosition findTrackEnd (const Song& song, TrackID track)
    {
        BeatPosition end;

        for (const auto clip : getClips (song, track))
            end = std::max (end, getClipRange (song, clip).getEnd());

        return end;
    }

    // A new clip's place from a beat: whole bars from there, as many as the notes need (their latest end, from the clip's
    // start), at least one.
    BeatRange findBarsFor (const Song& song, BeatPosition start, BeatDuration needed)
    {
        const auto bars = getBars (song);
        auto end = start;

        // Bounded however the beats came: a bar that adds nothing, or the most bars a song has counted, ends it.
        for (int bar = 0; bar < Bars::maxBars; ++bar)
        {
            const auto next = end + bars.getBarLength (end);

            if (next <= end)
                break;

            end = next;

            if (end >= start + needed)
                break;
        }

        return { start, end };
    }
} // namespace

CommandResult insertTrack (Song& song, const CommandValue& arguments)
{
    const auto kind = getText (arguments, "kind").value_or ("track");
    const auto name = getText (arguments, "name").value_or (juce::String()).trim();
    TrackID after;

    if (auto refused = refuseLongName (name))
        return *refused;

    if (const auto raw = getWhole (arguments, "after"))
    {
        after = findTrackID (song, *raw);

        if (! after.isValid())
            return noTrack (*raw);

        // A track or a folder goes after a track or a folder; a return goes after the returns, wherever it is asked to.
        if (isMaster (song, after) || getTrackKind (song, after) == TrackValue::Kind::returnTrack)
            return CommandResult::failure (words::errors::notAfter (*raw));
    }

    TrackID made;

    if (kind == "return")
    {
        made = name.isEmpty() ? addNewReturnTrack (song, nullptr) : addReturnTrack (song, name, nullptr);
    }
    else
    {
        made = kind == "folder" ? insertFolder (song, after, nullptr) : phazite::insertTrack (song, after, nullptr);

        if (made.isValid() && name.isNotEmpty())
            setTrackName (song, made, name);
    }

    if (! made.isValid())
        return CommandResult::failure (words::errors::notAdded);

    auto out = CommandValue::makeRecord();
    out.set ("track", toValue (made));
    return CommandResult::success (std::move (out));
}

CommandResult renameTrack (Song& song, const CommandValue& arguments)
{
    const auto raw = getWhole (arguments, "track").value_or (0);
    const auto track = findTrackID (song, raw);

    if (! track.isValid())
        return noTrack (raw);

    if (isMaster (song, track))
        return CommandResult::failure (words::errors::masterNotRenamed);

    const auto name = getText (arguments, "name").value_or (juce::String());

    if (auto refused = refuseLongName (name.trim()))
        return *refused;

    phazite::renameTrack (song, track, name);

    auto out = CommandValue::makeRecord();
    out.set ("track", toValue (track));
    out.set ("name", getTrackName (song, track));
    return CommandResult::success (std::move (out));
}

CommandResult setTracksMuted (Song& song, const CommandValue& arguments)
{
    std::optional<CommandResult> failed;
    const auto tracks = findTracks (song, getList (arguments, "tracks"), failed);

    if (failed.has_value())
        return *failed;

    if (hasMaster (song, tracks))
        return CommandResult::failure (words::errors::masterNotMuted);

    const auto muted = getSwitch (arguments, "muted").value_or (true);

    for (const auto track : tracks)
        setTrackMuted (song, track, muted);

    auto out = CommandValue::makeRecord();
    out.set ("tracks", toList (tracks));
    out.set ("muted", muted);
    return CommandResult::success (std::move (out));
}

CommandResult deleteTracks (Song& song, const CommandValue& arguments)
{
    std::optional<CommandResult> failed;
    const auto tracks = findTracks (song, getList (arguments, "tracks"), failed);

    if (failed.has_value())
        return *failed;

    if (hasMaster (song, tracks))
        return CommandResult::failure (words::errors::masterNotDeleted);

    phazite::deleteTracks (song, tracks, nullptr);

    auto out = CommandValue::makeRecord();
    out.set ("tracks", toList (tracks));
    return CommandResult::success (std::move (out));
}

CommandResult setTracksSoloed (Song& song, const CommandValue& arguments)
{
    std::optional<CommandResult> failed;
    const auto tracks = findTracks (song, getList (arguments, "tracks"), failed);

    if (failed.has_value())
        return *failed;

    if (hasMaster (song, tracks))
        return CommandResult::failure (words::errors::masterNotSoloed);

    const auto soloed = getSwitch (arguments, "soloed").value_or (true);

    for (const auto track : tracks)
        setTrackSoloed (song, track, soloed);

    auto out = CommandValue::makeRecord();
    out.set ("tracks", toList (tracks));
    out.set ("soloed", soloed);
    return CommandResult::success (std::move (out));
}

CommandResult duplicateTracks (Song& song, const CommandValue& arguments)
{
    std::optional<CommandResult> failed;
    const auto tracks = findTracks (song, getList (arguments, "tracks"), failed);

    if (failed.has_value())
        return *failed;

    if (hasMaster (song, tracks))
        return CommandResult::failure (words::errors::masterNotCopied);

    const auto copies = phazite::duplicateTracks (song, getOutermost (song, tracks), nullptr);

    if (copies.empty())
        return CommandResult::failure (words::errors::notAdded);

    auto out = CommandValue::makeRecord();
    out.set ("tracks", toList (copies));
    return CommandResult::success (std::move (out));
}

CommandResult groupTracks (Song& song, const CommandValue& arguments)
{
    std::optional<CommandResult> failed;
    const auto given = findTracks (song, getList (arguments, "tracks"), failed);

    if (failed.has_value())
        return *failed;

    if (hasMaster (song, given))
        return CommandResult::failure (words::errors::masterNotCopied);

    // A return's output doesn't go through a folder it is in, so grouping one wouldn't do what the command says.
    if (hasReturn (song, given))
        return CommandResult::failure (words::errors::returnNotMoved);

    const auto name = getText (arguments, "name").value_or (juce::String()).trim();

    if (auto refused = refuseLongName (name))
        return *refused;

    const auto folder = groupIntoFolder (song, getOutermost (song, given), nullptr);

    if (! folder.isValid())
        return CommandResult::failure (words::errors::notAdded);

    if (name.isNotEmpty())
        setTrackName (song, folder, name);

    auto out = CommandValue::makeRecord();
    out.set ("track", toValue (folder));
    return CommandResult::success (std::move (out));
}

CommandResult ungroupFolder (Song& song, const CommandValue& arguments)
{
    const auto raw = getWhole (arguments, "folder").value_or (0);
    const auto folder = findTrackID (song, raw);

    if (! folder.isValid())
        return noTrack (raw);

    if (! isFolder (song, folder))
        return CommandResult::failure (words::errors::notFolder (raw));

    auto tracks = getTracksInFolder (song, folder);
    std::erase_if (tracks, [&song, folder] (TrackID track) { return getParentFolder (song, track) != folder; });
    phazite::ungroupFolder (song, folder);

    auto out = CommandValue::makeRecord();
    out.set ("tracks", toList (tracks));
    return CommandResult::success (std::move (out));
}

CommandResult moveTracks (Song& song, const CommandValue& arguments)
{
    std::optional<CommandResult> failed;
    const auto tracks = findTracks (song, getList (arguments, "tracks"), failed);

    if (failed.has_value())
        return *failed;

    const auto raw = getWhole (arguments, "target").value_or (0);
    const auto target = findTrackID (song, raw);

    if (! target.isValid())
        return noTrack (raw);

    // not user text: the words a script names a place by
    const auto place = getText (arguments, "place").value_or ("after");
    const auto drop = place == "before" ? TrackDrop::before : (place == "into" ? TrackDrop::into : TrackDrop::after);

    if (hasReturn (song, tracks) || isReturnTrack (song, target))
        return CommandResult::failure (words::errors::returnNotMoved);

    if (hasMaster (song, tracks) || isMaster (song, target) || ! canMoveTracksTo (song, tracks, target, drop))
        return CommandResult::failure (words::errors::cantMoveTracks);

    moveTracksTo (song, tracks, target, drop);

    auto out = CommandValue::makeRecord();
    out.set ("tracks", toList (tracks));
    return CommandResult::success (std::move (out));
}

CommandResult setTrackVolume (Song& song, const CommandValue& arguments)
{
    const auto raw = getWhole (arguments, "track").value_or (0);
    const auto track = findTrackID (song, raw);

    if (! track.isValid())
        return noTrack (raw);

    const auto volume = getNumber (arguments, "volume");
    const auto pan = getNumber (arguments, "pan");

    if (! volume.has_value() && ! pan.has_value())
        return CommandResult::failure (words::errors::volumeOrPan);

    // With the one point of a curve that has no more, as the fader takes it along: what is set is what plays.
    if (volume.has_value())
    {
        moveOnlyPoint (song, { getFader (song, track), getVolumeParameterID (song, track) },
                       engine::decibelsToFaderPosition ((float) *volume));
        setChannelVolume (song, track, (float) *volume);
    }

    if (pan.has_value())
    {
        moveOnlyPoint (song, { getFader (song, track), getPanParameterID (song, track) }, (float) *pan);
        setChannelPan (song, track, (float) *pan);
    }

    auto out = CommandValue::makeRecord();
    out.set ("track", toValue (track));
    out.set ("volume", toValue (getChannelVolume (song, track)));
    out.set ("pan", toValue (getChannelPan (song, track)));
    return CommandResult::success (std::move (out));
}

CommandResult writeNotes (Song& song, const CommandValue& arguments)
{
    const auto clipRaw = getWhole (arguments, "clip");
    const auto trackRaw = getWhole (arguments, "track");

    if (clipRaw.has_value() == trackRaw.has_value())
        return CommandResult::failure (words::errors::clipOrTrack);

    // Each note's values, checked against its parameter already, but for a length of 0.
    struct Written
    {
        int pitch, velocity;
        BeatDuration start, length;
    };

    const auto list = getList (arguments, "notes");
    std::vector<Written> written;
    BeatDuration needed;

    if (list.size() > maxNotesWritten)
        return CommandResult::failure (words::errors::tooManyNotes (maxNotesWritten));

    for (int i = 0; i < list.size(); ++i)
    {
        const auto& note = list[i];
        const auto length = getNumber (note, "length").value_or (0.0);
        const auto path = "notes[" + juce::String (i) + "]"; // not user text: an argument's path

        if (length <= 0.0)
            return CommandResult::failure (words::errors::notPositive (path + ".length"));

        written.push_back ({ (int) getWhole (note, "pitch").value_or (60), (int) getWhole (note, "velocity").value_or (100),
                             BeatDuration::fromBeats (getNumber (note, "start").value_or (0.0)), BeatDuration::fromBeats (length) });
        needed = std::max (needed, written.back().start + written.back().length);
    }

    // The first note that would end past the most beats a song holds from a clip's start, refused.
    const auto refusePastSongEnd = [&written] (BeatPosition clipStart) -> std::optional<CommandResult>
    {
        for (size_t i = 0; i < written.size(); ++i)
            if (reachesPastSongEnd (clipStart + written[i].start, written[i].length))
                return pastSongEnd ("notes[" + juce::String ((int) i) + "]"); // not user text: an argument's path

        return std::nullopt;
    };

    ClipID clip;

    if (clipRaw.has_value())
    {
        clip = findClipID (song, *clipRaw);

        if (! clip.isValid())
            return noClip (*clipRaw);

        if (! isMidiClip (song, clip))
            return CommandResult::failure (words::errors::audioClip (*clipRaw));

        if (auto refused = refusePastSongEnd (getClipRange (song, clip).getStart()))
            return *refused;

        if (getSwitch (arguments, "replace").value_or (false))
            setClipNotes (song, clip, {});
    }
    else
    {
        const auto track = findTrackID (song, *trackRaw);

        if (! track.isValid())
            return noTrack (*trackRaw);

        if (! canTrackHold (song, track, true))
            return CommandResult::failure (words::errors::cantHoldMidi (*trackRaw));

        const auto startBeats = getNumber (arguments, "start");
        const auto start = startBeats.has_value() ? BeatPosition::fromBeats (*startBeats) : findTrackEnd (song, track);

        if (auto refused = refusePastSongEnd (start))
            return *refused;

        const auto range = findBarsFor (song, start, needed);

        if (range.getEnd().inBeats() > schema::maxBeats)
            return pastSongEnd ("start"); // not user text: an argument's name: its whole bars reach past the end

        if (auto refused = refuseOverlap (song, track, range, {}))
            return *refused;

        clip = insertMidiClip (song, track, range, nullptr);

        if (! clip.isValid())
            return CommandResult::failure (words::errors::notAdded);
    }

    const auto clipStart = getClipRange (song, clip).getStart();
    std::vector<NoteData> notes;

    for (const auto& note : written)
    {
        NoteData data;
        data.clip = clip;
        data.pitch = note.pitch;
        data.start = clipStart + note.start;
        data.length = note.length;
        data.velocity = note.velocity;
        notes.push_back (data);
    }

    const auto added = addNotes (song, notes);
    const auto count = std::count_if (added.begin(), added.end(), [] (const NoteRef& ref) { return ref.isValid(); });

    // The notes that end past the clip, which couldn't grow over the clip after it: kept, but cut short or silent.
    const auto clipEnd = getClipRange (song, clip).getEnd();
    const auto outside =
        std::count_if (notes.begin(), notes.end(), [clipEnd] (const NoteData& note) { return note.start + note.length > clipEnd; });

    auto out = CommandValue::makeRecord();
    out.set ("clip", toValue (clip));
    out.set ("notes", (int) count);
    out.set ("didNotFit", (int) outside);
    return CommandResult::success (std::move (out));
}

CommandResult setTempo (Song& song, const CommandValue& arguments)
{
    phazite::setTempo (song, getNumber (arguments, "bpm").value_or (getTempo (song))); // not user text: an argument's name

    auto out = CommandValue::makeRecord();
    out.set ("bpm", getTempo (song)); // not user text: a field's name
    return CommandResult::success (std::move (out));
}

CommandResult setKey (Song& song, const CommandValue& arguments)
{
    Key key;
    key.root = juce::jmax (0, getRootNames().indexOf (getText (arguments, "root").value_or (juce::String())));
    key.scale = findScale (getText (arguments, "scale").value_or (juce::String())).value_or (Scale::major);

    if (arguments.find ("tracks") != nullptr && ! arguments.find ("tracks")->isNone())
    {
        std::optional<CommandResult> failed;
        const auto tracks = findTracks (song, getList (arguments, "tracks"), failed);

        if (failed.has_value())
            return *failed;

        if (hasMaster (song, tracks))
            return CommandResult::failure (words::errors::masterHasNoKey);

        setTrackKeys (song, tracks, key);
    }
    else
    {
        setLaneKey (song, BeatPosition::fromBeats (getNumber (arguments, "start").value_or (0.0)), key);
    }

    return CommandResult::success (describeKeyValue (key));
}

CommandResult insertSection (Song& song, const CommandValue& arguments)
{
    const auto start = BeatPosition::fromBeats (getNumber (arguments, "start").value_or (0.0));
    const auto length = getNumber (arguments, "length").value_or (0.0);

    if (length <= 0.0)
        return CommandResult::failure (words::errors::notPositive (juce::String ("length"))); // not user text: an argument's name

    const BeatRange range { start, BeatDuration::fromBeats (length) };

    if (reachesPastSongEnd (range.getStart(), range.getLength()))
        return pastSongEnd ("length"); // not user text: an argument's name

    const auto name = getText (arguments, "name").value_or (juce::String());

    if (auto refused = refuseLongName (name.trim()))
        return *refused;

    for (const auto& other : getSections (song))
        if (other.range.overlaps (range))
            return CommandResult::failure (words::errors::sectionOverlaps (describeNumber (range.getStart().inBeats()),
                                                                           describeNumber (range.getEnd().inBeats()), other.name));

    SectionInfo info;
    info.name = name;
    info.length = range.getLength();
    info.role = getText (arguments, "role").value_or (juce::String());

    const auto section = phazite::insertSection (song, start, info);

    if (! section.isValid())
        return CommandResult::failure (words::errors::notAdded);

    return CommandResult::success (describeSection (section));
}

CommandResult renameSection (Song& song, const CommandValue& arguments)
{
    const auto raw = getWhole (arguments, "section").value_or (0);
    const auto section = findSectionID (song, raw);

    if (! section.isValid())
        return noSection (raw);

    const auto name = getText (arguments, "name").value_or (juce::String());

    if (auto refused = refuseLongName (name.trim()))
        return *refused;

    phazite::renameSection (song, section, name);

    const auto now = getSection (song, section);
    auto out = describeSection (section);
    out.set ("name", now.has_value() ? now->name : juce::String());
    return CommandResult::success (std::move (out));
}

CommandResult deleteSections (Song& song, const CommandValue& arguments)
{
    std::optional<CommandResult> failed;
    const auto sections = findSections (song, getList (arguments, "sections"), failed);

    if (failed.has_value())
        return *failed;

    phazite::deleteSections (song, sections);

    auto out = CommandValue::makeRecord();
    out.set ("sections", toList (sections));
    return CommandResult::success (std::move (out));
}

CommandResult moveSection (Song& song, const CommandValue& arguments)
{
    const auto raw = getWhole (arguments, "section").value_or (0);
    const auto section = findSectionID (song, raw);

    if (! section.isValid())
        return noSection (raw);

    auto destination = getSectionsEnd (song);

    if (const auto beforeRaw = getWhole (arguments, "before"))
    {
        const auto before = getSection (song, findSectionID (song, *beforeRaw));

        if (! before.has_value())
            return noSection (*beforeRaw);

        destination = before->range.getStart();
    }

    phazite::moveSection (song, section, destination);

    const auto now = getSection (song, section);
    auto out = describeSection (section);
    out.set ("start", now.has_value() ? toValue (now->range.getStart()) : CommandValue());
    return CommandResult::success (std::move (out));
}

CommandResult duplicateSection (Song& song, const CommandValue& arguments)
{
    const auto raw = getWhole (arguments, "section").value_or (0);
    const auto section = getSection (song, findSectionID (song, raw));

    if (! section.has_value())
        return noSection (raw);

    // What follows moves later by its length: refused where the song's last would leave what a song holds.
    if (reachesPastSongEnd (std::max (getSectionsEnd (song), getClipsEnd (song)), section->range.getLength()))
        return pastSongEnd ("section"); // not user text: an argument's name

    const auto copy = phazite::duplicateSection (song, section->id, getSwitch (arguments, "aliases").value_or (false));

    if (! copy.isValid())
        return CommandResult::failure (words::errors::notAdded);

    return CommandResult::success (describeSection (copy));
}

CommandResult layOutSections (Song& song, const CommandValue& arguments)
{
    // One of the outlines' IDs, as the registry checked it.
    applyOutline (song, getText (arguments, "outline").value_or (juce::String()));
    return listSections (song);
}

//==============================================================================
CommandResult play (Song& song, const CommandValue& arguments)
{
    // A track in write mode writes its automation as the song plays, whoever plays it: only the user begins that.
    auto tracks = getTrackIDs (song);
    tracks.push_back (getMasterID (song));

    for (const auto track : tracks)
        if (track.isValid() && getAutomationMode (song, track) == AutomationMode::write)
            return CommandResult::failure (words::errors::writesAutomation (getTrackName (song, track)));

    if (isTakingAutomation (song))
        return CommandResult::failure (words::errors::userWritesAutomation);

    if (const auto start = getNumber (arguments, "start"))
        movePlayhead (song, BeatPosition::fromBeats (*start)); // where it goes on from, if it plays already

    if (! isSongPlaying (song))
        playOrStop (song);

    if (! isSongPlaying (song))
        return CommandResult::failure (words::errors::cantPlay);

    auto out = CommandValue::makeRecord();
    out.set ("start", toValue (getPlayStartBeat (song)));
    return CommandResult::success (std::move (out));
}

CommandResult stop (Song& song)
{
    if (isTakingAutomation (song)) // a take of the user's, which stopping would end and keep
        return CommandResult::failure (words::errors::userWritesAutomation);

    if (isSongPlaying (song))
        stopAndReturn (song);

    auto out = CommandValue::makeRecord();
    out.set ("playhead", toValue (getPlayStartBeat (song)));
    return CommandResult::success (std::move (out));
}

CommandResult setLoop (Song& song, const CommandValue& arguments)
{
    const auto on = getSwitch (arguments, "on").value_or (true);
    const auto start = getNumber (arguments, "start");
    const auto end = getNumber (arguments, "end");

    if (start.has_value() != end.has_value())
        return CommandResult::failure (words::errors::startAndEnd);

    if (start.has_value())
    {
        if (*end <= *start)
            return CommandResult::failure (words::errors::endBeforeStart);

        loopBeats (song, { BeatPosition::fromBeats (*start), BeatPosition::fromBeats (*end) });
    }

    if (isLoopOn (song) != on)
        toggleLoop (song);

    const auto loop = getLoopBeats (song);
    auto out = CommandValue::makeRecord();
    out.set ("on", isLoopOn (song));
    out.set ("start", toValue (loop.getStart()));
    out.set ("end", toValue (loop.getEnd()));
    return CommandResult::success (std::move (out));
}
} // namespace phazite::script
