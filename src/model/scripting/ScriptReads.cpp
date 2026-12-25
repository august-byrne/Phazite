// SPDX-License-Identifier: AGPL-3.0-or-later
#include "internal/ScriptReads.h"
#include "internal/ScriptArguments.h"
#include "model/arrangement/internal/Clips.h"
#include "model/arrangement/internal/Sections.h"
#include "model/arrangement/internal/Tracks.h"
#include "model/base/Utf8.h"
#include "model/base/internal/Schema.h"
#include "model/base/internal/Selection.h"
#include "model/chords/ChordValues.h"
#include "model/chords/internal/Chords.h"
#include "model/devices/internal/DrumKit.h"
#include "model/devices/internal/Parameters.h"
#include "model/mixer/DeviceType.h"
#include "model/mixer/internal/Mixer.h"
#include "model/notes/internal/Notes.h"
#include "model/plugins/internal/PluginInstances.h"
#include "model/plugins/internal/SandboxedInstance.h"
#include "model/project/internal/ProjectContext.h"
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

        if (description.info.has_value() && description.info->unit == devices::Unit::choice)
        {
            auto choices = CommandValue::makeList();

            for (const auto choice : description.info->choices)
                choices.add (phazite::toString (choice));

            parameter.set ("choices", std::move (choices));
        }

        return parameter;
    }

    // Whether each of the words is in one of the texts, whatever their capitals: all of them, for no words.
    bool hasWords (const juce::StringArray& words, const juce::StringArray& texts)
    {
        return std::all_of (words.begin(), words.end(),
                            [&texts] (const juce::String& word)
                            {
                                return std::any_of (texts.begin(), texts.end(),
                                                    [&word] (const juce::String& text) { return text.containsIgnoreCase (word); });
                            });
    }

    juce::StringArray getSearchWords (const CommandValue& arguments)
    {
        auto found = juce::StringArray::fromTokens (getText (arguments, "search").value_or (juce::String()), true);
        found.removeEmptyStrings();
        return found;
    }

    // A long list read a part at a time: which of its items a call gives, from the one it asks for, and what tells it to read
    // on: how many there are, and the next's place where more follow.
    class Page
    {
    public:
        Page (const CommandValue& arguments, int most)
            : from (getWhole (arguments, "from").value_or (0)),
              limit (most)
        {
        }

        // Whether the next item is one to give, counting it.
        bool takesNext()
        {
            const auto taken = total >= from && total - from < limit;
            ++total;
            return taken;
        }

        void describe (CommandValue& out) const
        {
            out.set ("total", total);
            out.set ("next", from < total - limit ? CommandValue (from + limit) : CommandValue());
        }

    private:
        std::int64_t from = 0, limit = 0, total = 0;
    };

    // A device's presets, by their paths in its folder without the extension, "Bass/Warm Sub": the user's, then Phazite's
    // own, less those the user has one of the same name for, in the order of their names.
    struct PresetFile
    {
        juce::String name;
        juce::File file;
    };

    std::vector<PresetFile> findPresets (const ProjectContext& context, const PresetFolders& folders, DeviceID device)
    {
        std::vector<PresetFile> presets;
        const auto folderName = getPresetFolderName (context, device);

        if (folderName.isEmpty())
            return presets;

        for (const auto& root : { folders.user, folders.factory })
        {
            if (root == juce::File())
                continue;

            const auto folder = root.getChildFile (folderName);

            for (const auto& file : folder.findChildFiles (juce::File::findFiles, true, juce::String ("*") + presetExtension))
            {
                const auto name = file.getRelativePathFrom (folder).replaceCharacter ('\\', '/').dropLastCharacters (
                    (int) juce::String (presetExtension).length());

                if (std::none_of (presets.begin(), presets.end(),
                                  [&name] (const PresetFile& other) { return other.name.equalsIgnoreCase (name); }))
                    presets.push_back ({ name, file });
            }
        }

        std::sort (presets.begin(), presets.end(),
                   [] (const PresetFile& a, const PresetFile& b) { return a.name.compareNatural (b.name) < 0; });
        return presets;
    }
} // namespace

CommandResult describeSong (const Song& song)
{
    const auto bars = getBars (song);
    auto timeSignatures = CommandValue::makeList();
    auto keys = CommandValue::makeList();

    for (const auto& change : bars.getTimeSignatures())
    {
        auto entry = CommandValue::makeRecord();
        entry.set ("start", toValue (change.beat));
        entry.set ("beats", change.signature.numerator); // not user text: a field's name
        entry.set ("noteValue", change.signature.denominator);
        timeSignatures.add (std::move (entry));
    }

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
    out.set ("timeSignatures", std::move (timeSignatures));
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
        return noDevice (raw);

    const auto wanted = getSearchWords (arguments);
    auto parameters = CommandValue::makeList();
    Page page (arguments, parametersPerPage);

    for (const auto& ref : getListedParameters (song, device))
        if (const auto description = describeParameter (song, ref))
            if (hasWords (wanted, { description->name, ref.parameter }) && page.takesNext())
                parameters.add (describeParameterValue (song, ref, *description));

    auto out = CommandValue::makeRecord();
    out.set ("device", toValue (device));
    out.set ("name", getDeviceName (song, device));
    out.set ("parameters", std::move (parameters));
    page.describe (out);
    return CommandResult::success (std::move (out));
}

CommandResult listPads (const Song& song, const CommandValue& arguments)
{
    const auto raw = getWhole (arguments, "device").value_or (0);
    const auto device = findDeviceID (song, raw);

    if (! device.isValid())
        return noDevice (raw);

    if (! isDrumSampler (song, device))
        return CommandResult::failure (words::errors::notDrumSampler (raw));

    auto pads = CommandValue::makeList();

    for (const auto& [pitch, sound] : getSoundingPads (song, device))
    {
        auto pad = CommandValue::makeRecord();
        pad.set ("pitch", pitch);
        pad.set ("sound", sound);
        pads.add (std::move (pad));
    }

    auto out = CommandValue::makeRecord();
    out.set ("device", toValue (device));
    out.set ("pads", std::move (pads));
    return CommandResult::success (std::move (out));
}

CommandResult listPresets (const ProjectContext& context, const PresetFolders& folders, const CommandValue& arguments)
{
    const auto* song = findSong (context);
    const auto raw = getWhole (arguments, "device").value_or (0);
    const auto device = song != nullptr ? findDeviceID (*song, raw) : DeviceID();

    if (! device.isValid())
        return noDevice (raw);

    if (const auto* value = findDevice (*song, device); value == nullptr || ! (value->form == DeviceValue::Form::own || value->isPlugin()))
        return CommandResult::failure (words::errors::noPresets (raw));

    const auto wanted = getSearchWords (arguments);
    auto presets = CommandValue::makeList();
    Page page (arguments, presetsPerPage);

    for (const auto& preset : findPresets (context, folders, device))
        if (hasWords (wanted, { preset.name }) && page.takesNext())
            presets.add (preset.name);

    auto out = CommandValue::makeRecord();
    out.set ("device", toValue (device));
    out.set ("presets", std::move (presets));
    page.describe (out);
    return CommandResult::success (std::move (out));
}

juce::File findPreset (const ProjectContext& context, const PresetFolders& folders, DeviceID device, const juce::String& name)
{
    // Found among those listed, never by a path made of the name: a name from anyone reaches no other file.
    for (const auto& preset : findPresets (context, folders, device))
        if (preset.name.equalsIgnoreCase (name))
            return preset.file;

    return {};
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
        return noClip (raw);

    if (! isMidiClip (song, clip))
        return CommandResult::failure (words::errors::audioClip (raw));

    const auto range = getClipRange (song, clip);
    auto notes = CommandValue::makeList();
    Page page (arguments, notesPerPage);

    for (const auto& data : getClipNotesPlayed (song, clip))
    {
        if (! page.takesNext())
            continue;

        auto note = CommandValue::makeRecord();
        note.set ("note", toValue (data.id));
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
    page.describe (out);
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
