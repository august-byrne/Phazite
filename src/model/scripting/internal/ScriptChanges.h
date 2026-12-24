// SPDX-License-Identifier: AGPL-3.0-or-later
// The script commands' changes (ScriptCommands.h): each takes the song and its arguments as the registry checked them
// against its parameters, and gives back a record of what it made or set, by IDs as whole numbers and times in beats
// (quarter notes) from the song's start, notes' from their clip's start. Each refuses before it changes anything, with why
// (an ID that names nothing of its kind, a clip that would overlap another), and begins no undo step: the registry's step,
// named after the command, holds what it changes. Mute and solo alone change the song outside the history, as they always
// do, and play(), stop() and setLoop() change nothing a version holds. Nothing selects what it makes. For the model and the
// tests. The tracks', the sections' and the song's own are in ScriptChanges.cpp, the clips' and their notes' in
// ScriptClipChanges.cpp, the devices' and the presets' in ScriptDeviceChanges.cpp.
#pragma once

#include "model/commands/CommandRegistry.h"
#include "model/presets/PresetModel.h"

#include <juce_core/juce_core.h>

namespace phazite
{
class PluginHost;
class ProjectContext;
class Song;
} // namespace phazite

namespace phazite::script
{
// track.insert { name?, after?, kind? }: { track }. A track or a folder after the track given (at the end without one), a
// return after the returns (Mixer.h: addReturnTrack()), named as given.
CommandResult insertTrack (Song&, const CommandValue& arguments);

// track.rename { track, name }: { track, name }, the name as the song shows it then.
CommandResult renameTrack (Song&, const CommandValue& arguments);

// track.setMute { tracks, muted }: { tracks, muted }, and track.setSolo { tracks, soloed }: { tracks, soloed }. Outside the
// undo history (Tracks.h: setTrackMuted()); not the master.
CommandResult setTracksMuted (Song&, const CommandValue& arguments);
CommandResult setTracksSoloed (Song&, const CommandValue& arguments);

// track.delete { tracks }: { tracks }, those deleted (Tracks.h: deleteTracks()); not the master.
CommandResult deleteTracks (Song&, const CommandValue& arguments);

// track.duplicate { tracks }: { tracks }, the copies (Tracks.h: duplicateTracks()). track.group { tracks, name? }: { track },
// the new folder, a bus (groupIntoFolder()). track.ungroupFolder { folder }: { tracks }, those taken out of it. None takes the
// master.
CommandResult duplicateTracks (Song&, const CommandValue& arguments);
CommandResult groupTracks (Song&, const CommandValue& arguments);
CommandResult ungroupFolder (Song&, const CommandValue& arguments);

// track.move { tracks, target, place? }: { tracks }: before the target, after it (without a place) or into it, a folder
// (Tracks.h: moveTracksTo()).
CommandResult moveTracks (Song&, const CommandValue& arguments);

// track.setVolume { track, volume?, pan? }: { track, volume, pan }, as set; at least one of the two.
CommandResult setTrackVolume (Song&, const CommandValue& arguments);

// device.insert { track, type }: { device, track }, the track it went on (Mixer.h: addDeviceTo()); the type as
// listDeviceTypes() gives it.
CommandResult insertDevice (Song&, const PluginHost&, const CommandValue& arguments);

// device.setParameters { device, parameters: [ { parameter, value | text } ] }: { device, parameters: [ { parameter, value,
// text } ] }, each as set, all of them or none. A value outside its parameter's range is refused; a text is read as its
// control reads one, kept to its range (ParameterHandle::readText()), and not for a plug-in's, which its helper reads later.
CommandResult setParameters (Song&, const CommandValue& arguments);

// device.remove { device }: { device }: a container with what it holds, a chain unless it is its container's last.
// device.setOn { device, on }: { device, on }; not a chain, which has no switch. device.move { device, index }: { device,
// index }, its place then among the devices beside it, from 0 (its channel's, its chain's, or its container's chains).
CommandResult removeDevice (Song&, const CommandValue& arguments);
CommandResult switchDevice (Song&, const CommandValue& arguments);
CommandResult moveDevice (Song&, const CommandValue& arguments);

// device.makeContainer { devices, name? }: { device }, the container (Containers.h: groupIntoContainer()); and
// device.dissolveContainer { container }: { devices }, those back on its track (ungroupContainer()).
CommandResult makeContainer (Song&, const CommandValue& arguments);
CommandResult dissolveContainer (Song&, const CommandValue& arguments);

// preset.load { device, preset }: { device, preset }: a preset by its name as listPresets() gives it, put into the device in
// a step of its own named after it (PresetModel.h: loadPresetInto()), so the registry begins none. One whose sounds are
// copied into the project goes in once they are, after this returns (AudioWork.h): an AI gets its answer then
// (AssistantEdits.h). Refused where its sound pack isn't installed.
CommandResult loadPreset (ProjectContext&, const PresetFolders&, const CommandValue& arguments);

// clip.move { clips, start?, track? }: { clips }: all as far as the earliest goes to start, with the automation under those
// that stay on their track (Clips.h: nudgeClips()), or onto a track that can hold them. clip.duplicate { clips,
// start?, times?, aliases? }: { clips }, the copies, each time after the one before by what the clips span, with the
// automation under them. Both refused where a clip would lie on another. clip.delete { clips }: { clips }, leaving the gap.
CommandResult moveClips (Song&, const CommandValue& arguments);
CommandResult duplicateClips (Song&, const CommandValue& arguments);
CommandResult deleteClips (Song&, const CommandValue& arguments);

// clip.split { clips, at }: { clips }, the new right-hand parts. clip.trim { clip, start?, end? }: { clip, start, length } as
// it is then. clip.rename { clips, name }, clip.setMute { clips, muted } and clip.unlink { clips } (Clips.h:
// makeClipsUnique()): { clips }.
CommandResult splitClips (Song&, const CommandValue& arguments);
CommandResult trimClip (Song&, const CommandValue& arguments);
CommandResult renameClips (Song&, const CommandValue& arguments);
CommandResult setClipsMuted (Song&, const CommandValue& arguments);
CommandResult makeClipsUnique (Song&, const CommandValue& arguments);

// clip.setAudio { clip, gain?, pitch?, reversed?, followsTempo?, fadeIn?, fadeOut?, fadeShape? }: { clip, gain, pitch,
// reversed }, as set; and the names of the shapes, as the fade commands give them (PlaylistValues.h).
CommandResult setClipAudio (Song&, const CommandValue& arguments);
const juce::StringArray& getFadeShapeNames();

// note.change { clip, notes: [ { note, pitch?, start?, length?, velocity? } ] } and note.delete { clip, notes }: { clip, notes
// }, how many: notes the clip plays, by their IDs as listNotes() gives them; all of them, or none where one isn't there.
CommandResult changeNotes (Song&, const CommandValue& arguments);
CommandResult deleteNotes (Song&, const CommandValue& arguments);

// note.write { notes, clip | track, start?, replace? }: { clip, notes }, how many notes it wrote. Into a MIDI clip, which
// grows into the room after it for notes past its end (Notes.h: addNotes()), its notes taken away first with replace; or
// into a new MIDI clip on a track that can hold one (Clips.h: canTrackHold()), from start (the end of the track's last clip
// without it), as many whole bars long as its notes need, at least one, refused where it would overlap a clip.
CommandResult writeNotes (Song&, const CommandValue& arguments);

// transport.setTempo { bpm }: { bpm }, the tempo at the song's start as set (Tempo.h: setTempo()).
CommandResult setTempo (Song&, const CommandValue& arguments);

// key.set { root, scale, tracks?, start? }: { key, root, scale }. The tracks' key (Notes.h: setTrackKeys()), or, without
// tracks, the chord lane's from start (Chords.h: setLaneKey()).
CommandResult setKey (Song&, const CommandValue& arguments);

// section.insert { name, start, length, role? }: { section }. Refused where it would overlap a section; nothing moves.
CommandResult insertSection (Song&, const CommandValue& arguments);

// section.rename { section, name }: { section, name }. section.delete { sections }: { sections }, with what is in them on every
// track, what comes after moved back. section.move { section, before? }: { section, start }, before another or to the end.
// section.duplicate { section, aliases? }: { section }, the copy right after it. (Sections.h.)
CommandResult renameSection (Song&, const CommandValue& arguments);
CommandResult deleteSections (Song&, const CommandValue& arguments);
CommandResult moveSection (Song&, const CommandValue& arguments);
CommandResult duplicateSection (Song&, const CommandValue& arguments);

// section.lay { outline }: the sections as listSections() gives them, in place of those there were (Outlines.h: applyOutline()).
CommandResult layOutSections (Song&, const CommandValue& arguments);

// transport.play { start? }: { start }, where playback starts. transport.stop: { playhead }, back where it started.
// transport.setLoop { on, start?, end? }: { on, start, end }. (Playback.h.)
CommandResult play (Song&, const CommandValue& arguments);
CommandResult stop (Song&);
CommandResult setLoop (Song&, const CommandValue& arguments);
} // namespace phazite::script
