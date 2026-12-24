// SPDX-License-Identifier: AGPL-3.0-or-later
#include "ScriptCommands.h"
#include "internal/ScriptChanges.h"
#include "internal/ScriptReads.h"
#include "internal/ScriptValues.h"
#include "model/arrangement/AudioClipModel.h"
#include "model/arrangement/Outlines.h"
#include "model/arrangement/internal/Sections.h"
#include "model/base/internal/Schema.h"
#include "model/base/internal/Selection.h"
#include "model/commands/CommandRegistry.h"
#include "model/commands/internal/Undo.h"
#include "model/engine/internal/EngineContext.h"
#include "model/mixer/internal/Mixer.h"
#include "model/project/internal/ProjectContext.h"
#include "model/transport/TempoValues.h"

#include <PhaziteText/model-commands.h>
#include <PhaziteText/model-scripting.h>
#include <functional>
#include <optional>
#include <utility>
#include <vector>

namespace phazite
{
namespace words = ::phazite::text::model::scripting;
namespace params = ::phazite::text::model::scripting::parameters;
namespace categories = ::phazite::text::model::commands::categories;

namespace
{
    using Kind = CommandValue::Kind;

    CommandParameter makeParameter (const juce::String& name, Kind kind, const juce::String& description, bool required,
                                    std::optional<double> minimum = {}, std::optional<double> maximum = {})
    {
        return { .name = name, .kind = kind, .description = description, .required = required, .minimum = minimum, .maximum = maximum };
    }

    // An ID, as a whole number from 1.
    CommandParameter makeID (const juce::String& name, const juce::String& description, bool required)
    {
        return makeParameter (name, Kind::integer, description, required, 1.0);
    }

    // Words, one of the choices given.
    CommandParameter makeChoice (const juce::String& name, const juce::String& description, bool required, const juce::StringArray& choices)
    {
        auto parameter = makeParameter (name, Kind::text, description, required);
        parameter.choices = choices;
        return parameter;
    }

    // A list of IDs, each named as item says.
    CommandParameter makeIDs (const juce::String& name, const juce::String& description, bool required, const juce::String& item,
                              const juce::String& itemDescription)
    {
        auto parameter = makeParameter (name, Kind::list, description, required);
        parameter.parts = { makeID (item, itemDescription, true) };
        return parameter;
    }

    // A beat, or a length in beats, from 0 to the most beats a song holds (Schema.h: maxBeats).
    CommandParameter makeBeats (const juce::String& name, const juce::String& description, bool required)
    {
        return makeParameter (name, Kind::number, description, required, 0.0, schema::maxBeats);
    }

    // A note as note.write takes one.
    CommandParameter makeNote()
    {
        auto note = makeParameter ("note", Kind::record, params::note, true);
        note.parts = { makeParameter ("pitch", Kind::integer, params::pitch, true, 0.0, 127.0),
                       makeBeats ("start", params::noteStart, true), makeBeats ("length", params::noteLength, true),
                       makeParameter ("velocity", Kind::integer, params::velocity, false, 1.0, 127.0) };
        return note;
    }

    // not user text in the block below: the kinds a script gives
    juce::StringArray getTrackKinds()
    {
        return { "track", "folder", "return" };
    }

    juce::StringArray getDeviceKinds()
    {
        return { "instrument", "effect" };
    }

    juce::StringArray getTrackPlaces()
    {
        return { "before", "after", "into" };
    }

    juce::StringArray getOutlineIDs()
    {
        juce::StringArray ids;

        for (const auto& outline : getBuiltInOutlines())
            ids.add (outline.id);

        return ids;
    }

    // The lists most commands name what they act on by, and how far into a long list a read starts.
    CommandParameter makeTracks (const juce::String& description, bool required)
    {
        return makeIDs ("tracks", description, required, "track", params::track);
    }

    CommandParameter makeClips()
    {
        return makeIDs ("clips", params::clips, true, "clip", params::clip);
    }

    CommandParameter makeFrom()
    {
        return makeParameter ("from", Kind::integer, params::from, false, 0.0);
    }

    CommandParameter makeListOf (const juce::String& name, const juce::String& description, CommandParameter item)
    {
        auto list = makeParameter (name, Kind::list, description, true);
        list.parts = { std::move (item) };
        return list;
    }

    // A parameter as device.setParameters takes one, and a note as note.change does.
    CommandParameter makeParameterValue()
    {
        auto entry = makeParameter ("entry", Kind::record, params::parameterValue, true);
        entry.parts = { makeParameter ("parameter", Kind::text, params::parameter, true),
                        makeParameter ("value", Kind::number, params::value, false),
                        makeParameter ("text", Kind::text, params::text, false) };
        return entry;
    }

    CommandParameter makeNoteChange()
    {
        auto note = makeParameter ("note", Kind::record, params::noteChange, true);
        note.parts = { makeID ("note", params::noteID, true), makeParameter ("pitch", Kind::integer, params::pitch, false, 0.0, 127.0),
                       makeBeats ("start", params::noteStart, false), makeBeats ("length", params::noteLength, false),
                       makeParameter ("velocity", Kind::integer, params::newVelocity, false, 1.0, 127.0) };
        return note;
    }

    std::function<CommandResult (const CommandValue&)> readSong (const Selection& selection, CommandResult (*read) (const Song&))
    {
        return withSongArguments (selection, [read] (Song& song, const CommandValue&) { return read (song); });
    }
} // namespace

namespace
{
    // Reads.
    void addReads (CommandRegistry& registry, Selection& selection, const ProjectContext& context, const PluginHost& host,
                   const PresetFolders& presets)
    {
        registry.add ({ .id = "song.describe",
                        .name = words::commands::song::describe::name,
                        .category = categories::song,
                        .description = words::commands::song::describe::description,
                        .performWith = readSong (selection, script::describeSong),
                        .readsOnly = true,
                        .assistant = AssistantTools::small });

        registry.add ({ .id = "track.list",
                        .name = words::commands::track::list::name,
                        .category = categories::track,
                        .description = words::commands::track::list::description,
                        .performWith = readSong (selection, script::listTracks),
                        .readsOnly = true,
                        .assistant = AssistantTools::small });

        registry.add ({ .id = "device.list",
                        .name = words::commands::device::list::name,
                        .category = categories::device,
                        .description = words::commands::device::list::description,
                        .parameters = { makeID ("track", params::track, true) },
                        .performWith = withSongArguments (selection, script::listDevices),
                        .readsOnly = true,
                        .assistant = AssistantTools::small });

        registry.add ({ .id = "device.getParameters",
                        .name = words::commands::device::getParameters::name,
                        .category = categories::device,
                        .description = words::commands::device::getParameters::description,
                        .parameters = { makeID ("device", params::device, true),
                                        makeParameter ("search", Kind::text, params::search, false), makeFrom() },
                        .performWith = withSongArguments (selection, script::getDeviceParameters),
                        .readsOnly = true,
                        .assistant = AssistantTools::small });

        registry.add ({ .id = "device.listTypes",
                        .name = words::commands::device::listTypes::name,
                        .category = categories::device,
                        .description = words::commands::device::listTypes::description,
                        .parameters = { makeChoice ("kind", params::deviceKind, false, getDeviceKinds()) },
                        .performWith = [&host] (const CommandValue& arguments) { return script::listDeviceTypes (host, arguments); },
                        .readsOnly = true,
                        .assistant = AssistantTools::small });

        registry.add ({ .id = "device.listPads",
                        .name = words::commands::device::listPads::name,
                        .category = categories::device,
                        .description = words::commands::device::listPads::description,
                        .parameters = { makeID ("device", params::drumSampler, true) },
                        .performWith = withSongArguments (selection, script::listPads),
                        .readsOnly = true,
                        .assistant = AssistantTools::small });

        registry.add ({ .id = "preset.list",
                        .name = words::commands::preset::list::name,
                        .category = categories::device,
                        .description = words::commands::preset::list::description,
                        .parameters = { makeID ("device", params::presetDevice, true),
                                        makeParameter ("search", Kind::text, params::search, false), makeFrom() },
                        .performWith = [&context, presets] (const CommandValue& arguments)
                        { return script::listPresets (context, presets, arguments); },
                        .readsOnly = true,
                        .assistant = AssistantTools::small });

        registry.add ({ .id = "clip.list",
                        .name = words::commands::clip::list::name,
                        .category = categories::clip,
                        .description = words::commands::clip::list::description,
                        .parameters = { makeID ("track", params::clipsOfTrack, false) },
                        .performWith = withSongArguments (selection, script::listClips),
                        .readsOnly = true,
                        .assistant = AssistantTools::small });

        registry.add ({ .id = "note.list",
                        .name = words::commands::note::list::name,
                        .category = categories::note,
                        .description = words::commands::note::list::description,
                        .parameters = { makeID ("clip", params::midiClip, true), makeFrom() },
                        .performWith = withSongArguments (selection, script::listNotes),
                        .readsOnly = true,
                        .assistant = AssistantTools::small });

        registry.add ({ .id = "section.list",
                        .name = words::commands::section::list::name,
                        .category = categories::section,
                        .description = words::commands::section::list::description,
                        .performWith = readSong (selection, script::listSections),
                        .readsOnly = true,
                        .assistant = AssistantTools::small });

        registry.add ({ .id = "chord.list",
                        .name = words::commands::chord::list::name,
                        .category = categories::chords,
                        .description = words::commands::chord::list::description,
                        .performWith = readSong (selection, script::listChords),
                        .readsOnly = true,
                        .assistant = AssistantTools::small });

        registry.add ({ .id = "selection.get",
                        .name = words::commands::selection::get::name,
                        .category = categories::edit,
                        .description = words::commands::selection::get::description,
                        .performWith = withSongArguments (selection, [&selection] (Song&, const CommandValue&)
                                                          { return script::getSelected (selection); }),
                        .readsOnly = true,
                        .assistant = AssistantTools::small });
    }

    // Changes, each one undo step named after its command but where a comment says otherwise, which the registry begins: the
    // tracks',
    void addTrackChanges (CommandRegistry& registry, Selection& selection)
    {
        const auto undoTarget = undoTargetOf (selection);

        registry.add (
            { .id = "track.insert",
              .name = words::commands::track::insert::name,
              .category = categories::track,
              .description = words::commands::track::insert::description,
              .undoTarget = undoTarget,
              .parameters = { makeParameter ("name", Kind::text, params::insertName, false), makeID ("after", params::insertAfter, false),
                              makeChoice ("kind", params::insertKind, false, getTrackKinds()) },
              .performWith = withSongArguments (selection, script::insertTrack),
              .assistant = AssistantTools::small });

        registry.add (
            { .id = "track.rename",
              .name = words::commands::track::rename::name,
              .category = categories::track,
              .description = words::commands::track::rename::description,
              .undoTarget = undoTarget,
              .parameters = { makeID ("track", params::track, true), makeParameter ("name", Kind::text, params::renameName, true) },
              .performWith = withSongArguments (selection, script::renameTrack),
              .assistant = AssistantTools::small });

        // Mute and solo are never undo steps (CLAUDE.md: what is deliberately not one), so these have no undo target.
        registry.add ({ .id = "track.setMute",
                        .name = words::commands::track::setMute::name,
                        .category = categories::track,
                        .description = words::commands::track::setMute::description,
                        .parameters = { makeTracks (params::tracks, true), makeParameter ("muted", Kind::boolean, params::muted, true) },
                        .performWith = withSongArguments (selection, script::setTracksMuted),
                        .assistant = AssistantTools::small });

        registry.add ({ .id = "track.setSolo",
                        .name = words::commands::track::setSolo::name,
                        .category = categories::track,
                        .description = words::commands::track::setSolo::description,
                        .parameters = { makeTracks (params::tracks, true), makeParameter ("soloed", Kind::boolean, params::soloed, true) },
                        .performWith = withSongArguments (selection, script::setTracksSoloed),
                        .assistant = AssistantTools::full });

        registry.add ({ .id = "track.setVolume",
                        .name = words::commands::track::setVolume::name,
                        .category = categories::track,
                        .description = words::commands::track::setVolume::description,
                        .undoTarget = undoTarget,
                        .parameters = { makeID ("track", params::track, true),
                                        makeParameter ("volume", Kind::number, params::volume, false, lowestVolume, highestVolume),
                                        makeParameter ("pan", Kind::number, params::pan, false, -1.0, 1.0) },
                        .performWith = withSongArguments (selection, script::setTrackVolume),
                        .assistant = AssistantTools::small });

        registry.add ({ .id = "track.delete",
                        .name = words::commands::track::deleteCommand::name,
                        .category = categories::track,
                        .description = words::commands::track::deleteCommand::description,
                        .undoTarget = undoTarget,
                        .needsPluginStates = true,
                        .parameters = { makeTracks (params::tracks, true) },
                        .performWith = withSongArguments (selection, script::deleteTracks),
                        .assistant = AssistantTools::small });

        registry.add ({ .id = "track.duplicate",
                        .name = words::commands::track::duplicate::name,
                        .category = categories::track,
                        .description = words::commands::track::duplicate::description,
                        .undoTarget = undoTarget,
                        .needsPluginStates = true,
                        .parameters = { makeTracks (params::tracks, true) },
                        .performWith = withSongArguments (selection, script::duplicateTracks),
                        .assistant = AssistantTools::full });

        registry.add ({ .id = "track.group",
                        .name = words::commands::track::group::name,
                        .category = categories::track,
                        .description = words::commands::track::group::description,
                        .undoTarget = undoTarget,
                        .parameters = { makeTracks (params::tracks, true), makeParameter ("name", Kind::text, params::folderName, false) },
                        .performWith = withSongArguments (selection, script::groupTracks),
                        .assistant = AssistantTools::full });

        registry.add ({ .id = "track.ungroupFolder",
                        .name = words::commands::track::ungroupFolder::name,
                        .category = categories::track,
                        .description = words::commands::track::ungroupFolder::description,
                        .undoTarget = undoTarget,
                        .needsPluginStates = true,
                        .parameters = { makeID ("folder", params::folder, true) },
                        .performWith = withSongArguments (selection, script::ungroupFolder),
                        .assistant = AssistantTools::full });

        registry.add ({ .id = "track.move",
                        .name = words::commands::track::move::name,
                        .category = categories::track,
                        .description = words::commands::track::move::description,
                        .undoTarget = undoTarget,
                        .parameters = { makeTracks (params::tracks, true), makeID ("target", params::moveTarget, true),
                                        makeChoice ("place", params::movePlace, false, getTrackPlaces()) },
                        .performWith = withSongArguments (selection, script::moveTracks),
                        .assistant = AssistantTools::full });
    }

    // the devices' and the presets',
    void addDeviceChanges (CommandRegistry& registry, Selection& selection, ProjectContext& context, const PluginHost& host,
                           const PresetFolders& presets)
    {
        const auto undoTarget = undoTargetOf (selection);

        registry.add (
            { .id = "device.insert",
              .name = words::commands::device::insert::name,
              .category = categories::device,
              .description = words::commands::device::insert::description,
              .undoTarget = undoTarget,
              .parameters = { makeID ("track", params::track, true), makeParameter ("type", Kind::text, params::deviceType, true) },
              .performWith = withSongArguments (selection, [&host] (Song& song, const CommandValue& arguments)
                                                { return script::insertDevice (song, host, arguments); }),
              .assistant = AssistantTools::small });

        registry.add (
            { .id = "device.setParameters",
              .name = words::commands::device::setParameters::name,
              .category = categories::device,
              .description = words::commands::device::setParameters::description,
              .undoTarget = undoTarget,
              .parameters = { makeID ("device", params::device, true), makeListOf ("parameters", params::values, makeParameterValue()) },
              .performWith = withSongArguments (selection, script::setParameters),
              .assistant = AssistantTools::small });

        registry.add ({ .id = "device.setOn",
                        .name = words::commands::device::setOn::name,
                        .category = categories::device,
                        .description = words::commands::device::setOn::description,
                        .undoTarget = undoTarget,
                        .parameters = { makeID ("device", params::device, true), makeParameter ("on", Kind::boolean, params::on, true) },
                        .performWith = withSongArguments (selection, script::switchDevice),
                        .assistant = AssistantTools::small });

        registry.add ({ .id = "device.remove",
                        .name = words::commands::device::remove::name,
                        .category = categories::device,
                        .description = words::commands::device::remove::description,
                        .undoTarget = undoTarget,
                        .needsPluginStates = true,
                        .parameters = { makeID ("device", params::device, true) },
                        .performWith = withSongArguments (selection, script::removeDevice),
                        .assistant = AssistantTools::small });

        // Its step is loadPresetInto()'s own, named after the preset, which may come after its sounds are copied in.
        registry.add (
            { .id = "preset.load",
              .name = words::commands::preset::load::name,
              .category = categories::device,
              .description = words::commands::preset::load::description,
              .needsPluginStates = true,
              .parameters = { makeID ("device", params::presetDevice, true), makeParameter ("preset", Kind::text, params::preset, true) },
              .performWith = [&context, presets] (const CommandValue& arguments)
              { return script::loadPreset (context, presets, arguments); },
              .assistant = AssistantTools::small });

        registry.add ({ .id = "device.move",
                        .name = words::commands::device::move::name,
                        .category = categories::device,
                        .description = words::commands::device::move::description,
                        .undoTarget = undoTarget,
                        .parameters = { makeID ("device", params::device, true),
                                        makeParameter ("index", Kind::integer, params::deviceIndex, true, 0.0) },
                        .performWith = withSongArguments (selection, script::moveDevice),
                        .assistant = AssistantTools::full });

        registry.add ({ .id = "device.makeContainer",
                        .name = words::commands::device::makeContainer::name,
                        .category = categories::device,
                        .description = words::commands::device::makeContainer::description,
                        .undoTarget = undoTarget,
                        .needsPluginStates = true,
                        .parameters = { makeIDs ("devices", params::devices, true, "device", params::device),
                                        makeParameter ("name", Kind::text, params::containerName, false) },
                        .performWith = withSongArguments (selection, script::makeContainer),
                        .assistant = AssistantTools::full });

        registry.add ({ .id = "device.dissolveContainer",
                        .name = words::commands::device::dissolveContainer::name,
                        .category = categories::device,
                        .description = words::commands::device::dissolveContainer::description,
                        .undoTarget = undoTarget,
                        .needsPluginStates = true,
                        .parameters = { makeID ("container", params::container, true) },
                        .performWith = withSongArguments (selection, script::dissolveContainer),
                        .assistant = AssistantTools::full });
    }

    // the clips' and their notes',
    void addClipChanges (CommandRegistry& registry, Selection& selection)
    {
        const auto undoTarget = undoTargetOf (selection);

        registry.add (
            { .id = "clip.move",
              .name = words::commands::clip::move::name,
              .category = categories::clip,
              .description = words::commands::clip::move::description,
              .undoTarget = undoTarget,
              .parameters = { makeClips(), makeBeats ("start", params::moveStart, false), makeID ("track", params::moveTrack, false) },
              .performWith = withSongArguments (selection, script::moveClips),
              .assistant = AssistantTools::small });

        registry.add ({ .id = "clip.duplicate",
                        .name = words::commands::clip::duplicate::name,
                        .category = categories::clip,
                        .description = words::commands::clip::duplicate::description,
                        .undoTarget = undoTarget,
                        .parameters = { makeClips(), makeBeats ("start", params::copyStart, false),
                                        makeParameter ("times", Kind::integer, params::times, false, 1.0, 64.0),
                                        makeParameter ("aliases", Kind::boolean, params::aliases, false) },
                        .performWith = withSongArguments (selection, script::duplicateClips),
                        .assistant = AssistantTools::small });

        registry.add ({ .id = "clip.delete",
                        .name = words::commands::clip::deleteCommand::name,
                        .category = categories::clip,
                        .description = words::commands::clip::deleteCommand::description,
                        .undoTarget = undoTarget,
                        .parameters = { makeClips() },
                        .performWith = withSongArguments (selection, script::deleteClips),
                        .assistant = AssistantTools::small });

        registry.add ({ .id = "clip.split",
                        .name = words::commands::clip::split::name,
                        .category = categories::clip,
                        .description = words::commands::clip::split::description,
                        .undoTarget = undoTarget,
                        .parameters = { makeClips(), makeBeats ("at", params::splitAt, true) },
                        .performWith = withSongArguments (selection, script::splitClips),
                        .assistant = AssistantTools::full });

        registry.add ({ .id = "clip.trim",
                        .name = words::commands::clip::trim::name,
                        .category = categories::clip,
                        .description = words::commands::clip::trim::description,
                        .undoTarget = undoTarget,
                        .parameters = { makeID ("clip", params::clip, true), makeBeats ("start", params::trimStart, false),
                                        makeBeats ("end", params::trimEnd, false) },
                        .performWith = withSongArguments (selection, script::trimClip),
                        .assistant = AssistantTools::full });

        registry.add ({ .id = "clip.rename",
                        .name = words::commands::clip::rename::name,
                        .category = categories::clip,
                        .description = words::commands::clip::rename::description,
                        .undoTarget = undoTarget,
                        .parameters = { makeClips(), makeParameter ("name", Kind::text, params::clipName, true) },
                        .performWith = withSongArguments (selection, script::renameClips),
                        .assistant = AssistantTools::full });

        registry.add ({ .id = "clip.setMute",
                        .name = words::commands::clip::setMute::name,
                        .category = categories::clip,
                        .description = words::commands::clip::setMute::description,
                        .undoTarget = undoTarget,
                        .parameters = { makeClips(), makeParameter ("muted", Kind::boolean, params::muted, true) },
                        .performWith = withSongArguments (selection, script::setClipsMuted),
                        .assistant = AssistantTools::full });

        registry.add ({ .id = "clip.unlink",
                        .name = words::commands::clip::unlink::name,
                        .category = categories::clip,
                        .description = words::commands::clip::unlink::description,
                        .undoTarget = undoTarget,
                        .parameters = { makeClips() },
                        .performWith = withSongArguments (selection, script::makeClipsUnique),
                        .assistant = AssistantTools::full });

        registry.add ({ .id = "clip.setAudio",
                        .name = words::commands::clip::setAudio::name,
                        .category = categories::clip,
                        .description = words::commands::clip::setAudio::description,
                        .undoTarget = undoTarget,
                        .parameters = { makeID ("clip", params::audioClip, true),
                                        makeParameter ("gain", Kind::number, params::gain, false, minClipGain, maxClipGain),
                                        makeParameter ("pitch", Kind::number, params::clipPitch, false, -maxClipPitch, maxClipPitch),
                                        makeParameter ("reversed", Kind::boolean, params::reversed, false),
                                        makeParameter ("followsTempo", Kind::boolean, params::followsTempo, false),
                                        makeParameter ("fadeIn", Kind::number, params::fadeIn, false, 0.0, schema::maxSeconds),
                                        makeParameter ("fadeOut", Kind::number, params::fadeOut, false, 0.0, schema::maxSeconds),
                                        makeChoice ("fadeShape", params::fadeShape, false, script::getFadeShapeNames()) },
                        .performWith = withSongArguments (selection, script::setClipAudio),
                        .assistant = AssistantTools::full });

        registry.add ({ .id = "note.write",
                        .name = words::commands::note::write::name,
                        .category = categories::note,
                        .description = words::commands::note::write::description,
                        .undoTarget = undoTarget,
                        .parameters = { makeListOf ("notes", params::notes, makeNote()), makeID ("clip", params::writeClip, false),
                                        makeID ("track", params::writeTrack, false), makeBeats ("start", params::writeStart, false),
                                        makeParameter ("replace", Kind::boolean, params::replace, false) },
                        .performWith = withSongArguments (selection, script::writeNotes),
                        .assistant = AssistantTools::small });

        registry.add (
            { .id = "note.change",
              .name = words::commands::note::change::name,
              .category = categories::note,
              .description = words::commands::note::change::description,
              .undoTarget = undoTarget,
              .parameters = { makeID ("clip", params::midiClip, true), makeListOf ("notes", params::noteChanges, makeNoteChange()) },
              .performWith = withSongArguments (selection, script::changeNotes),
              .assistant = AssistantTools::small });

        registry.add (
            { .id = "note.delete",
              .name = words::commands::note::deleteCommand::name,
              .category = categories::note,
              .description = words::commands::note::deleteCommand::description,
              .undoTarget = undoTarget,
              .parameters = { makeID ("clip", params::midiClip, true), makeIDs ("notes", params::noteIDs, true, "note", params::noteID) },
              .performWith = withSongArguments (selection, script::deleteNotes),
              .assistant = AssistantTools::small });
    }

    // the sections',
    void addSectionChanges (CommandRegistry& registry, Selection& selection)
    {
        const auto undoTarget = undoTargetOf (selection);

        registry.add ({ .id = "section.insert",
                        .name = words::commands::section::insert::name,
                        .category = categories::section,
                        .description = words::commands::section::insert::description,
                        .undoTarget = undoTarget,
                        .parameters = { makeParameter ("name", Kind::text, params::sectionName, true),
                                        makeBeats ("start", params::sectionStart, true), makeBeats ("length", params::sectionLength, true),
                                        makeChoice ("role", params::role, false, getSectionRoles()) },
                        .performWith = withSongArguments (selection, script::insertSection),
                        .assistant = AssistantTools::small });

        registry.add ({ .id = "section.rename",
                        .name = words::commands::section::rename::name,
                        .category = categories::section,
                        .description = words::commands::section::rename::description,
                        .undoTarget = undoTarget,
                        .parameters = { makeID ("section", params::sectionID, true),
                                        makeParameter ("name", Kind::text, params::newSectionName, true) },
                        .performWith = withSongArguments (selection, script::renameSection),
                        .assistant = AssistantTools::small });

        registry.add ({ .id = "section.delete",
                        .name = words::commands::section::deleteCommand::name,
                        .category = categories::section,
                        .description = words::commands::section::deleteCommand::description,
                        .undoTarget = undoTarget,
                        .parameters = { makeIDs ("sections", params::sections, true, "section", params::sectionID) },
                        .performWith = withSongArguments (selection, script::deleteSections),
                        .assistant = AssistantTools::small });

        registry.add ({ .id = "section.move",
                        .name = words::commands::section::move::name,
                        .category = categories::section,
                        .description = words::commands::section::move::description,
                        .undoTarget = undoTarget,
                        .parameters = { makeID ("section", params::sectionID, true), makeID ("before", params::beforeSection, false) },
                        .performWith = withSongArguments (selection, script::moveSection),
                        .assistant = AssistantTools::full });

        registry.add ({ .id = "section.duplicate",
                        .name = words::commands::section::duplicate::name,
                        .category = categories::section,
                        .description = words::commands::section::duplicate::description,
                        .undoTarget = undoTarget,
                        .parameters = { makeID ("section", params::sectionID, true),
                                        makeParameter ("aliases", Kind::boolean, params::aliases, false) },
                        .performWith = withSongArguments (selection, script::duplicateSection),
                        .assistant = AssistantTools::full });

        registry.add ({ .id = "section.lay",
                        .name = words::commands::section::lay::name,
                        .category = categories::section,
                        .description = words::commands::section::lay::description,
                        .undoTarget = undoTarget,
                        .parameters = { makeChoice ("outline", params::outline, true, getOutlineIDs()) },
                        .performWith = withSongArguments (selection, script::layOutSections),
                        .assistant = AssistantTools::full });
    }

    // and how the song plays.
    void addSongChanges (CommandRegistry& registry, Selection& selection)
    {
        const auto undoTarget = undoTargetOf (selection);

        registry.add ({ .id = "transport.setTempo",
                        .name = words::commands::transport::setTempo::name,
                        .category = categories::transport,
                        .description = words::commands::transport::setTempo::description,
                        .undoTarget = undoTarget,
                        // not user text: an argument's name
                        .parameters = { makeParameter ("bpm", Kind::number, params::bpm, true, minTempo, maxTempo) },
                        .performWith = withSongArguments (selection, script::setTempo),
                        .assistant = AssistantTools::small });

        registry.add ({ .id = "key.set",
                        .name = words::commands::key::set::name,
                        .category = categories::chords,
                        .description = words::commands::key::set::description,
                        .undoTarget = undoTarget,
                        .parameters = { makeChoice ("root", params::root, true, script::getRootNames()),
                                        makeChoice ("scale", params::scale, true, script::getScaleNames()),
                                        makeTracks (params::keyTracks, false), makeBeats ("start", params::keyStart, false) },
                        .performWith = withSongArguments (selection, script::setKey),
                        .assistant = AssistantTools::small });

        // Playing and the loop are no part of a version, so these need no undo step, nor a branch of the AI's own.
        registry.add ({ .id = "transport.play",
                        .name = words::commands::transport::play::name,
                        .category = categories::transport,
                        .description = words::commands::transport::play::description,
                        .parameters = { makeBeats ("start", params::playStart, false) },
                        .performWith = withSongArguments (selection, script::play),
                        .leavesSong = true,
                        .assistant = AssistantTools::small });

        registry.add ({ .id = "transport.stop",
                        .name = words::commands::transport::stop::name,
                        .category = categories::transport,
                        .description = words::commands::transport::stop::description,
                        .performWith = withSongArguments (selection, [] (Song& song, const CommandValue&) { return script::stop (song); }),
                        .leavesSong = true,
                        .assistant = AssistantTools::small });

        registry.add ({ .id = "transport.setLoop",
                        .name = words::commands::transport::setLoop::name,
                        .category = categories::transport,
                        .description = words::commands::transport::setLoop::description,
                        .parameters = { makeParameter ("on", Kind::boolean, params::loopOn, true),
                                        makeBeats ("start", params::loopStart, false), makeBeats ("end", params::loopEnd, false) },
                        .performWith = withSongArguments (selection, script::setLoop),
                        .leavesSong = true,
                        .assistant = AssistantTools::full });
    }
} // namespace

void addScriptCommands (CommandRegistry& registry, ProjectContext& context, const PresetFolders& presets)
{
    auto& selection = getSelection (context);
    const auto& host = getPluginHost (getEngineContext (context));

    addReads (registry, selection, context, host, presets);
    addTrackChanges (registry, selection);
    addDeviceChanges (registry, selection, context, host, presets);
    addClipChanges (registry, selection);
    addSectionChanges (registry, selection);
    addSongChanges (registry, selection);
}
} // namespace phazite
