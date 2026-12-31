// SPDX-License-Identifier: AGPL-3.0-or-later
// What the project holds, in the left panel (docs/design.md, section 4: the Project view), laid out as VS Code's side bar lays
// out a view of several panes (SideBar), each folding under its header:
// - Notes: the song's notes, typed in place, each burst of typing one undo step, "Change Notes";
// - Listener Notes: what listeners wrote about the song on its share links, while there is or can be any (ListenerNotesPane.h);
// - Audio Files: each audio file the song plays, then each SFZ instrument its samplers play, with the tracks that play it; a
//   missing one marked so (and counted in the header's "N missing"), with its Locate... under the pointer, which takes a file
//   in its place ("Locate Audio File"; another SFZ file for an instrument, "Locate Instrument"); and, while the project's
//   folder has audio files that nothing plays, how many, with Clean Up..., which runs Clean Up Unused Audio;
// - Plug-ins: each plug-in the song holds, on its track (or the master), and what is wrong with it, if anything: crashed
//   (with its Reload under the pointer), not installed here, or off; a click selects it and shows it in the Devices view.
// - MIDI Links: each MIDI controller linked to a parameter (MIDI learn), "CC 21, Channel 1", and what it turns; a click selects
//   its device, or else its track, and shows it; its Remove under the pointer, or selected, removes the link.
// By the model's functions (model/project/ProjectContents.h) and the commands. It reads them again at its next tick after the
// song changes, and every few seconds while it shows (the plug-ins' states, which tell no one as they change). While it can't
// be seen (another view in the left panel, the panel hidden or behind a maximized one) it reads nothing and its timer rests;
// it reads everything as it comes into sight (isInSight(), SightWatcher.h). It asks nothing of the disk itself: which audio
// files are missing (MissingAudioCheck) and how many in the project's folder are unused (model/project/UnusedAudio.h:
// UnusedAudioFinder) are found in the background, showing what it knew meanwhile, and looked for again only once something
// could have changed them: it was shown, the song or its versions changed, Phazite came to the front again (files gone or
// come from outside), Clean Up deleted files, or a look Clean Up refused (the versions being read or written, an import under
// way) can run now.
#pragma once

#include "ListenerNotesPane.h"
#include "model/commands/SongGesture.h"
#include "model/midi/MidiLinkModel.h"
#include "model/project/ProjectContents.h"
#include "model/project/ProjectContext.h"
#include "model/project/UnusedAudio.h"
#include "ui/components/ListRowHover.h"
#include "ui/components/SectionHeader.h"
#include "ui/components/SightWatcher.h"
#include "ui/components/ViewTitle.h"
#include "ui/input/CommandBridge.h"
#include "ui/theme/Icons.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>
#include <memory>
#include <vector>

namespace phazite::ui
{
class ProjectView : public juce::Component,
                    private ProjectContext::Listener,
                    private juce::Timer
{
public:
    ProjectView (CommandBridge&, ProjectContext&);
    ~ProjectView() override;

    void refreshTooltips(); // with the commands' keys, after the keymap changed

    // What the model holds now, read at once, and the disk looked at again in the background (it is read again by itself after
    // changes, and every few seconds while shown).
    void refreshNow();

    // For tests: whether the disk is being looked at (which files are missing, or unused); and the check of which are missing.
    bool isLooking() const noexcept { return missingCheck.isChecking() || unusedFinder.isLooking(); }
    MissingAudioCheck& getMissingCheck() noexcept { return missingCheck; }

    // Whether Phazite is the program in front (its coming to the front again looks at the disk again): the system's answer,
    // unless this is set (the tests answer it).
    std::function<bool()> isInFront;

    // What its timer does at each tick, done now: for tests, which hold the clock a burst of typing ends by
    // (devices/core/Clock.h) and tick it as they move the clock on.
    void tickNow() { timerCallback(); }

    // Asks for the file to put in a missing one's place, and calls back with it (none if the question is cancelled): a file
    // chooser, unless this is set (the tests answer it).
    std::function<void (const ProjectAudioFile&, std::function<void (const juce::File&)>)> chooseReplacement;

    // For tests: what the lists show, a row at a time, as screen readers say it, and the parts. A missing file's Locate... and
    // a crashed plug-in's Reload show on their row under the pointer, or selected; empty while they don't show.
    juce::TextEditor& getNotesField() noexcept;
    juce::Button& getNotesSection() noexcept { return notesSection; }
    ListenerNotesPane& getListenerNotes() noexcept { return listenerNotes; } // the window's too: whose they are, and the way to one
    juce::Button& getAudioSection() noexcept { return audioSection; }
    juce::Button& getPluginSection() noexcept { return pluginSection; }
    juce::Button& getLinkSection() noexcept { return linkSection; }
    juce::ListBox& getAudioList() noexcept { return audioList; }
    juce::ListBox& getPluginList() noexcept { return pluginList; }
    juce::ListBox& getLinkList() noexcept { return linkList; }
    int getNumAudioFiles() const noexcept { return (int) audioFiles.size(); }
    int getNumPlugins() const noexcept { return (int) plugins.size(); }
    int getNumLinks() const noexcept { return (int) links.size(); }
    juce::String describeAudioFile (int row) const;
    juce::String describePlugin (int row) const;
    juce::String describeLink (int row) const;
    juce::Rectangle<int> getLocatePosition (int row) const;
    bool offersPack (int row) const; // whether a missing file's action is its pack's Download, rather than Locate...
    juce::Rectangle<int> getReloadPosition (int row) const;
    juce::Rectangle<int> getRemovePosition (int row) const;
    juce::String getEmptyLinksText() const { return emptyLinks.isVisible() ? emptyLinks.getText() : juce::String(); }
    juce::Button& getCleanUpButton() noexcept { return cleanUpButton; }
    juce::String getUnusedText() const { return unusedText.getText(); }

    // For tests: how many times it has read the model (the lists, or the notes), and whether its timer runs.
    int countReads() const noexcept { return reads; }
    bool isTicking() const noexcept { return isTimerRunning(); }

    void paint (juce::Graphics&) override;
    void resized() override;

private:
    class AudioModel;
    class PluginModel;
    class LinkModel;
    class NotesField;

    CommandBridge& commands;
    ProjectContext& context;

    ViewTitle title;
    SectionHeader notesSection, audioSection, pluginSection, linkSection;
    ListenerNotesPane listenerNotes;
    std::unique_ptr<NotesField> notesField;
    std::unique_ptr<SongGesture> notesTyping; // a burst of typing's one undo step, until a pause or the keys go elsewhere
    juce::uint32 lastTyped = 0;               // when the last key of the burst changed the notes
    juce::String notesSynced;                 // the field's text as it was last read from the song or given to it
    std::unique_ptr<AudioModel> audioModel;
    std::unique_ptr<PluginModel> pluginModel;
    std::unique_ptr<LinkModel> linkModel;
    juce::ListBox audioList, pluginList, linkList;
    std::unique_ptr<ListRowHover> audioHover, pluginHover, linkHover;
    juce::Label emptyAudio, emptyPlugins, emptyLinks, unusedText;
    juce::TextButton cleanUpButton;
    std::unique_ptr<juce::FileChooser> chooser;

    std::vector<ProjectAudioFile> audioFiles;
    std::vector<ProjectPlugin> plugins;
    std::vector<MidiLinkInfo> links;
    int unusedFiles = -1;       // none read yet
    juce::String unusedProblem; // why it can't tell which are unused (a version that can't be read whole), none while it can
    UnusedAudioFinder unusedFinder;
    MissingAudioCheck missingCheck;
    bool needsReading = true; // the song changed since the lists were read
    int ticksSinceRead = 0, reads = 0;
    bool wasInFront = false; // Phazite was the program in front at the last tick
    int deletionsSeen = 0;   // Clean Up's deletions, as many as there were at the last tick

    // While a burst of typing goes on: a press anywhere but in the notes ends it, so that what it starts is a step of its own.
    struct PressElsewhere;
    std::unique_ptr<PressElsewhere> pressElsewhere;
    bool hearsPresses = false;

    // The rows' icons and actions, drawn in each row's colours.
    TintedIcon soundIcon { Icon::sound }, instrumentIcon { Icon::instrument }, effectIcon { Icon::effect };
    TintedIcon midiIcon { Icon::midi }, locateIcon { Icon::search }, reloadIcon { Icon::reload }, removeIcon { Icon::close };
    TintedIcon downloadIcon { Icon::download }; // a missing instrument's pack's

    void read (bool look);   // the lists and the notes from the model; and, if look, the disk looked at again in the background
    bool askInFront() const; // isInFront, or the system's answer
    void readNotes();        // the notes, unless a burst of typing is going on
    void showUnused();       // how many files are unused, as the background look found it
    void notesChanged();     // typed: into the song, joining the burst's step
    void endTyping();        // the burst's step kept
    void locate (int row);
    void reload (int row);
    void showPlugin (int row);
    void removeLink (int row);
    void showLink (int row);
    bool showsAction (const juce::ListBox&, const ListRowHover&, int row) const; // under the pointer, or selected
    juce::Rectangle<int> getActionPosition (const juce::ListBox&, int row) const;

    void projectChanged() override;
    void songChanged (const SongChanges&) override;
    void versionsChanged() override { needsReading = true; } // what the versions play is in use too (UnusedAudio.h)
    void timerCallback() override;

    // Whether it could be seen when last told; told again as it, or what holds it, shows or hides.
    bool inSight = false;
    void sightChanged();
    SightWatcher sight { *this, [this] { sightChanged(); } };
};
} // namespace phazite::ui
