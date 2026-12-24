// SPDX-License-Identifier: AGPL-3.0-or-later
#include "internal/ScriptReads.h"
#include "internal/ScriptValues.h"
#include "model/arrangement/internal/Clips.h"
#include "model/arrangement/internal/Sections.h"
#include "model/arrangement/internal/Tracks.h"
#include "model/base/Utf8.h"
#include "model/base/internal/Schema.h"
#include "model/base/internal/Selection.h"
#include "model/chords/ChordValues.h"
#include "model/chords/internal/Chords.h"
#include "model/devices/internal/Parameters.h"
#include "model/mixer/DeviceType.h"
#include "model/mixer/internal/Mixer.h"
#include "model/notes/internal/Notes.h"
#include "model/plugins/internal/PluginInstances.h"
#include "model/plugins/internal/SandboxedInstance.h"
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
    // not user text in the block below: the kinds a script reads, the same in every language
    juce::String getTrackKindName (TrackValue::Kind kind)
    {
        switch (kind)
        {
            case TrackValue::Kind::folder:
                return "folder";
            case TrackValue::Kind::returnTrack:
                return "return";
            case TrackValue::Kind::master:
                return "master";
            case TrackValue::Kind::track:
                break;
        }

        return "track";
    }

    juce::String getDeviceKindName (const DeviceOutline& device)
    {
        switch (device.form)
        {
            case DeviceValue::Form::container:
                return "container";
            case DeviceValue::Form::chain:
                return "chain";
            case DeviceValue::Form::own:
            case DeviceValue::Form::plugin:
                break;
        }

        return device.instrument ? "instrument" : "effect";
    }

    CommandValue describeTrack (const Song& song, TrackID id)
    {
        auto track = CommandValue::makeRecord();
        track.set ("track", toValue (id));
        track.set ("name", getTrackName (song, id));
        track.set ("kind", getTrackKindName (getTrackKind (song, id).value_or (TrackValue::Kind::track)));
        track.set ("folder", toValue (getParentFolder (song, id)));
        track.set ("muted", isTrackMuted (song, id, false));
        track.set ("soloed", isTrackSoloed (song, id));
        track.set ("volume", toValue (getChannelVolume (song, id)));
        track.set ("pan", toValue (getChannelPan (song, id)));

        if (const auto instrument = getInstrument (song, id); instrument.isValid())
        {
            auto device = CommandValue::makeRecord();
            device.set ("device", toValue (instrument));
            device.set ("name", getDeviceName (song, instrument));
            track.set ("instrument", std::move (device));
        }
        else
        {
            track.set ("instrument", {});
        }

        const auto key = getTrackKey (song, id);
        track.set ("key", key.has_value() ? CommandValue (describeKey (*key)) : CommandValue());
        track.set ("clips", (int) getClips (song, id).size());
        return track;
    }

    // The parameters a device lists: one of Phazite's own devices' in its description's order, a plug-in's as its instance
    // lists them, a chain's volume, pan and crossover (the crossover only of a band's chain).
    std::vector<ParameterRef> getListedParameters (const Song& song, DeviceID device)
    {
        std::vector<ParameterRef> parameters;

        if (const auto* own = getOwnDeviceInfo (song, device))
        {
            for (const auto& info : own->parameters)
                parameters.push_back ({ device, phazite::toString (info.id) });
        }
        else if (isPlugin (song, device))
        {
            if (const auto* instance = findPluginInstance (song, device))
                for (const auto& info : instance->getParameterInfos())
                    parameters.push_back ({ device, info.id });
        }
        else
        {
            for (const auto* parameter : { schema::chainVolumeParameter, schema::chainPanParameter, schema::crossoverParameter })
                if (describeParameter (song, { device, parameter }).has_value())
                    parameters.push_back ({ device, parameter });
        }

        return parameters;
    }

    CommandValue describeParameterValue (const Song& song, const ParameterRef& ref, const ParameterDescription& description)
    {
        const auto value = getValueSetByHand (song, ref);

        auto parameter = CommandValue::makeRecord();
        parameter.set ("parameter", ref.parameter);
        parameter.set ("name", description.name);
        parameter.set ("value", toValue (value));
        parameter.set ("text", getParameterText (song, ref, value));
        parameter.set ("minimum", toValue (description.range.start));
        parameter.set ("maximum", toValue (description.range.end));
        parameter.set ("default", description.defaultValue.has_value() ? toValue (*description.defaultValue) : CommandValue());

        if (description.info.has_value() && description.info->unit == devices::Unit::choice)
        {
            auto choices = CommandValue::makeList();

            for (const auto choice : description.info->choices)
                choices.add (phazite::toString (choice));

            parameter.set ("choices", std::move (choices));
        }

        return parameter;
    }

    CommandResult noTrack (std::int64_t raw)
    {
        return CommandResult::failure (words::errors::noTrack (raw));
    }
} // namespace

CommandResult describeSong (const Song& song)
{
    const auto signature = getTimeSignature (song);
    auto timeSignature = CommandValue::makeRecord();
    timeSignature.set ("beats", signature.numerator); // not user text: a field's name
    timeSignature.set ("noteValue", signature.denominator);

    auto keys = CommandValue::makeList();

    for (const auto& laneKey : getLaneKeys (song))
    {
        auto key = describeKeyValue (laneKey.key);
        auto entry = CommandValue::makeRecord();
        entry.set ("start", toValue (laneKey.start));

        for (int i = 0; i < key.size(); ++i)
            entry.set (key.getName (i), key[i]);

        keys.add (std::move (entry));
    }

    auto out = CommandValue::makeRecord();
    out.set ("tempo", getTempo (song));
    out.set ("tempoChanges", std::max (0, (int) getTempoChanges (song).size() - 1));
    out.set ("timeSignature", std::move (timeSignature));
    out.set ("end", toValue (getSongEnd (song)));
    out.set ("tracks", (int) getTrackIDs (song).size());
    out.set ("keys", std::move (keys));
    out.set ("playing", isSongPlaying (song));
    out.set ("playhead", toValue (getPlayheadBeat (song)));
    return CommandResult::success (std::move (out));
}

CommandResult listTracks (const Song& song)
{
    auto tracks = CommandValue::makeList();

    for (const auto id : getTrackIDs (song))
        tracks.add (describeTrack (song, id));

    tracks.add (describeTrack (song, getMasterID (song)));

    auto out = CommandValue::makeRecord();
    out.set ("tracks", std::move (tracks));
    return CommandResult::success (std::move (out));
}

CommandResult listDevices (const Song& song, const CommandValue& arguments)
{
    const auto raw = getWhole (arguments, "track").value_or (0);
    const auto track = findTrackID (song, raw);

    if (! track.isValid())
        return noTrack (raw);

    auto devices = CommandValue::makeList();

    for (const auto& outline : getDeviceOutline (song, track))
    {
        auto device = CommandValue::makeRecord();
        device.set ("device", toValue (outline.id));
        device.set ("name", getDeviceName (song, outline.id));

        if (outline.form == DeviceValue::Form::own)
            device.set ("type", outline.type);
        else if (outline.form == DeviceValue::Form::plugin)
            device.set ("type", toDescription (outline.plugin).createIdentifierString());
        else
            device.set ("type", {});

        device.set ("kind", getDeviceKindName (outline));
        device.set ("on", isDeviceOn (song, outline.id));
        device.set ("chain", toValue (outline.chain));
        devices.add (std::move (device));
    }

    auto out = CommandValue::makeRecord();
    out.set ("devices", std::move (devices));
    return CommandResult::success (std::move (out));
}

CommandResult getDeviceParameters (const Song& song, const CommandValue& arguments)
{
    const auto raw = getWhole (arguments, "device").value_or (0);
    const auto device = findDeviceID (song, raw);

    if (! device.isValid())
        return CommandResult::failure (words::errors::noDevice (raw));

    auto parameters = CommandValue::makeList();
    bool more = false;

    for (const auto& ref : getListedParameters (song, device))
    {
        if (const auto description = describeParameter (song, ref))
        {
            if (parameters.size() == maxParameters)
            {
                more = true;
                break;
            }

            parameters.add (describeParameterValue (song, ref, *description));
        }
    }

    auto out = CommandValue::makeRecord();
    out.set ("device", toValue (device));
    out.set ("name", getDeviceName (song, device));
    out.set ("parameters", std::move (parameters));
    out.set ("more", more);
    return CommandResult::success (std::move (out));
}

CommandResult listClips (const Song& song, const CommandValue& arguments)
{
    std::vector<ClipValue> values;

    if (const auto raw = getWhole (arguments, "track"))
    {
        const auto track = findTrackID (song, *raw);

        if (! track.isValid())
            return noTrack (*raw);

        values = getClipValues (song, track);
    }
    else
    {
        values = getClipValues (song);
    }

    auto clips = CommandValue::makeList();

    for (const auto& value : values)
    {
        const auto range = getClipRange (song, value.id);
        auto clip = CommandValue::makeRecord();
        clip.set ("clip", toValue (value.id));
        clip.set ("track", toValue (value.track));
        clip.set ("name", getClipName (song, value));
        clip.set ("kind", value.isMidi() ? "midi" : "audio"); // not user text: a kind a script reads
        clip.set ("start", toValue (range.getStart()));
        clip.set ("length", toValue (range.getLength()));
        clip.set ("muted", value.muted);
        clips.add (std::move (clip));
    }

    auto out = CommandValue::makeRecord();
    out.set ("clips", std::move (clips));
    return CommandResult::success (std::move (out));
}

CommandResult listNotes (const Song& song, const CommandValue& arguments)
{
    const auto raw = getWhole (arguments, "clip").value_or (0);
    const auto clip = findClipID (song, raw);

    if (! clip.isValid())
        return CommandResult::failure (words::errors::noClip (raw));

    if (! isMidiClip (song, clip))
        return CommandResult::failure (words::errors::audioClip (raw));

    const auto range = getClipRange (song, clip);
    auto notes = CommandValue::makeList();

    for (const auto& data : getClipNotesPlayed (song, clip))
    {
        auto note = CommandValue::makeRecord();
        note.set ("pitch", data.pitch);
        note.set ("start", toValue (data.start - range.getStart()));
        note.set ("length", toValue (data.length));
        note.set ("velocity", data.velocity);
        notes.add (std::move (note));
    }

    auto out = CommandValue::makeRecord();
    out.set ("clip", toValue (clip));
    out.set ("start", toValue (range.getStart()));
    out.set ("length", toValue (range.getLength()));
    out.set ("notes", std::move (notes));
    return CommandResult::success (std::move (out));
}

CommandResult listSections (const Song& song)
{
    auto sections = CommandValue::makeList();

    for (const auto& each : getSections (song))
    {
        auto section = CommandValue::makeRecord();
        section.set ("section", toValue (each.id));
        section.set ("name", each.name);
        section.set ("role", toTextOrNone (each.role));
        section.set ("start", toValue (each.range.getStart()));
        section.set ("length", toValue (each.range.getLength()));
        sections.add (std::move (section));
    }

    auto out = CommandValue::makeRecord();
    out.set ("sections", std::move (sections));
    return CommandResult::success (std::move (out));
}

CommandResult listChords (const Song& song)
{
    auto chords = CommandValue::makeList();

    for (const auto& placed : getLaneChords (song))
    {
        auto chord = CommandValue::makeRecord();
        chord.set ("start", toValue (placed.range.getStart()));
        chord.set ("length", toValue (placed.range.getLength()));
        chord.set ("chord", getChordNameIn (placed.numeral, placed.key));
        chord.set ("numeral", describeNumeral (placed.numeral));
        chord.set ("key", describeKey (placed.key));
        chords.add (std::move (chord));
    }

    auto out = CommandValue::makeRecord();
    out.set ("chords", std::move (chords));
    return CommandResult::success (std::move (out));
}

CommandResult getSelected (const Selection& selection)
{
    const auto listOf = [] (const auto& ids)
    {
        auto list = CommandValue::makeList();

        for (const auto id : ids)
            list.add (toValue (id));

        return list;
    };

    auto out = CommandValue::makeRecord();
    out.set ("tracks", listOf (selection.getTracks()));
    out.set ("clips", listOf (selection.getClips()));
    out.set ("devices", listOf (selection.getDevices()));
    out.set ("sections", listOf (getIDs (getSelectedSections (selection))));
    return CommandResult::success (std::move (out));
}

CommandResult listDeviceTypes (const PluginHost& host, const CommandValue& arguments)
{
    const auto kind = getText (arguments, "kind");
    auto types = CommandValue::makeList();

    for (const auto& type : getDeviceTypes (host))
    {
        const juce::String typeKind = type.isInstrument ? "instrument" : "effect"; // not user text: a kind a script reads

        if (kind.has_value() && *kind != typeKind)
            continue;

        auto entry = CommandValue::makeRecord();
        entry.set ("type", getDeviceTypeID (type));
        entry.set ("name", type.name);
        entry.set ("kind", typeKind);
        entry.set ("plugin", ! type.isBuiltIn);
        types.add (std::move (entry));
    }

    auto out = CommandValue::makeRecord();
    out.set ("types", std::move (types));
    return CommandResult::success (std::move (out));
}
} // namespace phazite::script
