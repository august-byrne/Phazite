// SPDX-License-Identifier: AGPL-3.0-or-later
// The strip along the bottom of the window (docs/design.md, section 4), as VS Code's status bar: on the left, whether the
// project is saved, what is selected and where MIDI goes; in the middle, the hint bar (HintBar.h: what the control under
// the pointer does, or the guide's next step, and alerts such as no audio output); on the right, while the project's
// plug-ins load, how many; while clips are being stretched in the background, how far that has come, as a bar; the
// song's delay compensation, when it has some; the audio output (its sample rate and delay); Low Latency, a state of the
// audio engine set once and left (as Logic keeps it out of its control bar), lit while it is on; and how busy the engine
// is. Each item says more under the pointer, and a click on one does what it is about: saves, opens the audio or MIDI
// settings, or switches Low Latency. Items that don't fit leave the hints room, the least needed first.
// It names no branch (2026-12-12): a branch always in sight is a code tool's mark, and while music is made the bar says what
// matters now. The Versions view's branch button and the command search pick one, and the transport bar says while a
// version is open in the song's place.
#pragma once

#include "HintBar.h"
#include "model/project/ProjectContext.h"
#include "player/engine/EngineContext.h"
#include "ui/components/DisplayTicker.h"
#include "ui/input/CommandBridge.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <optional>

namespace phazite::ui
{
class StatusItem;

class StatusBar : public juce::Component,
                  private ProjectContext::Listener,
                  private CommandRegistry::Listener,
                  private juce::ChangeListener,
                  private DisplayTicker::Display
{
public:
    StatusBar (EngineContext&, CommandBridge&, ProjectContext&);
    ~StatusBar() override;

    HintBar& getHintBar() noexcept { return hintBar; }

    // Whether the open project is saved (the app knows): "Saved", "Unsaved changes", or "Not saved yet" for one that never
    // was, with how long ago its changes were autosaved, if they were (what Phazite offers back after a crash); nothing
    // while none is open.
    enum class SaveState
    {
        none,
        saved,
        unsaved,
        neverSaved
    };

    // While several autosaves in a row have failed, until one works, it says so in the warning colour, in sight until then
    // (the owner's UX audit, 2026-11-12: a dialog told it once).
    void showSaveState (SaveState, std::optional<juce::Time> lastAutosave = std::nullopt, bool autosaveFailed = false);
    void showAudioOutput (const EngineContext::AudioOutput&); // when the audio devices change

    // What the items show now (empty for one that doesn't show), for tests.
    juce::String getSaveText() const;
    juce::String getSelectionText() const;
    juce::String getMidiText() const;
    juce::String getRenderText() const;
    juce::String getPluginsLoadingText() const; // "Loading 2 plug-ins", while the project's plug-ins load
    double getRenderProgress() const;           // the bar's, from 0 to 1
    juce::String getDelayText() const;
    juce::String getAudioText() const;
    juce::String getCpuText() const;
    juce::Button& getLowLatencySwitch() noexcept; // which shows whether Low Latency is on (its toggle state)

    // Puts the current shortcuts into the tooltips; call after adding commands or changing keymap.
    void refreshTooltips();

    // Brings what its ticks show up to date now: the CPU, the renders, the plug-ins loading, where MIDI goes and the delay
    // compensation. For tests.
    void refreshNow() { tick(); }

    void paint (juce::Graphics&) override;
    void resized() override;

private:
    EngineContext& engine;
    CommandBridge& commands;
    ProjectContext& context;
    HintBar hintBar;
    std::unique_ptr<StatusItem> saveItem, selectionItem, midiItem, renderItem, pluginsItem, delayItem, audioItem, lowLatencyItem, cpuItem;
    int shownCpu = -1;         // the percentage shown, to repaint only on changes
    double polledDelay = -1.0; // the engine's delay as the delay shown was worked out, to work it out again only on changes
    bool polledLowLatency = false;
    int shownLowLatency = -1; // whether Low Latency shows on (1) or off (0), to change the switch only on changes

    void showSelection();
    void showMidi();
    void showRenders();
    void showPluginsLoading();
    void showDelay();
    void showLowLatency();
    juce::String describeCpu() const; // what the CPU's number is, and the tracks that take the most of it

    void projectChanged() override;
    void songChanged (const SongChanges&) override;
    void commandAdded (const Command&) override {}
    void commandInvoked (const Command&) override;                   // what it made that its name doesn't say, in the hint bar
    void changeListenerCallback (juce::ChangeBroadcaster*) override; // the selection, or the range selected
    // About four times a second (every eighth tick of the displays' ticker) while it shows.
    void tick() override;
};
} // namespace phazite::ui
