// SPDX-License-Identifier: AGPL-3.0-or-later
// Freezing a track and bouncing it in place (docs/design.md, section 18; roadmap step 2.11), by IDs, for the UI and the
// commands. Both render the track's sound to a file on a thread of their own, which the app shows in a progress window
// with Cancel (TrackRenderHost):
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
// Returns, buses and folders are neither frozen nor bounced, nor consolidated.
#pragma once

#include "model/base/IDs.h"

#include <juce_core/juce_core.h>

#include <functional>
#include <memory>
#include <optional>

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
// What a render (a freeze, a bounce, a consolidation, an export) waits for, for the window that shows it: a plug-in that has
// kept a block (or its channel for the render's rate) longer than a hang takes live, by name, and for how long. A render
// waits for a plug-in for as long as it takes, as it may only be slow (known bug 42): the user decides, by the window's
// Cancel.
struct RenderWait
{
    juce::String plugin;
    double seconds = 0.0;
};

// Something in progress that the progress window can show (TrackRenderHost: the app's window, with Cancel), one at a
// time, the others waiting their turn: a render (a freeze, a bounce, a consolidation, an export as DAWproject) or a wait
// (for the plug-ins' states, the versions' writes, the project's own work: a first save's copy shows through its wait).
// What renders unseen is one too (an old version's bounce, which its history holds). It goes on while whoever holds it
// keeps it; deleting it before it has ended cancels it, without a callback. Delete it on the message thread.
class ProgressItem
{
public:
    ProgressItem() = default;
    virtual ~ProgressItem() = default;

    virtual juce::String getTitle() const = 0; // what it does: "Freezing Bass", "Finishing the versions of Song"
    virtual float getProgress() const = 0;     // from 0 to 1; below 0 while no end is known (JUCE's bar shows it busy)

    // A plug-in a render has waited for longer than a hang takes live, for its window to name (RenderWait); none for none.
    virtual std::optional<RenderWait> getWait() const { return {}; }

    // A second way out of its window but Cancel, which stops it: its button's name (none for none), and what it does then
    // (a command's wait for the plug-ins' states: Go On Without Them).
    virtual juce::String getGoOnName() const { return {}; }
    virtual void goOn() {}

    // Its progress window's Cancel, before the window deletes it: what goes on as its window goes (work that holds the
    // window, model/arrangement/internal/AudioWork.h) is cancelled only so; the others cancel as they are deleted.
    virtual void cancel() {}

    // Whether it is a wait the window holds its input for (the plug-ins' states, a song read from the versions:
    // ProjectContext::holdForWork()) rather than a render: Escape is its Cancel, and the keys that run while a mouse button is
    // down (play and stop, the tools, the zoom) run meanwhile.
    virtual bool isHold() const { return false; }

private:
    JUCE_DECLARE_NON_COPYABLE (ProgressItem)
};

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
// What shows what is in progress (ProgressItem) while it goes on: the app's progress window, with Cancel, or a test's.
class TrackRenderHost
{
public:
    virtual ~TrackRenderHost() = default;

    // Takes something in progress (a render that has started, or a wait): it goes on while the host keeps it, shown or
    // waiting its turn, and deleting it cancels it.
    virtual void runRender (std::unique_ptr<ProgressItem>) = 0;

    // What the host took has ended (item: which, told apart by itself from others with the same title; the host may delete
    // it here), or a render couldn't start (item: none, as the host took nothing): its title ("Freezing Bass"), and what came
    // of it, with why it failed.
    virtual void renderFinished (const ProgressItem* item, const juce::String& title, const juce::Result&) = 0;

    // A render that wrote a file for the user (an export as DAWproject) has, after renderFinished(): where it is, to show.
    virtual void renderWrote (const juce::String& /*title*/, const juce::File&) {}

    // Whether it runs a render now: one at a time (the app's window is modal), so the work that shows its progress after a
    // second waits until it doesn't (model/arrangement/internal/AudioWork.h).
    virtual bool isShowingRender() const { return false; }
};

// The commands' functions, for the selected track (the first, if several are): Freeze Track, or Unfreeze Track on a frozen
// one, and Bounce in Place. Each render ends in the host, which the commands' perform hands it to.
void toggleFreeze (ProjectContext&, TrackRenderHost&);
bool canToggleFreeze (const ProjectContext&);
bool isSelectedTrackFrozen (const ProjectContext&);
juce::String getFreezeCommandName (const ProjectContext&);
void bounceSelectedTrack (ProjectContext&, TrackRenderHost&);
bool canBounceSelectedTrack (const ProjectContext&);

// Consolidate, for the selection: MIDI alone at once, audio in the host.
void consolidateSelection (ProjectContext&, TrackRenderHost&);
bool canConsolidateSelection (const ProjectContext&);

// The commands: track.freeze, track.bounceInPlace and clip.consolidate.
void addFreezeCommands (CommandRegistry&, ProjectContext&, TrackRenderHost&);
} // namespace phazite
