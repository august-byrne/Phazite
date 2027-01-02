// SPDX-License-Identifier: AGPL-3.0-or-later
#include "AppCommands.h"
#include "player/engine/internal/EngineContext.h"
#include "player/mixer/Freezing.h"
#include "player/mixer/MixCheckModel.h"
#include "player/transport/internal/Capture.h"
#include "player/transport/internal/CountIn.h"
#include "player/transport/internal/Playback.h"
#include "player/transport/internal/Recording.h"
#include "song/arrangement/internal/Clipboard.h"
#include "song/arrangement/internal/Outlines.h"
#include "song/arrangement/internal/Sections.h"
#include "song/arrangement/internal/Tracks.h"
#include "song/automation/AutomationModel.h"
#include "song/commands/CommandRegistry.h"
#include "song/commands/internal/UndoCommands.h"
#include "song/midi/MidiLinkModel.h"
#include "song/mixer/internal/Containers.h"
#include "song/mixer/internal/Mixer.h"
#include "song/project/ProjectContext.h"
#include "song/project/internal/ProjectContext.h"
#include "song/scripting/AssistantEdits.h"
#include "song/scripting/ScriptCommands.h"
#include "song/transport/internal/Loop.h"
#include "song/transport/internal/Tempo.h"
#include "ui/playlist/TrackHeights.h"

namespace phazite
{
void addSongCommands (CommandRegistry& registry, ProjectContext& context, EngineContext& engine, ProgressHost& host,
                      const PresetFolders& presets)
{
    auto& selection = getSelection (context);
    auto& range = getRangeSelection (context);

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
    addScriptCommands (registry, context, presets); // they take arguments, and people's lists skip them
    addMixCheckCommands (registry, context, host);  // Check Mix, and an assistant's two
    addAssistantCommands (registry, context);       // Stop AI Editing
}
} // namespace phazite
