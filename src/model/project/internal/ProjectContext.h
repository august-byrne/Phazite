// SPDX-License-Identifier: AGPL-3.0-or-later
// The project context's insides (model/project/ProjectContext.h), for the model, the app and tests: the open song, what
// is selected in it, which the model's commands act on, the time range selected across tracks, what plays it, and what
// shows its devices' windows. Not for the UI.
#pragma once

#include "model/arrangement/internal/Selection.h"
#include "model/base/IDs.h"
#include "model/base/PluginIdentity.h"
#include "model/base/Song.h"
#include "model/base/internal/Selection.h"

#include <cstdint>
#include <functional>
#include <optional>
#include <vector>

namespace phazite
{
class AssistantEdits;
class AutomationWatcher;
class AudioWork;
class ClipRenders;
class ProjectContext;
class ProjectPlayer;
class Transients;
class VersionHistory;
struct Clipboard;

Song* findSong (const ProjectContext&); // the open project's song, or nullptr while none is open
Selection& getSelection (ProjectContext&);
const Selection& getSelection (const ProjectContext&);
RangeSelection& getRangeSelection (ProjectContext&);
const RangeSelection& getRangeSelection (const ProjectContext&);

// What plays the songs it opens (ProjectPlayer.h), there for as long as the context lives, or nullptr in one made without; and
// the plug-ins it knows on this computer, those scanning found, as a song names them, in their order: none without it.
ProjectPlayer* getPlayer (const ProjectContext&);
std::vector<PluginIdentity> getKnownPlugins (const ProjectContext&);

// What remembers the open song's parameter touched last (model/automation/internal/Automation.h): nullptr while no
// project is open.
AutomationWatcher* getAutomationWatcher (const ProjectContext&);

// What renders the open song's audio clips stretched, pitched or reversed (model/arrangement/internal/ClipRenders.h):
// nullptr while no project is open.
ClipRenders* getClipRenders (const ProjectContext&);

// What runs the work of the commands that read much of an audio file, in the background, for the open song
// (model/arrangement/internal/AudioWork.h).
AudioWork& getAudioWork (const ProjectContext&);

// What finds the hits in the audio files of the projects it holds (model/arrangement/internal/Transients.h), kept while it
// lives, as a file's are the same whichever project plays it.
Transients& getTransientFinder (const ProjectContext&);

// What Cut and Copy keep for Paste (model/arrangement/internal/Clipboard.h), of the open song: empty after another opens.
Clipboard& getClipboard (ProjectContext&);

// What the open project's lower panel shows its one track by (model/mixer/MixerModel.h: getShownChannel(), which reads it and
// writes nothing), written only as things happen, never as it is read: the track chosen last, a channel the selection named
// (rememberNamedChannel(), as what it names goes and as its changes are told) or the track the clip editor moved to on its
// own (followClipEditor()); and the clip the clip editor edits, which new notes go into (followClipEditor()). Both cleared
// as another project opens. And a cache of what was read last, by what it was worked out of. View state of the open
// project, which no file holds and no undo step changes. Message thread.
struct LowerPanelChoice
{
    std::optional<TrackID> kept {}; // a track, or the master (an empty ID); none until one is chosen
    ClipID target {};
    int writes = 0; // how many times either was written, which the cache is keyed by

    struct Read
    {
        std::uint64_t selectionChanges = 0; // SongSelection::getChangeCount()
        int songVersion = 0;                // ProjectContext::getSongVersion()
        int writes = 0;
        std::optional<TrackID> chosen {};
    };

    std::optional<Read> lastRead {};
};

LowerPanelChoice& getLowerPanelChoice (const ProjectContext&);

// What the selection names for the lower panel, kept (model/mixer/MixerModel.cpp): the project's context calls it as what is
// selected is about to go (Selection::setBeforeItemsGo()), so that a channel the selection named and took back before any view
// read it is kept, and as each change of the selection is told, a message later, so that one whose clip or device goes from
// the song after (deleted) is too. Adding to what is selected calls nothing at once: a Select All of thousands of clips works
// it out once. Nothing while the selection's song isn't the open one (another opening).
void rememberNamedChannel (const ProjectContext&);

// The open song's versions (model/versions/internal/VersionHistory.h): nullptr while no project is open.
VersionHistory* getVersionHistory (const ProjectContext&);

// The AI clients' sessions and what each edits (model/scripting/internal/AssistantEdits.h), every one forgotten as another
// project opens; and the listeners told that what an AI edits changed (Listener::assistantChanged()), at once.
AssistantEdits& getAssistantEdits (const ProjectContext&);
void tellAssistantChanged (const ProjectContext&);

// The listeners told that the check of the open song's mix changed (Listener::mixCheckChanged()), at once: the player's,
// which holds it.
void tellMixCheckChanged (const ProjectContext&);

// The song open now, or none: ProjectSession's (and tests'), which its project owns, and which outlives its being open
// here. Nothing of the previous song stays selected, and the clipboard is empty. Then tells the listeners.
void setSong (ProjectContext&, Song*);

// The open song made another branch's in place by apply (model/versions/internal/VersionHistory.h: finishSwitch()), which says
// whether it was. Then what holds parts of it by their IDs starts again (nothing selected, no time range, no notes in the
// editors, the parameter touched last forgotten), and its frozen tracks stay frozen only where their files hold what they
// play (model/mixer/internal/Freeze.h: FreezeKeeper::keepThrough()), while the views go on showing the same song, which
// told them what changed in it, and the clipboard keeps what it holds, to paste on this branch.
bool switchSongInPlace (ProjectContext&, const std::function<bool()>& apply);

// The sound files the open song plays looked at again, for one written again in its place by another program meanwhile: as
// Phazite comes back to the front (the app calls it). Each audio clip's file and each file a device of Phazite's own plays
// (a sampler's sound, a drum sampler's pads', a synth's oscillators' tables) has its identity read on a thread of its own
// (model/engine/AudioFiles.h: readFileIdentity()), and taken on the message thread (takeFileIdentity()): one found changed
// tells what follows the file (FileIdentityListener: its clips' tracks and the devices that play it, in a new plan; its
// waveform drawn again, its hits found again, its renders made again), and one not changed tells nothing. The message thread
// asks the disk nothing. Nothing while no project is open, or while a look is under way (isLookingAtFiles()); a project that
// closes meanwhile takes its look with it, which is never waited for: its thread ends when it has read what it reads.
void lookAgainAtFiles (ProjectContext&);
bool isLookingAtFiles (const ProjectContext&);

// For the tests: what is called on a look's thread as it starts, before it reads anything (set while none runs); and how many
// looks' threads have ended since the program started.
void setFilesLookSeam (std::function<void()>);
int countFilesLooksEnded() noexcept;

// What shows the devices' windows: a plug-in's own editor, or Phazite's editor of one of its own devices, each in a window
// of its own. The app's (src/app/PluginWindow.h), which it sets as it starts; without one (as in most tests), no device
// shows a window.
struct DeviceWindowHost
{
    virtual ~DeviceWindowHost() = default;
    virtual void show (DeviceID) = 0;
    virtual bool isOpen (DeviceID) const = 0;
    virtual bool isOpening (DeviceID) const { return false; } // shown, but not in view yet: a plug-in's whose editor is to come
    virtual void close (DeviceID) = 0;
};

void setDeviceWindows (ProjectContext&, DeviceWindowHost*);
DeviceWindowHost* getDeviceWindows (const ProjectContext&);

// What tells the user of a problem with the open song that the model can't show itself, a title and a message (a take
// kept in time with silence where its sound was lost: player/transport/internal/Take.h; a preset's sounds that weren't
// taken: model/presets/PresetModel.h): the app's, which shows it as an error (src/app/ProjectSession.h), and which it sets
// as it starts; without one (as in most tests), nothing is said. reportProblem() tells it. Message thread.
using ProblemReporter = std::function<void (const juce::String& title, const juce::String& message)>;
void setProblemReporter (ProjectContext&, ProblemReporter);
void reportProblem (const ProjectContext&, const juce::String& title, const juce::String& message);
} // namespace phazite
