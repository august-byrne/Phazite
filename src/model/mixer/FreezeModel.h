// SPDX-License-Identifier: AGPL-3.0-or-later
// Freezing a track and bouncing it in place (docs/design.md, section 18; roadmap step 2.11), by IDs, for the UI and the
// commands. Both render the track's sound to a file on a thread of their own, which the app shows in a progress window
// with Cancel (ProgressHost, model/base/Progress.h):
// - Freeze plays a track from a file in the project's Cache folder instead of its clips and its devices up to its fader,
//   stopping before a device that must hear another track's sound live (one that listens to a sidechain), so that its devices
//   take no CPU. While it is frozen, those devices' controls are off, and changing what it froze (its clips or notes, or
//   a frozen device, by undo too) unfreezes it, so that what plays is always what is shown. Freezing and unfreezing
//   aren't undo steps (a track keeps one frozen file, which a later freeze replaces), as mute and solo aren't.
// - Bounce in Place renders a track through its instrument and devices, before its fader, onto a new audio track under it,
//   in the project's Audio folder, and mutes the original (shown as it was): one undo step, "Bounce in Place".
// - Consolidate, as Ableton Live's: the clips selected on each track, from the first one's start to the last one's end, or
//   what lies in the time range selected across tracks, become one clip on each track: a MIDI clip of the notes they play,
//   and an audio clip of a file rendered from what the audio clips play there, before the track's devices (with their gain,
//   fades, pitch and stretch), in the project's Audio folder: one undo step, "Consolidate", the new clips selected. A frozen
//   track plays live again first; MIDI alone needs no render.
// Folders, buses among them, are neither frozen, bounced nor consolidated, nor is a track that others play into or send to
// frozen or bounced: its file would hold their sound.
#pragma once

#include "model/base/IDs.h"
#include "model/base/Progress.h"

#include <juce_core/juce_core.h>

#include <functional>
#include <memory>

namespace phazite
{
class CommandRegistry;
class ProjectContext;

// Whether a track plays its frozen file.
bool isFrozen (const ProjectContext&, TrackID);

// Whether a device's sound is in its track's frozen file: its controls are off, and its plug-in window shut, until the
// track is unfrozen.
bool isFrozenDevice (const ProjectContext&, DeviceID);

// Why a track can't be frozen, or bounced in place, now, as a sentence; empty if it can.
juce::String getWhyNotFreeze (const ProjectContext&, TrackID);
juce::String getWhyNotBounce (const ProjectContext&, TrackID);

//==============================================================================
// Starts freezing a track, which is frozen once its file is rendered, or bouncing it in place, whose undo step comes then:
// a render on a thread of its own while what it returns lives. It stops playback first, and lets the project play again
// when it is done. It calls back on the message thread, once, a message after the render thread has finished, with what
// came of it; deleted first, it is cancelled, without a callback, leaving the project as it was. The project must outlive
// it. Returns nothing, without calling back, if it can't start (getWhyNotFreeze(), getWhyNotBounce()).
std::unique_ptr<ProgressItem> startFreeze (ProjectContext&, TrackID, std::function<void (const juce::Result&)> onFinished);
std::unique_ptr<ProgressItem> startBounceInPlace (ProjectContext&, TrackID, std::function<void (const juce::Result&)> onFinished);

// Why the selection can't be consolidated now, as a sentence, empty if it can; and whether consolidating it renders audio.
// Starts consolidating it, whose undo step comes once its audio is rendered, a render as a freeze is; nothing, without
// calling back, if it can't start or has no audio to render (consolidateSelection() joins MIDI clips at once).
juce::String getWhyNotConsolidate (const ProjectContext&);
bool doesConsolidateRender (const ProjectContext&);
std::unique_ptr<ProgressItem> startConsolidate (ProjectContext&, std::function<void (const juce::Result&)> onFinished);

// Plays a frozen track live again, from its clips and devices. Not an undo step.
void unfreezeTrack (ProjectContext&, TrackID);

//==============================================================================
// The commands' functions, for the selected track (the first, if several are): Freeze Track, or Unfreeze Track on a frozen
// one, and Bounce in Place. Each render ends in the host, which the commands' perform hands it to.
void toggleFreeze (ProjectContext&, ProgressHost&);
bool canToggleFreeze (const ProjectContext&);
bool isSelectedTrackFrozen (const ProjectContext&);
juce::String getFreezeCommandName (const ProjectContext&);
void bounceSelectedTrack (ProjectContext&, ProgressHost&);
bool canBounceSelectedTrack (const ProjectContext&);

// Consolidate, for the selection: MIDI alone at once, audio in the host.
void consolidateSelection (ProjectContext&, ProgressHost&);
bool canConsolidateSelection (const ProjectContext&);

// The commands: track.freeze, track.bounceInPlace and clip.consolidate.
void addFreezeCommands (CommandRegistry&, ProjectContext&, ProgressHost&);
} // namespace phazite
