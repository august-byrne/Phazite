// SPDX-License-Identifier: AGPL-3.0-or-later
// The script commands' changes (ScriptCommands.h): each takes the song and its arguments as the registry checked them
// against its parameters, and gives back a record of what it made or set, by IDs as whole numbers and times in beats
// (quarter notes) from the song's start, notes' from their clip's start. Each refuses before it changes anything, with why
// (an ID that names nothing of its kind, a clip that would overlap another), and begins no undo step: the registry's step,
// named after the command, holds what it changes (setTracksMuted() alone changes the song outside the history, as mute
// always does, and setSelection() the selection alone). Nothing selects what it makes. For the model and the tests.
#pragma once

#include "model/commands/CommandRegistry.h"

namespace phazite
{
class PluginHost;
class Selection;
class Song;
} // namespace phazite

namespace phazite::script
{
// track.insert { name?, after?, kind? }: { track }. A track or a folder after the track given (at the end without one), a
// return after the returns (Mixer.h: addReturnTrack()), named as given.
CommandResult insertTrack (Song&, const CommandValue& arguments);

// track.rename { track, name }: { track, name }, the name as the song shows it then.
CommandResult renameTrack (Song&, const CommandValue& arguments);

// track.setMute { tracks, muted }: { tracks, muted }. Outside the undo history (Tracks.h: setTrackMuted()); not the master.
CommandResult setTracksMuted (Song&, const CommandValue& arguments);

// track.delete { tracks }: { tracks }, those deleted (Tracks.h: deleteTracks()); not the master.
CommandResult deleteTracks (Song&, const CommandValue& arguments);

// track.setVolume { track, volume?, pan? }: { track, volume, pan }, as set; at least one of the two.
CommandResult setTrackVolume (Song&, const CommandValue& arguments);

// device.insert { track, type }: { device, track }, the track it went on (Mixer.h: addDeviceTo()); the type as
// listDeviceTypes() gives it.
CommandResult insertDevice (Song&, const PluginHost&, const CommandValue& arguments);

// device.setParameter { device, parameter, value | text }: { value, text }, as set. A value outside the parameter's range is
// refused; a text is read as its control reads one, kept to its range (ParameterHandle::readText()), and not for a
// plug-in's, which its helper reads later.
CommandResult setParameter (Song&, const CommandValue& arguments);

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

// selection.set { tracks?, clips?, devices?, sections? }: what is selected then, as getSelected() gives it. Exactly those,
// each checked first: an ID that names nothing of its kind, or devices given with anything else (devices are selected on
// their own: Selection.h), leaves the selection as it was.
CommandResult setSelection (Selection&, const Song&, const CommandValue& arguments);
} // namespace phazite::script
