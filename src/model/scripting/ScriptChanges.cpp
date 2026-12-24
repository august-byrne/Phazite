// SPDX-License-Identifier: AGPL-3.0-or-later
#include "internal/ScriptChanges.h"
#include "internal/ScriptReads.h"
#include "internal/ScriptValues.h"
#include "model/arrangement/internal/Clips.h"
#include "model/arrangement/internal/Sections.h"
#include "model/arrangement/internal/Tracks.h"
#include "model/base/internal/Schema.h"
#include "model/base/internal/Selection.h"
#include "model/chords/internal/Chords.h"
#include "model/devices/ParameterHandle.h"
#include "model/devices/internal/ParameterHandle.h"
#include "model/devices/internal/Parameters.h"
#include "model/mixer/DeviceType.h"
#include "model/mixer/internal/Mixer.h"
#include "model/notes/internal/Notes.h"
#include "model/transport/TempoValues.h"
#include "model/transport/internal/Tempo.h"

#include <PhaziteText/model-scripting.h>
#include <algorithm>
#include <vector>

namespace phazite::script
{
namespace words = ::phazite::text::model::scripting;

namespace
{
    CommandResult noTrack (std::int64_t raw)
    {
        return CommandResult::failure (words::errors::noTrack (raw));
    }

    // A name longer than a script may give (maxNameLength), refused; or none.
    std::optional<CommandResult> refuseLongName (const juce::String& name)
    {
        if (name.length() > maxNameLength)
            return CommandResult::failure (words::errors::nameTooLong (maxNameLength));

        return std::nullopt;
    }

    // A refusal of what reaches past the most beats a song holds (Schema.h: maxBeats), which the loader would cut it to;
    // what names it is an argument's path.
    CommandResult pastSongEnd (const juce::String& what)
    {
        return CommandResult::failure (words::errors::pastSongEnd (what, describeNumber (schema::maxBeats)));
    }

    bool reachesPastSongEnd (BeatPosition start, BeatDuration length)
    {
        return start.inBeats() + length.inBeats() > schema::maxBeats;
    }

    // The tracks a list of IDs names, each once, in its order; or the first that names none, in failed.
    std::vector<TrackID> findTracks (const Song& song, const CommandValue& list, std::optional<CommandResult>& failed)
    {
        std::vector<TrackID> tracks;

        for (int i = 0; i < list.size(); ++i)
        {
            const auto raw = list[i].asInteger().value_or (0);
            const auto track = findTrackID (song, raw);

            if (! track.isValid())
            {
                failed = noTrack (raw);
                return {};
            }

            if (std::find (tracks.begin(), tracks.end(), track) == tracks.end())
                tracks.push_back (track);
        }

        return tracks;
    }

    CommandValue toList (const std::vector<TrackID>& tracks)
    {
        auto list = CommandValue::makeList();

        for (const auto track : tracks)
            list.add (toValue (track));

        return list;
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

    if (std::any_of (tracks.begin(), tracks.end(), [&song] (TrackID track) { return isMaster (song, track); }))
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

    if (std::any_of (tracks.begin(), tracks.end(), [&song] (TrackID track) { return isMaster (song, track); }))
        return CommandResult::failure (words::errors::masterNotDeleted);

    phazite::deleteTracks (song, tracks, nullptr);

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

    if (volume.has_value())
        setChannelVolume (song, track, (float) *volume);

    if (pan.has_value())
        setChannelPan (song, track, (float) *pan);

    auto out = CommandValue::makeRecord();
    out.set ("track", toValue (track));
    out.set ("volume", toValue (getChannelVolume (song, track)));
    out.set ("pan", toValue (getChannelPan (song, track)));
    return CommandResult::success (std::move (out));
}

CommandResult insertDevice (Song& song, const PluginHost& host, const CommandValue& arguments)
{
    const auto raw = getWhole (arguments, "track").value_or (0);
    const auto track = findTrackID (song, raw);

    if (! track.isValid())
        return noTrack (raw);

    const auto typeID = getText (arguments, "type").value_or (juce::String());
    const auto types = getDeviceTypes (host);
    const auto type = std::find_if (types.begin(), types.end(), [&typeID] (const DeviceType& t) { return getDeviceTypeID (t) == typeID; });

    if (type == types.end())
        return CommandResult::failure (words::errors::noDeviceType (typeID, words::commands::device::listTypes::name));

    const auto device = addDeviceTo (song, track, *type, nullptr);

    if (! device.isValid())
        return CommandResult::failure (words::errors::notAdded);

    auto out = CommandValue::makeRecord();
    out.set ("device", toValue (device));
    out.set ("track", toValue (getDeviceChannel (song, device)));
    return CommandResult::success (std::move (out));
}

CommandResult setParameter (Song& song, const CommandValue& arguments)
{
    const auto raw = getWhole (arguments, "device").value_or (0);
    const auto device = findDeviceID (song, raw);

    if (! device.isValid())
        return CommandResult::failure (words::errors::noDevice (raw));

    const ParameterRef ref { device, getText (arguments, "parameter").value_or (juce::String()) };
    const auto description = describeParameter (song, ref);

    if (! description.has_value())
        return CommandResult::failure (words::errors::noParameter (raw, ref.parameter));

    const auto value = getNumber (arguments, "value");
    const auto text = getText (arguments, "text");

    if (value.has_value() == text.has_value())
        return CommandResult::failure (words::errors::valueOrText);

    float toSet = 0.0f;

    if (value.has_value())
    {
        // Compared as the float the parameter holds, with its limits written as getParameters gives them.
        const auto& range = description->range;
        toSet = (float) *value;

        if (! (toSet >= range.start && toSet <= range.end))
            return CommandResult::failure (words::errors::outOfRange (describeNumber (*value), description->name,
                                                                      describeNumber (*toValue (range.start).asNumber()),
                                                                      describeNumber (*toValue (range.end).asNumber())));
    }
    else
    {
        if (description->source == ParameterSource::plugin)
            return CommandResult::failure (words::errors::pluginText);

        const auto read = makeParameterHandle (song, ref).readText (*text);

        if (! read.has_value())
            return CommandResult::failure (words::errors::unreadable (*text, description->name));

        toSet = *read;
    }

    setValueSetByHand (song, ref, toSet);

    const auto set = getValueSetByHand (song, ref);
    auto out = CommandValue::makeRecord();
    out.set ("value", toValue (set));
    out.set ("text", getParameterText (song, ref, set));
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
            return CommandResult::failure (words::errors::noClip (*clipRaw));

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

        for (const auto other : getClips (song, track))
            if (getClipRange (song, other).overlaps (range))
                return CommandResult::failure (words::errors::clipOverlaps (describeNumber (range.getStart().inBeats()),
                                                                            describeNumber (range.getEnd().inBeats()), *trackRaw));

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

        if (std::any_of (tracks.begin(), tracks.end(), [&song] (TrackID track) { return isMaster (song, track); }))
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

    auto out = CommandValue::makeRecord();
    out.set ("section", toValue (section));
    return CommandResult::success (std::move (out));
}

CommandResult setSelection (Selection& selection, const Song& song, const CommandValue& arguments)
{
    std::optional<CommandResult> failed;
    const auto tracks = findTracks (song, getList (arguments, "tracks"), failed);

    if (failed.has_value())
        return *failed;

    const auto findAll = [&song, &failed] (const CommandValue& list, auto find, auto noneText)
    {
        std::vector<decltype (find (song, std::int64_t()))> found;

        for (int i = 0; i < list.size() && ! failed.has_value(); ++i)
        {
            const auto raw = list[i].asInteger().value_or (0);

            if (const auto id = find (song, raw); id.isValid())
                found.push_back (id);
            else
                failed = CommandResult::failure (noneText (raw));
        }

        return found;
    };

    const auto clips = findAll (getList (arguments, "clips"), findClipID, [] (std::int64_t raw) { return words::errors::noClip (raw); });
    const auto devices =
        findAll (getList (arguments, "devices"), findDeviceID, [] (std::int64_t raw) { return words::errors::noDevice (raw); });
    const auto sections =
        findAll (getList (arguments, "sections"), findSectionID, [] (std::int64_t raw) { return words::errors::noSection (raw); });

    if (failed.has_value())
        return *failed;

    if (! devices.empty() && (! tracks.empty() || ! clips.empty() || ! sections.empty()))
        return CommandResult::failure (words::errors::devicesAlone);

    selection.deselectAll();

    for (const auto track : tracks)
        selection.addToSelection (track);

    for (const auto clip : clips)
        selection.addToSelection (clip);

    for (const auto device : devices)
        selection.addToSelection (device);

    for (const auto section : sections)
        selection.addToSelection (section);

    return getSelected (selection);
}
} // namespace phazite::script
