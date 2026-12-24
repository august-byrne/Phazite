// SPDX-License-Identifier: AGPL-3.0-or-later
#include "ScriptCommands.h"
#include "internal/ScriptChanges.h"
#include "internal/ScriptReads.h"
#include "internal/ScriptValues.h"
#include "model/arrangement/internal/Sections.h"
#include "model/base/internal/Schema.h"
#include "model/base/internal/Selection.h"
#include "model/commands/CommandRegistry.h"
#include "model/commands/internal/Undo.h"
#include "model/mixer/internal/Mixer.h"
#include "model/transport/TempoValues.h"

#include <PhaziteText/model-commands.h>
#include <PhaziteText/model-scripting.h>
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
} // namespace

void addScriptCommands (CommandRegistry& registry, Selection& selection, const PluginHost& host)
{
    const auto undoTarget = undoTargetOf (selection);
    const auto listTypesName = juce::String (words::commands::device::listTypes::name);

    //==============================================================================
    // Reads.
    registry.add (
        { .id = "song.describe",
          .name = words::commands::song::describe::name,
          .category = categories::song,
          .description = words::commands::song::describe::description,
          .performWith = withSongArguments (selection, [] (Song& song, const CommandValue&) { return script::describeSong (song); }),
          .readsOnly = true,
          .assistant = AssistantTools::small });

    registry.add (
        { .id = "track.list",
          .name = words::commands::track::list::name,
          .category = categories::track,
          .description = words::commands::track::list::description,
          .performWith = withSongArguments (selection, [] (Song& song, const CommandValue&) { return script::listTracks (song); }),
          .readsOnly = true,
          .assistant = AssistantTools::small });

    registry.add ({ .id = "device.list",
                    .name = words::commands::device::list::name,
                    .category = categories::device,
                    .description = words::commands::device::list::description,
                    .parameters = { makeID ("track", params::track, true) },
                    .performWith = withSongArguments (selection, [] (Song& song, const CommandValue& arguments)
                                                      { return script::listDevices (song, arguments); }),
                    .readsOnly = true,
                    .assistant = AssistantTools::small });

    registry.add ({ .id = "device.getParameters",
                    .name = words::commands::device::getParameters::name,
                    .category = categories::device,
                    .description = words::commands::device::getParameters::description,
                    .parameters = { makeID ("device", params::device, true) },
                    .performWith = withSongArguments (selection, [] (Song& song, const CommandValue& arguments)
                                                      { return script::getDeviceParameters (song, arguments); }),
                    .readsOnly = true,
                    .assistant = AssistantTools::small });

    registry.add ({ .id = "clip.list",
                    .name = words::commands::clip::list::name,
                    .category = categories::clip,
                    .description = words::commands::clip::list::description,
                    .parameters = { makeID ("track", params::clipsOfTrack, false) },
                    .performWith = withSongArguments (selection, [] (Song& song, const CommandValue& arguments)
                                                      { return script::listClips (song, arguments); }),
                    .readsOnly = true,
                    .assistant = AssistantTools::small });

    registry.add ({ .id = "note.list",
                    .name = words::commands::note::list::name,
                    .category = categories::note,
                    .description = words::commands::note::list::description,
                    .parameters = { makeID ("clip", params::midiClip, true) },
                    .performWith = withSongArguments (selection, [] (Song& song, const CommandValue& arguments)
                                                      { return script::listNotes (song, arguments); }),
                    .readsOnly = true,
                    .assistant = AssistantTools::small });

    registry.add (
        { .id = "section.list",
          .name = words::commands::section::list::name,
          .category = categories::section,
          .description = words::commands::section::list::description,
          .performWith = withSongArguments (selection, [] (Song& song, const CommandValue&) { return script::listSections (song); }),
          .readsOnly = true,
          .assistant = AssistantTools::small });

    registry.add (
        { .id = "chord.list",
          .name = words::commands::chord::list::name,
          .category = categories::chords,
          .description = words::commands::chord::list::description,
          .performWith = withSongArguments (selection, [] (Song& song, const CommandValue&) { return script::listChords (song); }),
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

    registry.add ({ .id = "device.listTypes",
                    .name = listTypesName,
                    .category = categories::device,
                    .description = words::commands::device::listTypes::description (words::commands::device::insert::name),
                    .parameters = { makeChoice ("kind", params::deviceKind, false, getDeviceKinds()) },
                    .performWith = [&host] (const CommandValue& arguments) { return script::listDeviceTypes (host, arguments); },
                    .readsOnly = true,
                    .assistant = AssistantTools::small });

    //==============================================================================
    // Changes, each one undo step named after its command (but mute's), which the registry begins.
    registry.add (
        { .id = "track.insert",
          .name = words::commands::track::insert::name,
          .category = categories::track,
          .description = words::commands::track::insert::description,
          .undoTarget = undoTarget,
          .parameters = { makeParameter ("name", Kind::text, params::insertName, false), makeID ("after", params::insertAfter, false),
                          makeChoice ("kind", params::insertKind, false, getTrackKinds()) },
          .performWith = withSongArguments (selection, [] (Song& song, const CommandValue& arguments)
                                            { return script::insertTrack (song, arguments); }),
          .assistant = AssistantTools::small });

    registry.add ({ .id = "track.rename",
                    .name = words::commands::track::rename::name,
                    .category = categories::track,
                    .description = words::commands::track::rename::description,
                    .undoTarget = undoTarget,
                    .parameters = { makeID ("track", params::track, true), makeParameter ("name", Kind::text, params::renameName, true) },
                    .performWith = withSongArguments (selection, [] (Song& song, const CommandValue& arguments)
                                                      { return script::renameTrack (song, arguments); }),
                    .assistant = AssistantTools::small });

    // Mute is never an undo step (CLAUDE.md: what is deliberately not one), so this command has no undo target.
    registry.add ({ .id = "track.setMute",
                    .name = words::commands::track::setMute::name,
                    .category = categories::track,
                    .description = words::commands::track::setMute::description,
                    .parameters = { makeIDs ("tracks", params::tracks, true, "track", params::track),
                                    makeParameter ("muted", Kind::boolean, params::muted, true) },
                    .performWith = withSongArguments (selection, [] (Song& song, const CommandValue& arguments)
                                                      { return script::setTracksMuted (song, arguments); }),
                    .assistant = AssistantTools::small });

    registry.add ({ .id = "track.delete",
                    .name = words::commands::track::deleteCommand::name,
                    .category = categories::track,
                    .description = words::commands::track::deleteCommand::description,
                    .undoTarget = undoTarget,
                    .needsPluginStates = true,
                    .parameters = { makeIDs ("tracks", params::tracks, true, "track", params::track) },
                    .performWith = withSongArguments (selection, [] (Song& song, const CommandValue& arguments)
                                                      { return script::deleteTracks (song, arguments); }),
                    .assistant = AssistantTools::small });

    registry.add ({ .id = "track.setVolume",
                    .name = words::commands::track::setVolume::name,
                    .category = categories::track,
                    .description = words::commands::track::setVolume::description,
                    .undoTarget = undoTarget,
                    .parameters = { makeID ("track", params::track, true),
                                    makeParameter ("volume", Kind::number, params::volume, false, lowestVolume, highestVolume),
                                    makeParameter ("pan", Kind::number, params::pan, false, -1.0, 1.0) },
                    .performWith = withSongArguments (selection, [] (Song& song, const CommandValue& arguments)
                                                      { return script::setTrackVolume (song, arguments); }),
                    .assistant = AssistantTools::small });

    registry.add ({ .id = "device.insert",
                    .name = words::commands::device::insert::name,
                    .category = categories::device,
                    .description = words::commands::device::insert::description,
                    .undoTarget = undoTarget,
                    .parameters = { makeID ("track", params::track, true),
                                    makeParameter ("type", Kind::text, params::deviceType (listTypesName), true) },
                    .performWith = withSongArguments (selection, [&host] (Song& song, const CommandValue& arguments)
                                                      { return script::insertDevice (song, host, arguments); }),
                    .assistant = AssistantTools::small });

    registry.add (
        { .id = "device.setParameter",
          .name = words::commands::device::setParameter::name,
          .category = categories::device,
          .description = words::commands::device::setParameter::description,
          .undoTarget = undoTarget,
          .parameters = { makeID ("device", params::device, true),
                          makeParameter ("parameter", Kind::text, params::parameter (words::commands::device::getParameters::name), true),
                          makeParameter ("value", Kind::number, params::value, false),
                          makeParameter ("text", Kind::text, params::text, false) },
          .performWith = withSongArguments (selection, [] (Song& song, const CommandValue& arguments)
                                            { return script::setParameter (song, arguments); }),
          .assistant = AssistantTools::small });

    auto notes = makeParameter ("notes", Kind::list, params::notes, true);
    notes.parts = { makeNote() };

    registry.add ({ .id = "note.write",
                    .name = words::commands::note::write::name,
                    .category = categories::note,
                    .description = words::commands::note::write::description,
                    .undoTarget = undoTarget,
                    .parameters = { std::move (notes), makeID ("clip", params::writeClip, false),
                                    makeID ("track", params::writeTrack, false), makeBeats ("start", params::writeStart, false),
                                    makeParameter ("replace", Kind::boolean, params::replace, false) },
                    .performWith = withSongArguments (selection, [] (Song& song, const CommandValue& arguments)
                                                      { return script::writeNotes (song, arguments); }),
                    .assistant = AssistantTools::small });

    registry.add (
        { .id = "transport.setTempo",
          .name = words::commands::transport::setTempo::name,
          .category = categories::transport,
          .description = words::commands::transport::setTempo::description,
          .undoTarget = undoTarget,
          .parameters = { makeParameter ("bpm", Kind::number, params::bpm, true, minTempo, maxTempo) }, // not user text: an argument's name
          .performWith =
              withSongArguments (selection, [] (Song& song, const CommandValue& arguments) { return script::setTempo (song, arguments); }),
          .assistant = AssistantTools::small });

    registry.add ({ .id = "key.set",
                    .name = words::commands::key::set::name,
                    .category = categories::chords,
                    .description = words::commands::key::set::description,
                    .undoTarget = undoTarget,
                    .parameters = { makeChoice ("root", params::root, true, script::getRootNames()),
                                    makeChoice ("scale", params::scale, true, script::getScaleNames()),
                                    makeIDs ("tracks", params::keyTracks, false, "track", params::track),
                                    makeBeats ("start", params::keyStart, false) },
                    .performWith = withSongArguments (selection, [] (Song& song, const CommandValue& arguments)
                                                      { return script::setKey (song, arguments); }),
                    .assistant = AssistantTools::small });

    registry.add (
        { .id = "section.insert",
          .name = words::commands::section::insert::name,
          .category = categories::section,
          .description = words::commands::section::insert::description,
          .undoTarget = undoTarget,
          .parameters = { makeParameter ("name", Kind::text, params::sectionName, true), makeBeats ("start", params::sectionStart, true),
                          makeBeats ("length", params::sectionLength, true), makeChoice ("role", params::role, false, getSectionRoles()) },
          .performWith = withSongArguments (selection, [] (Song& song, const CommandValue& arguments)
                                            { return script::insertSection (song, arguments); }),
          .assistant = AssistantTools::small });

    // Selecting is never an undo step.
    registry.add ({ .id = "selection.set",
                    .name = words::commands::selection::set::name,
                    .category = categories::edit,
                    .description = words::commands::selection::set::description,
                    .parameters = { makeIDs ("tracks", params::selectTracks, false, "track", params::track),
                                    makeIDs ("clips", params::selectClips, false, "clip", params::clip),
                                    makeIDs ("devices", params::selectDevices, false, "device", params::device),
                                    makeIDs ("sections", params::selectSections, false, "section", params::section) },
                    .performWith = withSongArguments (selection, [&selection] (Song& song, const CommandValue& arguments)
                                                      { return script::setSelection (selection, song, arguments); }),
                    .assistant = AssistantTools::full });
}
} // namespace phazite
