// SPDX-License-Identifier: AGPL-3.0-or-later
#include "AppCommands.h"
#include "model/arrangement/internal/Clipboard.h"
#include "model/arrangement/internal/Outlines.h"
#include "model/arrangement/internal/Sections.h"
#include "model/arrangement/internal/Tracks.h"
#include "model/automation/AutomationModel.h"
#include "model/commands/CommandRegistry.h"
#include "model/commands/internal/UndoCommands.h"
#include "model/engine/internal/EngineContext.h"
#include "model/midi/MidiLinkModel.h"
#include "model/mixer/FreezeModel.h"
#include "model/mixer/internal/Containers.h"
#include "model/mixer/internal/Mixer.h"
#include "model/project/ProjectContext.h"
#include "model/project/internal/ProjectContext.h"
#include "model/scripting/AssistantEdits.h"
#include "model/scripting/ScriptCommands.h"
#include "model/transport/internal/Capture.h"
#include "model/transport/internal/Metronome.h"
#include "model/transport/internal/Playback.h"
#include "model/transport/internal/Recording.h"
#include "model/transport/internal/Tempo.h"
#include "ui/playlist/TrackHeights.h"

namespace phazite
{
void addSongCommands (CommandRegistry& registry, ProjectContext& context, ProgressHost& host)
{
    auto& selection = getSelection (context);
    auto& range = getRangeSelection (context);
    auto& engine = getEngineContext (context);

    addUndoCommands (registry, selection);
    addTransportCommands (registry, selection, getPlaybackHost (engine));
    addSelectionCommands (registry, selection, range, &context);
    addClipboardCommands (registry, context);
    addTrackCommands (registry, selection);
    ui::addTrackViewCommands (registry, context); // right after the model's: the order decides key ties and lists
    addSectionCommands (registry, selection);
    addOutlineCommands (registry, selection);
    addMixerCommands (registry, selection);
    addFreezeCommands (registry, context, host);
    addContainerCommands (registry, selection);
    addAutomationCommands (registry, context);
    addMidiLinkCommands (registry, context);
    addLoopCommands (registry, selection, range);
    addMetronomeCommands (registry, selection, getAudioIO (engine));
    addTempoCommands (registry, selection);
    addRecordingCommands (registry, selection, getAudioIO (engine));
    addCaptureCommands (registry, selection);
    addScriptCommands (registry, selection, getPluginHost (engine)); // they take arguments, and people's lists skip them
    addAssistantCommands (registry, context);                        // Stop AI Editing
}
} // namespace phazite
