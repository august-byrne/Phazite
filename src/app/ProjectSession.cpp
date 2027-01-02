// SPDX-License-Identifier: AGPL-3.0-or-later
#include "ProjectSession.h"
#include "model/arrangement/internal/AudioWork.h"
#include "model/base/BackgroundJobs.h"
#include "model/base/Progress.h"
#include "model/base/RealPath.h"
#include "model/engine/AudioFiles.h"
#include "model/project/ExampleSongs.h"
#include "model/project/UnusedAudio.h"
#include "model/project/internal/DawProject.h"
#include "model/project/internal/ExampleSongs.h"
#include "model/project/internal/MidiFileWriter.h"
#include "model/project/internal/NewProject.h"
#include "model/project/internal/ProjectContext.h"
#include "model/scripting/AssistantEdits.h"
#include "model/transport/internal/Playhead.h"
#include "model/versions/VersionsModel.h"
#include "model/versions/internal/VersionHistory.h"
#include "player/engine/internal/EngineContext.h"
#include "player/engine/internal/LiveInput.h"
#include "player/playback/internal/PlaybackSession.h"
#include "player/plugins/internal/PluginHost.h"
#include "player/plugins/internal/PluginInstances.h"
#include "player/project/internal/Export.h"
#include "player/transport/internal/AudioRecorder.h"
#include "player/transport/internal/Recording.h"
#include "player/transport/internal/TakeRecovery.h"
#include "services/Library.h"
#include "text/Text.h"
#include "ui/components/DialogKeys.h"
#include "ui/components/WindowFrame.h"
#include "ui/shell/NewProjectPanel.h"
#include "ui/theme/LookAndFeel.h"

#include <PhaziteText/app.h>
#include <PhaziteText/model-commands.h>
#include <PhaziteText/ui-components.h>
#include <PhaziteText/ui-input.h>
#include <algorithm>
#include <atomic>
#include <memory>
#include <utility>

namespace phazite
{
namespace words = ::phazite::text::app;
namespace buttons = ::phazite::text::ui::components::buttons;
namespace categories = ::phazite::text::model::commands::categories;

namespace
{
    // The name typed in the save dialog, without the project file's extension if the dialog added it.
    juce::String getChosenName (const juce::File& chosen)
    {
        return chosen.hasFileExtension (Project::fileExtension) ? chosen.getFileNameWithoutExtension() : chosen.getFileName();
    }

    // What other DAWs export (model/project/internal/DawProject.h), which Phazite imports.
    constexpr const char* dawProjectExtension = ".dawproject";

    constexpr int waitShownMilliseconds = 1000; // how long a save or a close waits for plug-ins before the window says so

    using Doing = SessionState::Doing;
    using Waiting = SessionState::Waiting;

    // A wait for the plug-ins' states, or for the versions' writes, as the progress window (ProgressHost) shows it: with
    // what title, and the window while it does; for the plug-ins' states, whether it is a command's, whose window offers to
    // go on without them or to drop the command, and whether the command was dropped. Whether the wait is over is its
    // operation's step (SessionState.h), which the window watches.
    struct StatesWait
    {
        bool forCommand = false, dropped = false;
        const ProgressItem* shown = nullptr;
        juce::String title;
    };

    // The wait as the progress window shows it: what it names, and its Cancel (the window going while the wait isn't over):
    // a save's or a close's goes on without the plug-ins still to answer (the states they gave last are kept, as for a
    // time-out); a command's is dropped, nothing done, and its window's Go On Without Them goes on (known bug 166).
    struct WaitForStates final : ProgressItem
    {
        WaitForStates (Song& s, std::shared_ptr<StatesWait> shownWait, SessionState::Watch waiting)
            : song (&s),
              wait (std::move (shownWait)),
              step (std::move (waiting))
        {
            wait->shown = this;
        }

        ~WaitForStates() override
        {
            wait->shown = nullptr;

            if (auto* waiting = song.get(); waiting != nullptr && step.isCurrent())
            {
                wait->dropped = wait->forCommand && ! goingOn;
                giveUpPluginStates (*waiting);
            }
        }

        float getProgress() const override { return -1.0f; } // no end known: JUCE's bar shows it busy
        juce::String getTitle() const override { return wait->title; }
        juce::String getGoOnName() const override
        {
            return wait->forCommand ? juce::String (words::session::work::goOnWithoutThem) : juce::String();
        }
        bool isHold() const override { return wait->forCommand; }

        void goOn() override
        {
            goingOn = true;

            if (auto* waiting = song.get(); waiting != nullptr && step.isCurrent())
                giveUpPluginStates (*waiting);
        }

        juce::WeakReference<Song> song;
        std::shared_ptr<StatesWait> wait;
        SessionState::Watch step; // the operation's wait: over once it has gone on
        bool goingOn = false;
    };

    // The wait for the versions' writes as the program quits (closeAndFinishThen()), as the progress window shows it: its
    // Cancel (the window going while the wait isn't over) goes on without the window.
    struct WaitForVersions final : ProgressItem
    {
        explicit WaitForVersions (std::shared_ptr<StatesWait> shownWait)
            : wait (std::move (shownWait))
        {
            wait->shown = this;
        }

        ~WaitForVersions() override { wait->shown = nullptr; }

        float getProgress() const override { return -1.0f; }
        juce::String getTitle() const override { return wait->title; }

        std::shared_ptr<StatesWait> wait;
    };

    // A wait for the project's own work before a command changes the song (ProjectContext::holdForWork(): a branch's song
    // read): whether it is over, what the progress window shows it as while it does, with what title, and what its Cancel
    // does.
    struct WorkWait
    {
        bool over = false;
        const ProgressItem* shown = nullptr;
        juce::String title;
        std::function<void (const juce::String& why)> cancel; // why: none for the user's Cancel
        std::function<float()> progress;                      // from 0 to 1, below 0 while it isn't known; none for none
    };

    // A wait's work cancelled through a copy of its cancel, which may let go of the work's hold (WorkShown), which lets go of
    // the wait's own (and so of what it holds, a step's ticket) as the work ends.
    void cancelWait (WorkWait& wait, const juce::String& why)
    {
        const auto cancel = wait.cancel;
        cancel (why);
    }

    // That wait as the progress window shows it after a second: its Cancel (the window going while the wait isn't over)
    // cancels the work, which then changes nothing.
    struct WaitForWork final : ProgressItem
    {
        explicit WaitForWork (std::shared_ptr<WorkWait> shownWait)
            : wait (std::move (shownWait))
        {
            wait->shown = this;
        }

        ~WaitForWork() override
        {
            wait->shown = nullptr;

            if (! wait->over && wait->cancel != nullptr)
                cancelWait (*wait, {}); // which lets go of the hold below, the window going already
        }

        float getProgress() const override { return wait->progress != nullptr ? wait->progress() : -1.0f; }
        juce::String getTitle() const override { return wait->title; }
        bool isHold() const override { return true; }

        std::shared_ptr<WorkWait> wait;
    };

    // The wait itself, while the work holds the window (its input is the session's one hold, InputHold.h, which the context
    // holds: ProjectContext::holdForWork()): its progress window, once handed to the progress queue, goes as it does, shown or
    // still waiting its turn.
    struct WorkShown final : ProjectContext::WorkHold
    {
        WorkShown (std::shared_ptr<ProgressHost*> host, std::shared_ptr<WorkWait> w)
            : progressHost (std::move (host)),
              wait (std::move (w))
        {
        }

        ~WorkShown() override
        {
            wait->over = true;
            wait->cancel = nullptr; // and what it holds (a step's ticket) let go of now, not as a timer lets go of the wait

            // The host as it is now: none once the main window has gone (it may go first, at a quit: the wait's hold lives on in
            // what keeps it, a value typed into a plug-in's control in its instance's ask, which goes with the session). It
            // deletes its window, or takes it out of the queue.
            if (auto* host = *progressHost; wait->shown != nullptr && host != nullptr)
                host->progressFinished (wait->shown, wait->title, juce::Result::ok());
        }

        std::shared_ptr<ProgressHost*> progressHost;
        std::shared_ptr<WorkWait> wait;
    };

    // The copies of a project whose file can't be read, as they come in from the thread that reads them (message thread):
    // its newest backup that reads, then its branch's last commit; the window's hold meanwhile, which only the read and the
    // message that offers them hold (its Cancel holds it weakly), let go of as either ends it; and the opening's step while it
    // reads, over once they are offered, or the read is cancelled.
    struct CopiesRead
    {
        juce::File backupFile;
        std::optional<SongState> backup;
        std::atomic<bool> stop { false }; // the read cancelled: the commit isn't read if it hasn't started
        SessionState::Ticket reading;     // message thread
        std::unique_ptr<ProjectContext::WorkHold> hold;
    };
} // namespace

ProjectSession::ProjectSession (EngineContext& engine, RecentProjects& recentProjects, juce::File projects, juce::File unsaved)
    : engineContext (engine),
      projectsFolder (getRealPath (projects)), // spelled as the file system does, as every path that comes in
      unsavedFolder (getRealPath (unsaved)),
      recent (recentProjects),
      context (engine)
{
    engineContext.addChangeListener (this);
    getSelection().addChangeListener (this);

    // What went wrong with the open song that nothing below the window can show (sound lost from a take), as an error.
    setProblemReporter (context, [this] (const juce::String& title, const juce::String& message) { showError (title, message); });

    // What reads the plug-ins' states gets them first, the session's way (gatePluginStates()).
    context.setPluginStatesGate ([this] (std::function<void (bool)> run) { gatePluginStates (std::move (run)); });

    // And what waits for the project's own work holds the window as that does (holdForWork()).
    context.setWorkHolder ([this] (const juce::String& title, ProjectContext::Cancel cancel, ProjectContext::Progress progress)
                           { return holdForWork (title, std::move (cancel), std::move (progress)); });
}

ProjectSession::~ProjectSession()
{
    // A read of a project's copies under way ends here, saying nothing: its hold let go of while what it holds lives.
    if (const auto read = std::static_pointer_cast<CopiesRead> (copiesReading.lock()))
    {
        SessionState::endIfCurrent (read->reading);
        read->stop = true;
        read->hold = nullptr;
    }

    midiWrites.waitForAll(); // what the user asked for is written, though it is told to no one now
    getSelection().removeChangeListener (this);
    engineContext.removeChangeListener (this);

    // Nothing shown as the app goes: what the project would tell as it closes (a names write that failed) is in the log only.
    if (project != nullptr)
        project->onVersionsNamesFailed = [] (const juce::String& message) { juce::Logger::writeToLog (message); };

    setProject (nullptr); // closes the project on the message thread, before the engine context goes
}

void ProjectSession::changeListenerCallback (juce::ChangeBroadcaster* source)
{
    if (project == nullptr)
        return;

    if (source == &getSelection())
        followSelectedTrack (getSelection());
    else
        routeLiveMidiInput (project->getSong()); // a MIDI input plugged in, or the audio device changed
}

bool ProjectSession::isStillFor (const SessionState::Watch& step) const
{
    // Its operation's step still, and the project it is for still open: none other since (ProjectContext::setSong() numbers
    // each, none included).
    return step.isCurrent() && step.getProjectNumber() == context.getProjectNumber();
}

bool ProjectSession::isUntitled() const
{
    return project != nullptr && projectUnsavedFolder != nullptr && project->getFile().isAChildOf (projectUnsavedFolder->getFolder());
}

bool ProjectSession::hasAutosaveFailed() const
{
    return autosaveTimer != nullptr && autosaveTimer->hasFailedRepeatedly();
}

void ProjectSession::openAtStartup (bool afterCrash, const juce::File& fileToOpen)
{
    // An untitled project that an earlier Phazite didn't close properly, such as in a crash, comes first: its changes are
    // nowhere else.
    const auto leftover = UnsavedFolder::findProjectToRestore (unsavedFolder);
    const auto opening = state.begin (Doing::opening, context.getProjectNumber());

    // Unless a file was double-clicked: then that one. The last run's crash concerns it only if it was the project open
    // then; an untitled project the crash left stays in its folder, for the next start to offer.
    if (fileToOpen != juce::File())
    {
        const auto recentProjects = recent.getProjects();
        const auto wasOpen = leftover == juce::File() && ! recentProjects.isEmpty() && recentProjects.getFirst() == fileToOpen;
        const auto openIt = [this, fileToOpen] (const Ticket& step)
        {
            if (! fileToOpen.hasFileExtension (dawProjectExtension))
            {
                openWithRestoreQuestion (fileToOpen, step); // which makes a first project if it doesn't open
                return;
            }

            SessionState::end (step); // the import is an operation of its own
            importDawProject (fileToOpen);

            if (project == nullptr) // it didn't import, and said why
                createFirstProject();
        };

        if (! afterCrash || ! wasOpen)
            openIt (opening);
        else
            openAsAskedAfterCrash (fileToOpen, opening, openIt);

        return;
    }

    const auto openAsUsual = [this, leftover] (const Ticket& step)
    {
        if (leftover != juce::File())
            askWhetherToRestore (leftover, true, [this, leftover, asking = SessionState::move (step, Waiting::answer)] (bool restore)
                                 { restoreUntitled (leftover, restore, SessionState::move (asking, Waiting::nothing)); });
        else
            openRecentOrFirst (step);
    };

    const auto recentProjects = recent.getProjects();
    const auto last = leftover != juce::File() ? leftover : (recentProjects.isEmpty() ? juce::File() : recentProjects.getFirst());

    if (! afterCrash || last == juce::File())
        openAsUsual (opening);
    else
        openAsAskedAfterCrash (last, opening, openAsUsual);
}

void ProjectSession::openAsAskedAfterCrash (const juce::File& file, const Ticket& opening, std::function<void (const Ticket&)> open)
{
    askHowToOpenAfterCrash (file,
                            [this, open = std::move (open), asking = SessionState::move (opening, Waiting::answer)] (AfterCrash choice)
                            {
                                const auto step = SessionState::move (asking, Waiting::nothing);

                                if (choice == AfterCrash::startNew)
                                {
                                    createFirstProject();
                                    SessionState::end (step);
                                    return;
                                }

                                if (choice == AfterCrash::openWithoutPlugins)
                                {
                                    state.openNextWithoutPlugins();
                                    getPluginHost (engineContext).setLoadsPlugins (false);
                                }

                                open (step);
                            });
}

void ProjectSession::askHowToOpenAfterCrash (const juce::File& file, std::function<void (AfterCrash)> callback)
{
    if (askAfterCrash != nullptr)
    {
        askAfterCrash (file, std::move (callback));
        return;
    }

    const auto options = juce::MessageBoxOptions()
                             .withIconType (juce::MessageBoxIconType::WarningIcon)
                             .withTitle (words::session::afterCrash::title)
                             .withMessage (words::session::afterCrash::message (file.getFileNameWithoutExtension()))
                             .withButton (words::session::afterCrash::openIt, 1)
                             .withButton (words::session::afterCrash::openWithPluginsOff, 2)
                             .withButton (words::session::afterCrash::startNew, 0)
                             .withAssociatedComponent (dialogParent);

    // Escape, or closing the window, answers 0, as the last button does.
    juce::AlertWindow::showAsync (
        options, [callback] (int result)
        { callback (result == 1   ? AfterCrash::open
                    : result == 2 ? AfterCrash::openWithoutPlugins
                                  : AfterCrash::startNew); });
}

void ProjectSession::openRecentOrFirst (const Ticket& opening)
{
    if (const auto projects = recent.getProjects(); ! projects.isEmpty())
    {
        openWithRestoreQuestion (projects.getFirst(), opening);
        return;
    }

    createFirstProject();
    SessionState::end (opening);
}

void ProjectSession::restoreUntitled (const juce::File& file, bool restore, const Ticket& opening)
{
    // Restored, it goes on untitled in its folder; discarded, the folder goes.
    if (auto folder = UnsavedFolder::takeOver (file); folder != nullptr && restore)
    {
        juce::String error, notRestored;

        if (auto restored = Project::open (file, true, error, &notRestored))
        {
            if (notRestored.isNotEmpty())
                showError (words::session::titles::couldntRestoreChanges, notRestored);

            // Sound files that came in after the last autosave, which a crash left out of the song, come back on tracks of
            // their own; takes where they were recorded (putBackTakes()).
            const auto recovered = UnsavedFolder::recoverUnusedAudio (restored->getSong(), findFilesOfJournals (restored->getSong()));
            setProject (std::move (restored), std::move (folder));

            if (recovered > 0)
                showNotice (words::session::titles::recordingsRecovered, words::session::messages::recovered (recovered));

            SessionState::end (opening);
            return;
        }

        showError (words::session::titles::couldntRestoreProject, error);
    }

    openRecentOrFirst (opening);
}

juce::Result ProjectSession::createUntitled (const juce::String& name, const std::function<void (Song&)>& addContent)
{
    auto folder = UnsavedFolder::create (unsavedFolder);

    if (folder == nullptr)
        return juce::Result::fail (words::session::messages::noNewProjectFolder (unsavedFolder.getFullPathName()));

    juce::String error;
    auto created = Project::create (folder->getFolder(), name, error, addContent);

    if (created == nullptr)
        return juce::Result::fail (error);

    setProject (std::move (created), std::move (folder));
    return juce::Result::ok();
}

void ProjectSession::createFirstProject()
{
    // Empty, as every new project starts (the owner, 2026-11-01): the welcome window offers the example songs.
    if (const auto result = createProject ({}); result.failed())
        showError (words::session::titles::couldntCreateProject, result.getErrorMessage());
}

void ProjectSession::openExampleSong (const juce::String& id)
{
    const auto* song = findExampleSong (id);

    if (song == nullptr)
        return;

    closeThen (
        [this, song] (bool closed)
        {
            if (! closed)
                return;

            const auto content = getExampleSongContent (song->id, Library::getDefaultFactoryPresetsFolder());

            if (const auto result = createUntitled (song->name, content); result.failed())
            {
                showError (words::session::titles::couldntOpenExample, result.getErrorMessage());
                return;
            }

            // Live MIDI follows the selection, so the computer keyboard plays the song's lead.
            if (const auto track = findExampleTrackToPlay (context, *song); track.isValid())
                context.getSongSelection().selectOnly (track);
        });
}

void ProjectSession::newProject()
{
    closeThen (
        [this] (bool closed)
        {
            if (! closed)
                return;

            auto* panel = new ui::NewProjectPanel ([this] (const NewProjectSettings& settings) { return createProject (settings); });
            panel->setSize (540, 424);

            juce::DialogWindow::LaunchOptions o;
            o.dialogTitle = words::commands::project::newCommand::name; // the command's name, as the panel's own title
            o.dialogBackgroundColour = ui::getPalette (*panel).surface;
            o.escapeKeyTriggersCloseButton = true;
            o.resizable = false;
            o.componentToCentreAround = dialogParent;
            o.associatedComponent = dialogParent; // which it stays above, and is minimised and moved with
            o.content.setOwned (panel);

            ui::giveKeysToContent (*(launchDialog != nullptr ? launchDialog (o) : ui::launchDialog (o)));
        });
}

juce::String ProjectSession::suggestName (const juce::File& folder, const juce::String& name)
{
    auto suggested = name;

    for (int n = 2; folder.getChildFile (suggested).exists(); ++n)
        suggested = name + " " + juce::String (n);

    return suggested;
}

juce::Result ProjectSession::createProject (const NewProjectSettings& settings)
{
    // What the project starts with is part of its first save, not undo steps.
    // not user text: the new project's file's and folder's name until its first save names it
    return createUntitled ("Untitled", [settings] (Song& song) { addNewProjectContent (song, settings); });
}

juce::File ProjectSession::getExportFolder() const
{
    if (project == nullptr || isUntitled())
        return projectsFolder.getSiblingFile ("Exports");

    return project->getRendersFolder();
}

void ProjectSession::openProject()
{
    fileChooser = std::make_unique<juce::FileChooser> (words::session::files::openProject, projectsFolder,
                                                       juce::String ("*") + Project::fileExtension);

    fileChooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                              [this] (const juce::FileChooser& chooser)
                              {
                                  if (const auto file = getRealPath (chooser.getResult()); file.existsAsFile())
                                      openProject (file);
                              });
}

void ProjectSession::openProject (const juce::File& file)
{
    // The open project closed first, which may ask whether to save it.
    const auto opening = state.begin (Doing::opening, context.getProjectNumber());
    closeThen (
        [this, file, closing = SessionState::move (opening, Waiting::close)] (bool closed)
        {
            if (closed)
                openWithRestoreQuestion (file, SessionState::move (closing, Waiting::nothing));
            else
                SessionState::end (closing);
        });
}

juce::File ProjectSession::findFileToOpen (const juce::String& commandLine)
{
    for (const auto& token : juce::StringArray::fromTokens (commandLine, true))
    {
        const auto argument = token.trim().unquoted();

        if (argument.isEmpty() || argument.startsWithChar ('-'))
            continue;

        if (const auto file = juce::File::getCurrentWorkingDirectory().getChildFile (argument);
            file.existsAsFile() && (file.hasFileExtension (Project::fileExtension) || file.hasFileExtension (dawProjectExtension)))
            return getRealPath (file);
    }

    return {};
}

void ProjectSession::openFile (const juce::File& file)
{
    // Not under a dialog's question, which may be about the project open now: once it has gone.
    if (juce::Component::getCurrentlyModalComponent() != nullptr)
    {
        fileWaiting = file;
        openWhenNoDialog.startTimer (100);
        return;
    }

    if (file.hasFileExtension (dawProjectExtension))
        importDawProject (file); // which asks whether to save the open project, if it replaces it
    else if (project == nullptr || file != project->getFile())
        openProject (file);
}

void ProjectSession::openFileWhenNoDialog()
{
    if (juce::Component::getCurrentlyModalComponent() != nullptr)
        return;

    openWhenNoDialog.stopTimer();
    openFile (std::exchange (fileWaiting, {}));
}

void ProjectSession::chooseRecentProject()
{
    const auto projects = recent.getProjects();
    juce::PopupMenu menu;
    menu.addSectionHeader (words::session::recent::heading);

    for (int i = 0; i < projects.size(); ++i)
        menu.addItem (i + 1, projects[i].getFileNameWithoutExtension());

    if (projects.isEmpty())
        menu.addItem (-1, words::session::recent::none, false);

    // Near the top left of the main window: the command can come from the keyboard, with the
    // pointer anywhere.
    auto options = juce::PopupMenu::Options();

    if (dialogParent != nullptr)
        options = options.withTargetScreenArea (dialogParent->getScreenBounds().withSize (1, 1).translated (80, 60));

    menu.showMenuAsync (options,
                        [this, projects] (int chosen)
                        {
                            if (chosen > 0 && chosen <= projects.size()) // 0: dismissed
                                openProject (projects[chosen - 1]);
                        });
}

void ProjectSession::saveProjectAs()
{
    if (! backToNow (context)) // Now's, never a version open in its place (docs/design/versions.md: A version open)
        return;

    if (project == nullptr)
        return;

    // What is only tried in the song (the sound generator's) goes back before the take's step would keep it, as the copy leaves
    // it out; an untitled project's first save keeps it.
    if (onProjectLeaving != nullptr && ! isUntitled() && isRecording (project->getSong()))
        onProjectLeaving();

    // The copy goes on with the take, and the project it leaves as it was saved last.
    keepRecording();

    if (isUntitled())
    {
        saveThen ([] (bool) {}); // its first save asks where it goes anyway
        return;
    }

    // A copy, next to the project at first, in a folder of its own; the project keeps its last saved version.
    const auto parentFolder = project->getFolder().getParentDirectory();
    // not user text: the copy's folder's and file's name, which its save keeps (a name saved never goes through a shown text)
    const auto copyName = project->getFile().getFileNameWithoutExtension() + " copy";
    const auto suggested = parentFolder.getChildFile (suggestName (parentFolder, copyName));

    const auto savingAs = state.begin (Doing::savingAs, context.getProjectNumber());
    chooseWhereToSave (suggested,
                       [this, asking = SessionState::move (savingAs, Waiting::answer)] (const juce::File& chosen)
                       {
                           if (chosen == juce::File() || project == nullptr)
                           {
                               SessionState::end (asking);
                               return;
                           }

                           // Copied in the background as a first save copies, the window held meanwhile; then, once the
                           // copy is whole, the project goes on in it, the unsaved changes in it.
                           copyProjectTo (
                               chosen, SessionState::move (asking, Waiting::work),
                               [this] (const juce::Result& result, const juce::File& newFile, const Ticket& step)
                               {
                                   SessionState::end (step); // what follows is at once: the copy opened

                                   if (result.failed())
                                   {
                                       showError (words::session::titles::couldntSave, result.getErrorMessage());
                                       return;
                                   }

                                   setProject (nullptr);
                                   open (newFile, false, state.begin (Doing::opening, context.getProjectNumber()));
                               },
                               [] (const Ticket& step) { SessionState::end (step); }); // cancelled: nothing more
                       });
}

void ProjectSession::copyProjectTo (const juce::File& chosen, const Ticket& working,
                                    std::function<void (const juce::Result&, const juce::File& newFile, const Ticket&)> then,
                                    std::function<void (const Ticket&)> cancelled)
{
    // Before the copy takes the song: what is only tried in it is no part of it (the sound generator's).
    if (onProjectLeaving != nullptr)
        onProjectLeaving();

    // Its versions copied whole, last, by the history's thread after what it was asked to write, as a first save copies them;
    // without a history, with the rest.
    project->setVersionsCopier (keepsVersions (context) ? makeVersionsCopier (context) : Project::VersionsCopier());
    letGoOfProjectCopy();

    // The project it comes from keeps its last saved version: Auto Save doesn't save it meanwhile (an autosave for a crash
    // may), and saves it again once the copy is over without going on in it (letGoOfProjectCopy()).
    if (autosaveTimer != nullptr)
        autosaveTimer->setAutoSave (false);

    // Cancelled (its window's Cancel, Escape, a quit), the copy goes without calling back, and what waited for it is told
    // (holdWhileCopying()). Let go of as another project opens in its place, or as the session goes, it takes what waited for
    // it along (SessionState.h: an operation whose callbacks are dropped ends).
    auto copying = project->saveCopyAs (chosen.getParentDirectory(), getChosenName (chosen),
                                        [this, then, working] (const juce::Result& result, const juce::File& newFile)
                                        {
                                            // The copy is calling back, and lets go of itself last: what comes after takes
                                            // copies.
                                            const auto next = then;
                                            const auto step = working;
                                            letGoOfProjectCopy(); // the window takes input again, its progress window gone
                                            next (result, newFile, step);
                                        });

    holdWhileCopying (std::move (copying), words::session::work::saving (juce::File::createLegalFileName (getChosenName (chosen).trim())),
                      [working, cancelled]
                      {
                          if (working.isCurrent())
                              cancelled (working);
                      });
}

void ProjectSession::holdWhileCopying (std::unique_ptr<ProgressItem> copying, const juce::String& title, std::function<void()> cancelled)
{
    if (copying == nullptr)
        return; // it couldn't begin, and said why

    // In the background, however small, the window held as for any work it waits for (ProjectContext::holdForWork()): its
    // progress window shows after a second, so a small project's copy looks as if it were done at once. Its Cancel, Escape
    // before it shows, or a quit stop the copy, leaving nothing of it, and the project stays where it was; then what waited
    // for the copy is told it was cancelled, so that the save, and a close that asked for it, end as a Cancel of theirs does.
    const auto* item = copying.get();
    projectCopy = std::move (copying);
    projectCopyHold = context.holdForWork (
        title,
        [this, cancelled] (const juce::String& why)
        {
            const auto told = cancelled; // a copy: this function may go with the hold, which letGoOfProjectCopy() lets go of
            letGoOfProjectCopy();

            if (why.isNotEmpty())
                showError (words::session::titles::didntSave, why);

            if (told != nullptr)
                told();
        },
        [item] { return item->getProgress(); });
}

void ProjectSession::letGoOfProjectCopy()
{
    projectCopyHold = nullptr; // its hold first, which lets go of its progress window
    projectCopy = nullptr;
    updateAutoSave();
}

void ProjectSession::saveProject()
{
    saveThen ([] (bool) {});
}

void ProjectSession::saveThen (std::function<void (bool saved)> callback)
{
    if (! backToNow (context)) // Now's, never a version open in its place (docs/design/versions.md: A version open)
    {
        showError (words::session::titles::couldntSave, whyNotBackToNow (context));
        callback (false);
        return;
    }

    if (project == nullptr)
    {
        callback (false);
        return;
    }

    const auto saving = state.begin (Doing::saving, context.getProjectNumber());

    // A new project is named and placed by its first save, from Documents/Phazite/Projects.
    if (isUntitled())
    {
        const auto name = project->getFile().getFileNameWithoutExtension();
        chooseWhereToSave (projectsFolder.getChildFile (suggestName (projectsFolder, name)),
                           [this, callback, asking = SessionState::move (saving, Waiting::answer)] (const juce::File& chosen)
                           {
                               if (chosen == juce::File())
                               {
                                   SessionState::end (asking);
                                   callback (false);
                               }
                               else
                               {
                                   moveUntitledTo (chosen, SessionState::move (asking, Waiting::nothing), callback);
                               }
                           });
        return;
    }

    // Every plug-in asked for its state at once, the message thread waiting for none (known bug 69); the save once they have
    // answered, or their time is up (the file keeps the state a plug-in gave before, and a notice says so).
    // A project other than the one asked for meanwhile (closed by a quit that went first) isn't saved.
    withPluginStates (saving,
                      [this, callback] (bool sameProject, const Ticket& step)
                      {
                          if (! sameProject)
                          {
                              SessionState::end (step);
                              callback (false);
                              return;
                          }

                          const auto result = project->save();

                          if (result.failed())
                              showError (words::session::titles::couldntSave, result.getErrorMessage());
                          else
                              tellOlderPluginStates (getPluginsWithOlderStates (project->getSong()));

                          if (onProjectChanged != nullptr)
                              onProjectChanged();

                          SessionState::end (step);
                          callback (result.wasOk());
                      });
}

void ProjectSession::withPluginStates (const Ticket& ticket, std::function<void (bool sameProject, const Ticket&)> then, bool all,
                                       bool forCommand)
{
    // Its plug-ins asked for their states at once, the operation waiting for them; then what comes next: at once if they are
    // in already, else a message after they are (or once the wait is given up), never as the song's plug-ins go, and only
    // while this session lives, told whether the project asked for is still the one open (isStillFor()). A wait of more than
    // a second shows in the progress window, whose Cancel goes on without the plug-ins still to answer. While the
    // computer's session ends, at once, with the states they gave last (known bug 168).
    if (state.isEnding())
    {
        then (project != nullptr, ticket);
        return;
    }

    const auto waiting = SessionState::move (ticket, Waiting::pluginStates);
    const auto wait = std::make_shared<StatesWait>();
    wait->forCommand = forCommand;
    const auto calledAt = std::make_shared<bool> (true); // while whenPluginStatesIn() hasn't returned
    const std::weak_ptr<bool> session = alive;

    const auto next = [this, waiting, wait, then]
    {
        // The wait over before its window goes, which then gives up nothing.
        const auto sameProject = ! wait->dropped && isStillFor (waiting);
        const auto after = SessionState::move (waiting, Waiting::nothing);

        if (wait->shown != nullptr && progressHost != nullptr)
            progressHost->progressFinished (wait->shown, wait->title, juce::Result::ok()); // which deletes the window

        then (sameProject, after);
    };

    whenPluginStatesIn (project->getSong(), all ? HostedPlugin::Ask::all : HostedPlugin::Ask::changedAndAnswering,
                        [session, calledAt, next] (bool)
                        {
                            if (*calledAt)
                                next();
                            else
                                juce::MessageManager::callAsync (
                                    [session, next]
                                    {
                                        if (! session.expired())
                                            next();
                                    });
                        });

    *calledAt = false;

    if (! waiting.isCurrent() || progressHost == nullptr)
        return;

    juce::Timer::callAfterDelay (waitShownMilliseconds,
                                 [this, session, watched = SessionState::Watch (waiting), wait]
                                 {
                                     if (session.expired() || ! isStillFor (watched) || progressHost == nullptr)
                                         return;

                                     // One window at a time: another wait shown already waits for the same answers.
                                     if (const auto other = std::static_pointer_cast<StatesWait> (shownWait.lock());
                                         other != nullptr && other->shown != nullptr)
                                         return;

                                     shownWait = wait;
                                     auto& song = project->getSong();
                                     wait->title = words::session::work::waitingForSettings (text::joinList (getPluginsAnswering (song)));
                                     progressHost->runProgress (std::make_unique<WaitForStates> (song, wait, watched));
                                 });
}

void ProjectSession::tellOlderPluginStates (const juce::StringArray& plugins)
{
    if (plugins.isEmpty())
        return;

    showError (words::session::titles::pluginSettingsNotSaved,
               words::session::messages::olderStates (plugins.size(), text::joinList (plugins)));
}

void ProjectSession::moveUntitledTo (const juce::File& chosen, const Ticket& saving, std::function<void (bool saved)> callback)
{
    if (! isUntitled())
    {
        SessionState::end (saving);
        callback (false);
        return;
    }

    // Its folder moves, with the files a take writes.
    keepRecording();

    // Its versions move with it, whole, copied last by the history's thread, after what it was asked to write: the initial
    // commit as a new project opens, which may come while the rest is copied (known bug 169). Without a history, with the
    // rest.
    project->setVersionsCopier (keepsVersions (context) ? makeVersionsCopier (context) : Project::VersionsCopier());

    letGoOfProjectCopy();

    // Cancelled (its window's Cancel, Escape, a quit), the copy goes without calling back, and this save calls back as not
    // saved (holdWhileCopying()), so that a close that asked for it ends as a Cancel of its question does. Let go of as
    // another project opens in its place, or as the session goes, it takes this save along, and what waited for it
    // (SessionState.h: an operation whose callbacks are dropped ends).
    const auto working = SessionState::move (saving, Waiting::work);
    auto copying = project->moveTo (chosen.getParentDirectory(), getChosenName (chosen),
                                    [this, callback, working] (const juce::Result& result)
                                    {
                                        // The copy is calling back, and lets go of itself last: what comes after takes copies.
                                        const auto then = callback;
                                        const auto step = working;
                                        const auto saved = result.wasOk();
                                        letGoOfProjectCopy(); // the window takes input again, its progress window gone

                                        if (saved)
                                        {
                                            // Its folder from now on; the untitled one goes when the project closes. It
                                            // saves itself from now on, with Auto Save.
                                            recent.add (project->getFile());
                                            updateAutoSave();

                                            if (onProjectChanged != nullptr)
                                                onProjectChanged();
                                        }
                                        else
                                        {
                                            showError (words::session::titles::couldntSave, result.getErrorMessage());
                                        }

                                        SessionState::end (step);
                                        then (saved);
                                    });

    holdWhileCopying (std::move (copying), words::session::work::saving (juce::File::createLegalFileName (getChosenName (chosen).trim())),
                      [callback, working]
                      {
                          if (SessionState::endIfCurrent (working))
                              callback (false);
                      });
}

void ProjectSession::chooseWhereToSave (const juce::File& suggested, std::function<void (const juce::File&)> callback)
{
    if (chooseSaveFile != nullptr)
    {
        chooseSaveFile (suggested, std::move (callback));
        return;
    }

    suggested.getParentDirectory().createDirectory();
    fileChooser =
        std::make_unique<juce::FileChooser> (words::session::files::saveProject, suggested, juce::String ("*") + Project::fileExtension);

    fileChooser->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles,
                              [callback] (const juce::FileChooser& chooser) { callback (getRealPath (chooser.getResult())); });
}

void ProjectSession::exportSong()
{
    if (! backToNow (context)) // Now's, never a version open in its place (docs/design/versions.md: A version open)
        return;

    if (project != nullptr && onExport != nullptr)
        onExport();
}

void ProjectSession::exportSelectedNotes()
{
    // The clips that show, those of a version open in the song's place too: nothing of the song changes.
    if (! canExportSelectedNotes (getSelection()))
        return;

    // Made now, as the song may change, and written on a thread of its own, as a drive may take its time.
    midiWrites.add (
        [this, session = std::weak_ptr<bool> (alive), host = progressHostNow, file = makeFileOfSelectedNotes (getSelection()),
         folder = getExportFolder()] (const BackgroundJobs::ShouldStop&)
        {
            juce::File written;
            const auto result = writeNewMidiFile (file, folder, written);
            juce::MessageManager::callAsync (
                [this, session, host, result, written, differences = describeDifferences (file.made)]
                {
                    if (session.expired() || *host == nullptr)
                        return;

                    const juce::String title (words::commands::clip::exportMidi::name);
                    (*host)->progressFinished (nullptr, title, result);

                    if (result.failed())
                        return;

                    (*host)->progressWrote (title, written);

                    if (! differences.isEmpty())
                        showNotice (title, differences.joinIntoString ("\n"));
                });
        });
}

void ProjectSession::setAutoSave (bool shouldAutoSave)
{
    autoSave = shouldAutoSave;
    updateAutoSave();
}

void ProjectSession::toggleAutoSave()
{
    setAutoSave (! autoSave);

    if (onAutoSaveChanged != nullptr)
        onAutoSaveChanged (autoSave);
}

void ProjectSession::updateAutoSave()
{
    if (autosaveTimer != nullptr)
        autosaveTimer->setAutoSave (autoSave && project != nullptr && ! isUntitled());
}

void ProjectSession::keepRecording()
{
    // Recording stops, as Stop stops it, keeping the take; and a take still waiting for a drag to end is placed: what a save
    // and the question to save then hold. A session that goes with a take still recording keeps nothing of it.
    auto* song = findSong (context);

    if (song == nullptr)
        return;

    if (isRecording (*song))
        stopRecording (*song);

    if (auto* session = getSession (context))
        session->placeTakesNow();
}

void ProjectSession::closeThen (std::function<void (bool)> callback)
{
    // A close of the project open now under way already (waiting for the plug-ins' states, asking, saving), or one that went
    // on to it (SessionState::moveToProject()): this one joins it, so that one question is asked, and its answer told to each.
    if (const auto joined = closers.lock();
        joined != nullptr && closeUnderWay.isUnderWay() && closeUnderWay.getProjectNumberNow() == context.getProjectNumber())
    {
        joined->push_back (std::move (callback));
        return;
    }

    auto together = std::make_shared<std::vector<std::function<void (bool)>>>();
    together->push_back (std::move (callback));
    const auto closing = state.begin (Doing::closing, context.getProjectNumber());
    refuseAssistantCalls (context, ::phazite::text::app::assistant::closing); // none runs while it closes
    closeUnderWay = closing;
    closers = together;

    closeFrom (closing,
               [together] (bool closed)
               {
                   // Each in the order asked, the list taken first: the close has ended, so a close asked for from here begins anew.
                   for (const auto& each : std::exchange (*together, {}))
                       each (closed);
               });
}

void ProjectSession::closeFrom (const Ticket& closing, std::function<void (bool)> callback)
{
    // From its start, or from its wait for the plug-ins' states, over when another project was open than the one it was for
    // (moveToProject()).
    if (! backToNow (context)) // Now's, never a version open in its place (docs/design/versions.md: A version open)
    {
        showError (words::session::titles::couldntClose, whyNotBackToNow (context));
        SessionState::end (closing);
        callback (false);
        return;
    }

    if (project == nullptr)
    {
        SessionState::end (closing);
        callback (true);
        return;
    }

    // What is only tried in the song (the sound generator's) goes back first, before a take's step would keep it: no change,
    // neither saved nor asked about.
    if (onProjectLeaving != nullptr)
        onProjectLeaving();

    keepRecording();

    // Every plug-in asked for its settings at once, rather than trusted to say they changed, the message thread waiting for
    // none (known bug 69); then what closing does with them, a close always going on: if another project is open by then
    // (a quit or an open that went first), closing that one, from the start.
    withPluginStates (closing,
                      [this, callback] (bool sameProject, const Ticket& step)
                      {
                          if (sameProject)
                              closeWithPluginStates (step, callback);
                          else
                              closeFrom (SessionState::moveToProject (step, context.getProjectNumber()), callback);
                      });
}

void ProjectSession::closeAndFinishThen (std::function<void()> callback)
{
    setProject (nullptr);

    if (countVersionsBeingFinished() == 0 || progressHost == nullptr)
    {
        callback();
        return;
    }

    // The progress window says what is being finished, until it is; its Cancel goes on at once.
    struct Finishing final : juce::Timer
    {
        std::function<void()> tick;
        void timerCallback() override { tick(); }
    };

    const auto quitting = SessionState::move (state.begin (Doing::quitting, context.getProjectNumber()), Waiting::versions);
    refuseAssistantCalls (context, ::phazite::text::app::assistant::closing); // none runs while it quits
    const auto wait = std::make_shared<StatesWait>();
    wait->title = words::session::work::finishingVersions (text::joinList (getProjectsBeingFinished()));
    progressHost->runProgress (std::make_unique<WaitForVersions> (wait));

    auto timer = std::make_unique<Finishing>();
    timer->tick = [this, wait, callback, quitting]
    {
        if (countVersionsBeingFinished() > 0 && wait->shown != nullptr)
            return;

        finishing->stopTimer(); // it goes with the session, or the next quit's
        SessionState::end (quitting);

        if (wait->shown != nullptr && progressHost != nullptr)
            progressHost->progressFinished (wait->shown, wait->title, juce::Result::ok()); // which deletes the window

        callback();
    };

    timer->startTimer (100);
    finishing = std::move (timer);
}

void ProjectSession::setSessionEnding (bool ending)
{
    // The work that holds the window cancelled first, as a quit cancels it (cancelWork()): what waited for it is told now (a
    // quit's close waiting for a first save's copy, which turns the ending off as it is told it didn't close), so that the
    // ending set after stays on for the close that comes next.
    if (ending)
        cancelWork();

    // What waits for the plug-ins goes on without those still to answer, as the progress window's Cancel does.
    state.setEnding (ending);

    if (ending && project != nullptr)
        giveUpPluginStates (project->getSong());
}

void ProjectSession::closeWithPluginStates (const Ticket& closing, std::function<void (bool)> callback)
{
    // Its plug-ins' settings as they gave them, compared with the file's (Project::checkUnsavedChanges()). An untitled song goes
    // with its folder, so that one is asked about too, though nothing changed, while a recording of it still waits there, or
    // a sound the user kept.
    if (project == nullptr || ! (project->checkUnsavedChanges() || (isUntitled() && (project->hasTakesLeft() || project->hasKeptSounds()))))
    {
        SessionState::end (closing);
        callback (true);
        return;
    }

    // With Auto Save, as in VS Code: the changes saved, nothing asked; unless the save fails, which goes on to ask.
    if (autoSave && ! isUntitled())
    {
        if (const auto result = project->save(); result.failed())
        {
            askWhetherToSave (closing, result.getErrorMessage(), std::move (callback));
        }
        else
        {
            SessionState::end (closing);
            callback (true);
        }

        return;
    }

    askWhetherToSave (closing, {}, std::move (callback));
}

void ProjectSession::askWhetherToSave (const Ticket& closing, const juce::String& saveFailed, std::function<void (bool closed)> callback)
{
    // A save that fails asks again, offering Save As; an untitled project's save dialog cancelled leaves it open.
    const auto answer = [this, callback, asking = SessionState::move (closing, Waiting::answer)] (UnsavedChanges choice)
    {
        if (project == nullptr)
        {
            SessionState::end (asking);
            callback (true);
            return;
        }

        if (choice == UnsavedChanges::save && ! isUntitled())
        {
            const auto result = project->save();

            if (onProjectChanged != nullptr)
                onProjectChanged();

            if (result.failed())
            {
                askWhetherToSave (SessionState::move (asking, Waiting::nothing), result.getErrorMessage(), callback);
            }
            else
            {
                SessionState::end (asking);
                callback (true);
            }
        }
        else if (choice == UnsavedChanges::save)
        {
            // The close waits for the save it began, which ends as the save does: not saved (where it goes, or its first save's
            // copy, cancelled), the project stays open, as at Cancel.
            saveThen (
                [callback, saving = SessionState::move (asking, Waiting::save)] (bool saved)
                {
                    SessionState::end (saving);
                    callback (saved);
                });
        }
        else if (choice == UnsavedChanges::saveAs)
        {
            saveCopyThenClose (SessionState::move (asking, Waiting::nothing), callback);
        }
        else
        {
            SessionState::end (asking);
            callback (choice == UnsavedChanges::discard); // "Don't save" closes; "Cancel" doesn't
        }
    };

    if (askToSave != nullptr)
    {
        askToSave (project->getFile(), saveFailed, answer);
        return;
    }

    const auto name = project->getFile().getFileNameWithoutExtension();
    auto options = juce::MessageBoxOptions().withIconType (juce::MessageBoxIconType::QuestionIcon).withAssociatedComponent (dialogParent);

    if (saveFailed.isEmpty())
        options = options.withTitle (words::session::askToSave::title)
                      .withMessage (words::session::askToSave::message (name))
                      .withButton (words::session::askToSave::save, 1);
    else
        options = options.withIconType (juce::MessageBoxIconType::WarningIcon)
                      .withTitle (words::session::titles::couldntSave)
                      .withMessage (describeFailedSave (saveFailed, name))
                      .withButton (words::session::askToSave::saveAs, 3);

    // Escape, or closing the window, answers 0, as Cancel does.
    juce::AlertWindow::showAsync (options.withButton (words::session::askToSave::dontSave, 2).withButton (buttons::cancel, 0),
                                  [answer] (int result)
                                  {
                                      answer (result == 1   ? UnsavedChanges::save
                                              : result == 3 ? UnsavedChanges::saveAs
                                              : result == 2 ? UnsavedChanges::discard
                                                            : UnsavedChanges::cancel);
                                  });
}

void ProjectSession::saveCopyThenClose (const Ticket& closing, std::function<void (bool closed)> callback)
{
    if (project == nullptr || isUntitled())
    {
        // An untitled project's first save asks where it goes anyway.
        saveThen (
            [callback, saving = SessionState::move (closing, Waiting::save)] (bool saved)
            {
                SessionState::end (saving);
                callback (saved);
            });
        return;
    }

    // Next to the projects at first, as the drive the project was on may be the one gone.
    chooseWhereToSave (projectsFolder.getChildFile (suggestName (projectsFolder, project->getFile().getFileNameWithoutExtension())),
                       [this, callback, asking = SessionState::move (closing, Waiting::answer)] (const juce::File& chosen)
                       {
                           if (chosen == juce::File() || project == nullptr)
                           {
                               SessionState::end (asking);
                               callback (false);
                               return;
                           }

                           // Copied as Save As copies, the window held meanwhile; the project closes once the copy is whole.
                           // Cancelled, the close calls back as not closed, as at Cancel, and the project stays open.
                           copyProjectTo (
                               chosen, SessionState::move (asking, Waiting::work),
                               [this, callback] (const juce::Result& result, const juce::File& newFile, const Ticket& step)
                               {
                                   if (result.failed())
                                   {
                                       askWhetherToSave (SessionState::move (step, Waiting::nothing), result.getErrorMessage(), callback);
                                       return;
                                   }

                                   recent.add (newFile); // where the changes are now
                                   SessionState::end (step);
                                   callback (true);
                               },
                               [callback] (const Ticket& step)
                               {
                                   SessionState::end (step);
                                   callback (false);
                               });
                       });
}

void ProjectSession::openWithRestoreQuestion (const juce::File& file, const Ticket& opening)
{
    // The open project opened again still has its own autosave, of the changes that were let go of as it closed. Until it has
    // one, what is there is still what a crash left, where that was opened as last saved.
    const auto isItsOwn = project != nullptr && project->getFile() == file && project->getLastAutosave().has_value();

    if (isItsOwn || ! Project::hasNewerAutosave (file))
        open (file, false, opening);
    else
        askWhetherToRestore (file, false, [this, file, asking = SessionState::move (opening, Waiting::answer)] (bool restore)
                             { open (file, restore, SessionState::move (asking, Waiting::nothing)); });
}

void ProjectSession::askWhetherToRestore (const juce::File& file, bool untitled, std::function<void (bool restore)> callback)
{
    if (askToRestore != nullptr)
    {
        askToRestore (file, untitled, std::move (callback));
        return;
    }

    const auto name = file.getFileNameWithoutExtension();
    const auto options = juce::MessageBoxOptions()
                             .withIconType (juce::MessageBoxIconType::QuestionIcon)
                             .withTitle (words::session::askToRestore::title)
                             .withMessage (untitled ? juce::String (words::session::askToRestore::messageUntitled (name))
                                                    : juce::String (words::session::askToRestore::message (name)))
                             .withButton (words::session::askToRestore::restore, 1)
                             .withButton (untitled ? words::session::askToRestore::discard : words::session::askToRestore::openLastSaved, 0)
                             .withAssociatedComponent (dialogParent);

    // Escape, or closing the window, answers 0, as the second button does.
    juce::AlertWindow::showAsync (options, [callback] (int result) { callback (result == 1); });
}

void ProjectSession::open (const juce::File& file, bool restoreAutosave, const Ticket& opening)
{
    juce::String error, notRestored;

    if (auto opened = Project::open (file, restoreAutosave, error, &notRestored))
    {
        setProject (std::move (opened));

        // The project before it closed with its autosave. Where that is what this one was restored from, it is written again at
        // once, in case Phazite stops again before the timer does it.
        if (project->getLastAutosave().has_value() && ! Project::getAutosaveFile (file).existsAsFile())
            project->autosaveInBackground();

        if (notRestored.isNotEmpty())
            showError (words::session::titles::couldntRestoreChanges, notRestored);

        SessionState::end (opening);
        return;
    }

    // A file there that doesn't read: its newest backup that does, or its branch's last commit, offered in its place, once
    // they are read in the background.
    if (file.existsAsFile())
    {
        readCopiesThenOffer (file, error, opening);
        return;
    }

    couldNotOpen (file, error);
    SessionState::end (opening);
}

void ProjectSession::couldNotOpen (const juce::File& file, const juce::String& error)
{
    recent.remove (file);
    showError (words::session::titles::couldntOpen, error);

    if (project == nullptr)
        createFirstProject();
}

void ProjectSession::readCopiesThenOffer (const juce::File& file, const juce::String& error, const Ticket& opening)
{
    // Known bug 184: the backups and the last commit were read on the message thread before the question showed, the commit's
    // whole song joined from the store's pieces (80-190 ms in the 32-track benchmark song, more with a long history). Now on
    // a thread of their own, the window held as for any work (InputHold.h), with a progress window after a second whose
    // Cancel, or Escape, offers what was read by then (the backup, if it was), or says the error; a quit stops it, saying
    // nothing. The project's own file and its autosave, read as it opened, are the open itself.
    const auto read = std::make_shared<CopiesRead>();
    const auto session = std::weak_ptr<bool> (alive);
    read->reading = SessionState::move (opening, Waiting::work);
    copiesReading = read;

    read->hold = context.holdForWork (words::session::work::readingCopies (file.getFileNameWithoutExtension()),
                                      [this, session, weakRead = std::weak_ptr<CopiesRead> (read), file, error] (const juce::String& why)
                                      {
                                          const auto reading = weakRead.lock();

                                          if (reading == nullptr || ! reading->reading.isCurrent())
                                              return;

                                          // A quit (why given): nothing more, the open over. A cancel: what was read, offered a
                                          // message later, once the progress window has gone.
                                          const auto offering =
                                              why.isEmpty() ? SessionState::move (reading->reading, Waiting::nothing) : Ticket();

                                          if (why.isNotEmpty())
                                              SessionState::end (reading->reading);

                                          reading->stop = true;
                                          auto hold = std::move (reading->hold); // let go of at the end of this call

                                          if (why.isEmpty())
                                              juce::MessageManager::callAsync (
                                                  [this, session, reading, file, error, offering]
                                                  {
                                                      if (! session.expired())
                                                          offerCopies (file, error, reading->backupFile, reading->backup, {}, {}, offering);
                                                  });
                                      });

    copyReads.add (
        [this, session, read, file, error, computer = getThisComputer()] (const BackgroundJobs::ShouldStop& shouldStop)
        {
            auto [backupFile, backup] = Project::readNewestBackup (file);
            juce::MessageManager::callAsync (
                [read, backupFile = backupFile, backup = backup]
                {
                    read->backupFile = backupFile;
                    read->backup = backup;
                });

            // Tests' seam: the commit's read held where it starts until let go, or cancelled (VersionHistory::holdReadsForTests).
            while (VersionHistory::holdReadsForTests.load() && ! shouldStop() && ! read->stop.load())
                juce::Thread::sleep (1);

            if (shouldStop() || read->stop.load())
                return;

            auto [commit, commitName] = readLastCommitSong (file, computer);
            juce::MessageManager::callAsync (
                [this, session, read, file, error, commit = commit, commitName = commitName]
                {
                    if (session.expired() || ! read->reading.isCurrent())
                        return;

                    const auto offering = SessionState::move (read->reading, Waiting::nothing);
                    read->hold = nullptr; // the window let go of (its progress window too) before the question shows
                    offerCopies (file, error, read->backupFile, read->backup, commit, commitName, offering);
                });
        });
}

void ProjectSession::offerCopies (const juce::File& file, const juce::String& error, const juce::File& backupFile,
                                  const std::optional<SongState>& backup, const std::optional<SongState>& commit,
                                  const juce::String& commitName, const Ticket& opening)
{
    if (! backup.has_value() && ! commit.has_value())
    {
        couldNotOpen (file, error);
        SessionState::end (opening);
        return;
    }

    Copies copies;

    if (backup.has_value())
        copies.backup = backupFile.getLastModificationTime();

    if (commit.has_value())
        copies.version = commitName;

    const auto choose =
        [this, file, backupSong = backup, commitSong = commit, asking = SessionState::move (opening, Waiting::answer)] (int choice)
    {
        if (const auto& song = choice == 1 ? backupSong : commitSong; choice != 0 && song.has_value())
        {
            setProject (Project::openWithSong (file, *song));
            SessionState::end (asking);
            return;
        }

        recent.remove (file);

        if (project == nullptr)
            createFirstProject();

        SessionState::end (asking);
    };

    askWhichCopyToOpen (error, copies, choose);
}

juce::String ProjectSession::describeFailedSave (const juce::String& error, const juce::String& project)
{
    return text::joinParagraphs ({ error, words::session::askToSave::afterFailure (project) });
}

juce::String ProjectSession::describeCopies (const juce::String& error, const Copies& copies)
{
    // A text for each of the three: the backup, the commit, or both.
    namespace said = words::session::copies;
    const auto time = copies.backup.has_value() ? copies.backup->formatted ("%d %b %Y %H:%M") : juce::String();
    const auto offer = ! copies.version.has_value()  ? juce::String (said::backupStillReads (time))
                       : ! copies.backup.has_value() ? juce::String (said::versionStillReads (*copies.version))
                                                     : juce::String (said::bothStillRead (time, *copies.version));
    return text::joinParagraphs ({ error, offer });
}

void ProjectSession::askWhichCopyToOpen (const juce::String& error, const Copies& copies, std::function<void (int)> callback)
{
    if (askWhichCopy != nullptr)
    {
        askWhichCopy (error, copies, std::move (callback));
        return;
    }

    const auto message = describeCopies (error, copies);
    auto options = juce::MessageBoxOptions()
                       .withIconType (juce::MessageBoxIconType::WarningIcon)
                       .withTitle (words::session::titles::couldntRead)
                       .withMessage (message)
                       .withAssociatedComponent (dialogParent);

    if (copies.backup.has_value())
        options = options.withButton (words::session::copies::openBackup, 1);

    if (copies.version.has_value())
        options = options.withButton (words::session::copies::openLastVersion, 2);

    // Escape, or closing the window, answers 0, as Cancel does.
    juce::AlertWindow::showAsync (options.withButton (buttons::cancel, 0), [callback] (int result) { callback (result); });
}

void ProjectSession::setProject (std::unique_ptr<Project> newProject, std::unique_ptr<UnsavedFolder> newUnsavedFolder)
{
    // A fall-back for a path that didn't keep it first (closeThen(), saveProjectAs()), before anything is dropped.
    if (project != nullptr)
        keepRecording();

    autosaveTimer = nullptr;
    letGoOfProjectCopy(); // a first save's or Save As's copy of the project closing stops, and goes

    // What holds the song (an export, a render, the devices' windows, which store what their plug-ins changed) goes while
    // it is still open and playing, before the context lets go of it.
    if (project != nullptr && onProjectClosing != nullptr)
        onProjectClosing();

    setSong (context, nullptr);

    // What is known of the closed project's files forgotten (model/engine/AudioFiles.h: forgetKnownFiles()), here, where the
    // one project the app plays is swapped, not wherever a song leaves a context (an example song is built in one of its
    // own, while this one may play): nothing that went with the project holds anything of the record, and what the next
    // one's parts need of it they find again (its first plan asks, its devices' sounds as they load).
    forgetKnownFiles();

    project = std::move (newProject);                    // the previous project closes here, deleting its autosave
    projectUnsavedFolder = std::move (newUnsavedFolder); // and then the folder it was made in, if it was untitled

    // Plug-ins load again for the next project, once the one that opens without them is open (its song in the context,
    // which makes what plays it).
    const auto pluginsWereOff = state.takeOpenWithoutPlugins();

    if (pluginsWereOff && project != nullptr)
        showNotice (
            words::session::titles::pluginsOff,
            words::session::messages::pluginsOff (project->getFile().getFileNameWithoutExtension(),
                                                  ::phazite::text::ui::input::menuPath (::phazite::text::ui::input::menus::file,
                                                                                        ::phazite::text::ui::input::submenus::openRecent)));

    if (project != nullptr)
        setSong (context, &project->getSong());

    if (pluginsWereOff)
        getPluginHost (engineContext).setLoadsPlugins (true);

    if (project != nullptr)
    {
        project->onBackupFailed = [this] (const juce::String& message) { showError (words::session::titles::noBackup, message); };
        project->onVersionsNamesFailed = [this] (const juce::String& message) { showError (words::session::titles::couldntSave, message); };
        autosaveTimer = std::make_unique<AutosaveTimer> (*project);
        autosaveTimer->onRepeatedFailures = [this]
        { showError (words::session::titles::autosaveFailed, words::session::messages::autosaveFailed (AutosaveTimer::failuresToReport)); };
        autosaveTimer->onOlderPluginStates = [this] (const juce::StringArray& plugins) { tellOlderPluginStates (plugins); };

        if (! isUntitled()) // it is in Open Recent once it is saved
            recent.add (project->getFile());

        updateAutoSave();

        routeLiveMidiInput (project->getSong()); // MIDI keyboards and the computer keyboard play it
    }

    if (onProjectChanged != nullptr)
        onProjectChanged();

    putBackTakes();
}

void ProjectSession::putBackTakes()
{
    auto* session = getSession (context);

    if (project == nullptr || session == nullptr)
        return;

    const auto takes = recoverTakes (*session, project->getIDCountAsOpened());
    const auto folder = getRecordingsFolder (project->getSong()).getFullPathName();
    project->setTakesLeft (takes.journalsLeft);

    if (! takes.tracks.isEmpty())
        showNotice (words::session::titles::recordingsRecovered, words::session::messages::takesBack (text::joinList (takes.tracks)));

    // What isn't back stays on the screen until it is closed.
    if (takes.isOneWaiting)
        showError (words::session::titles::recordingWaits,
                   isUntitled() ? words::session::messages::takeWaitsUntitled : words::session::messages::takeWaits);

    if (! takes.lostSound.isEmpty())
        showError (words::session::titles::soundNotRecovered,
                   words::session::messages::soundLost (text::joinList (takes.lostSound), folder));

    if (! takes.setAside.isEmpty())
        showError (words::session::titles::recordingLeftOut,
                   words::session::messages::takesLeftOut (mostRecoveries, text::joinList (takes.setAside), folder));

    if (! takes.notesSetAside.isEmpty())
        showError (words::session::titles::recordingLeftOut,
                   words::session::messages::notesLeftOut (mostRecoveries, text::joinList (takes.notesSetAside)));
}

void ProjectSession::showNotice (const juce::String& title, const juce::String& message)
{
    if (onNotice != nullptr)
    {
        onNotice (title, message);
        return;
    }

    juce::AlertWindow::showAsync (juce::MessageBoxOptions()
                                      .withIconType (juce::MessageBoxIconType::InfoIcon)
                                      .withTitle (title)
                                      .withMessage (message)
                                      .withButton (buttons::ok, 0)
                                      .withAssociatedComponent (dialogParent),
                                  static_cast<juce::ModalComponentManager::Callback*> (nullptr));
}

void ProjectSession::showError (const juce::String& title, const juce::String& message)
{
    juce::Logger::writeToLog (title + ": " + message);

    if (onError != nullptr)
    {
        onError (title, message);
        return;
    }

    juce::AlertWindow::showAsync (juce::MessageBoxOptions()
                                      .withIconType (juce::MessageBoxIconType::WarningIcon)
                                      .withTitle (title)
                                      .withMessage (message)
                                      .withButton (buttons::ok, 0)
                                      .withAssociatedComponent (dialogParent),
                                  static_cast<juce::ModalComponentManager::Callback*> (nullptr));
}

void ProjectSession::gatePluginStates (std::function<void (bool)> run)
{
    // Once those that said they changed have given their states, as a save asks them, the progress window showing a wait
    // of more than a second with Go On Without Them and Cancel, which drops what waits (known bug 166); not if another
    // project opened meanwhile. While it waits, the window takes no input, as it takes none once the progress window
    // shows: no mouse edit changes the song under it. What waits for the wait to be over (a close as the computer's session
    // ends) comes after it, once no command waits.
    if (project == nullptr)
    {
        run (true);
        return;
    }

    const auto command = state.begin (Doing::command, context.getProjectNumber());
    const auto held = std::make_shared<bool> (false);
    withPluginStates (
        command,
        [this, run, held, session = std::weak_ptr<bool> (alive)] (bool go, const Ticket& step)
        {
            // Let go of before what runs, on purpose: the command runs as it would have with nothing to wait for, the window's
            // input and focus its own again; a hold it begins (an import it starts) holds the window again in this same call,
            // with nothing run between the two (InputHold.h).
            if (std::exchange (*held, false) && ! session.expired())
                inputHold.releaseInput();

            run (go);

            // Over once it has run: what waits for no command to be waiting comes now, if none is.
            if (session.expired())
                return;

            SessionState::end (step);

            if (! state.isDoing (Doing::command))
                for (const auto& then : std::exchange (afterGates, {}))
                    then();
        },
        false, true);

    // Still waiting (the states not in yet): the window's one hold (InputHold.h), the same as the work that reads audio
    // files takes.
    if (command.isUnderWay())
    {
        *held = true;
        inputHold.holdInput();
    }
}

bool ProjectSession::isHoldingInput (const juce::Component* modal) const noexcept
{
    return InputHold::isHold (modal); // whichever work holds it: a wait for the plug-ins' states, or audio files' work
}

void ProjectSession::cancelWork()
{
    // Each read cancelled, the song and the branch as they were, its hold let go (which lets go of its window).
    for (const auto& w : std::exchange (workWaits, {}))
        if (const auto wait = std::static_pointer_cast<WorkWait> (w.lock()); wait != nullptr && ! wait->over && wait->cancel != nullptr)
            cancelWait (*wait, words::session::messages::stoppedClosing);

    // And an audio file's work (an import, Normalize), its reads not waited for (AudioWork.h): every kind of work that holds
    // the window, stopped by this one call, so that the close goes on.
    getAudioWork (context).giveUpAll (words::session::messages::stoppedClosing);
}

bool ProjectSession::cancelHeldWork()
{
    // Escape while the window holds, before a progress window shows (which takes its own Escape): the newest work that
    // holds it cancelled, as its window's Cancel would; a versions read's, else an audio file's.
    for (auto w = workWaits.rbegin(); w != workWaits.rend(); ++w)
        if (const auto wait = std::static_pointer_cast<WorkWait> (w->lock()); wait != nullptr && ! wait->over && wait->cancel != nullptr)
        {
            cancelWait (*wait, {});
            return true;
        }

    return getAudioWork (context).cancelFirst();
}

std::unique_ptr<ProjectContext::WorkHold> ProjectSession::holdForWork (const juce::String& title, ProjectContext::Cancel cancel,
                                                                       ProjectContext::Progress progress)
{
    // As a command's wait for the plug-ins' states holds it (gatePluginStates()): the window held at once, and the progress
    // window shown once a second has gone, unless the work is over by then.
    auto wait = std::make_shared<WorkWait>();
    wait->title = title;
    wait->cancel = std::move (cancel);
    wait->progress = std::move (progress);
    auto hold = std::make_unique<WorkShown> (progressHostNow, wait);
    std::erase_if (workWaits, [] (const std::weak_ptr<void>& w) { return w.expired(); });
    workWaits.push_back (wait);

    juce::Timer::callAfterDelay (workShownAfter,
                                 [this, session = std::weak_ptr<bool> (alive), wait]
                                 {
                                     if (! session.expired() && ! wait->over && progressHost != nullptr)
                                         progressHost->runProgress (std::make_unique<WaitForWork> (wait));
                                 });
    return hold;
}

void ProjectSession::afterPluginStatesGate (std::function<void()> then)
{
    if (isWaitingForPluginStates())
        afterGates.push_back (std::move (then));
    else
        then();
}

void ProjectSession::letGoOfProgressHost()
{
    cancelWork(); // what holds the window told first, while the host is there to take the windows' progress back
    progressHost = nullptr;
    *progressHostNow = nullptr;
}

void ProjectSession::addCommands (CommandRegistry& registry, ProgressHost& host)
{
    progressHost = &host;
    *progressHostNow = &host;

    // A command that reads the plug-ins' states runs once they are in, as everything does that reads them (the context's
    // gate: gatePluginStates()).
    registry.setPluginStatesGate ([this] (std::function<void (bool)> run) { context.withPluginStates (std::move (run)); });
    registry.setBusyCheck ([this] { return context.isHoldingForWork(); });

    // Help > Example Songs, each as a new untitled project.
    for (const auto& song : getExampleSongs())
    {
        const juce::String id (song.id);
        registry.add ({ .id = "help.example." + id,
                        .name = words::commands::help::example::name (std::string_view (song.name)),
                        .category = categories::help,
                        .description = words::commands::help::example::description (std::string_view (song.description)),
                        .synonyms = phazite::splitSynonyms (words::commands::help::example::synonyms),
                        .perform = [this, id] { openExampleSong (id); } });
    }

    registry.add ({ .id = "project.new",
                    .name = words::commands::project::newCommand::name,
                    .category = categories::project,
                    .description = words::commands::project::newCommand::description,
                    .synonyms = phazite::splitSynonyms (words::commands::project::newCommand::synonyms),
                    .perform = [this] { newProject(); } });

    registry.add ({ .id = "project.open",
                    .name = words::commands::project::open::name,
                    .category = categories::project,
                    .description = words::commands::project::open::description,
                    .synonyms = phazite::splitSynonyms (words::commands::project::open::synonyms),
                    .perform = [this] { openProject(); } });

    registry.add ({ .id = "project.openRecent",
                    .name = words::commands::project::openRecent::name,
                    .category = categories::project,
                    .description = words::commands::project::openRecent::description,
                    .synonyms = phazite::splitSynonyms (words::commands::project::openRecent::synonyms),
                    .perform = [this] { chooseRecentProject(); } });

    registry.add ({ .id = "project.saveAs",
                    .name = words::commands::project::saveAs::name,
                    .category = categories::project,
                    .description = words::commands::project::saveAs::description,
                    .synonyms = phazite::splitSynonyms (words::commands::project::saveAs::synonyms),
                    .perform = [this] { saveProjectAs(); },
                    .isEnabled = [this] { return project != nullptr; },
                    .needsPluginStates = true });

    registry.add ({ .id = "project.save",
                    .name = words::commands::project::save::name,
                    .category = categories::project,
                    .description = words::commands::project::save::description,
                    .synonyms = phazite::splitSynonyms (words::commands::project::save::synonyms),
                    .perform = [this] { saveProject(); },
                    .isEnabled = [this] { return project != nullptr; } });

    registry.add ({ .id = "project.autoSave",
                    .name = words::commands::project::autoSave::name,
                    .category = categories::project,
                    .description = words::commands::project::autoSave::description,
                    .synonyms = phazite::splitSynonyms (words::commands::project::autoSave::synonyms),
                    .perform = [this] { toggleAutoSave(); },
                    .isTicked = [this] { return isAutoSaving(); } });

    // Save Version: the project saved first, asking where for an untitled one, then a version of its song; a switch to
    // another branch saves it after (model/versions/VersionsModel.h).
    addVersionCommands (registry, context, [this] (std::function<void (bool)> then) { saveThen (std::move (then)); }, host);

    registry.add ({ .id = "project.export",
                    .name = words::commands::project::exportCommand::name,
                    .category = categories::project,
                    .description = words::commands::project::exportCommand::description,
                    .synonyms = phazite::splitSynonyms (words::commands::project::exportCommand::synonyms),
                    .perform = [this] { exportSong(); },
                    .isEnabled = [this] { return project != nullptr && canExport (project->getSong()); } });

    registry.add ({ .id = "clip.exportMidi",
                    .name = words::commands::clip::exportMidi::name,
                    .category = categories::clip,
                    .description = words::commands::clip::exportMidi::description,
                    .synonyms = phazite::splitSynonyms (words::commands::clip::exportMidi::synonyms),
                    .perform = [this] { exportSelectedNotes(); },
                    .isEnabled = [this] { return canExportSelectedNotes (getSelection()); } });

    registry.add ({ .id = "project.cleanUpAudio",
                    .name = words::commands::project::cleanUpAudio::name,
                    .category = categories::project,
                    .description = words::commands::project::cleanUpAudio::description,
                    .synonyms = phazite::splitSynonyms (words::commands::project::cleanUpAudio::synonyms),
                    .perform = [this] { cleanUpAudio(); },
                    .isEnabled = [this] { return canCleanUpAudio (context) && ! isUntitled(); } });

    registry.add ({ .id = "project.importDawProject",
                    .name = words::commands::project::importDawProject::name,
                    .category = categories::project,
                    .description = words::commands::project::importDawProject::description,
                    .synonyms = phazite::splitSynonyms (words::commands::project::importDawProject::synonyms),
                    .perform = [this] { importDawProject(); } });
}

void ProjectSession::cleanUpAudio()
{
    if (! backToNow (context)) // Now's, never a version open in its place (docs/design/versions.md: A version open)
        return;

    if (project != nullptr && onCleanUpAudio != nullptr)
        onCleanUpAudio();
}

void ProjectSession::importDawProject()
{
    fileChooser = std::make_unique<juce::FileChooser> (words::session::files::importDawProject, projectsFolder, "*.dawproject");
    fileChooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                              [this] (const juce::FileChooser& chooser)
                              {
                                  if (const auto file = getRealPath (chooser.getResult()); file.existsAsFile())
                                      importDawProject (file);
                              });
}

void ProjectSession::importDawProject (const juce::File& file)
{
    // Now's, never a version open in its place (docs/design/versions.md: A version open): what the import leaves on the branch
    // it leaves, or replaces, is the song's own.
    if (! backToNow (context))
    {
        showError (words::session::titles::couldntImport (file.getFileName()), whyNotBackToNow (context));
        return;
    }

    const auto read = std::make_shared<DawProjectFile> (readDawProject (file));

    if (read->project == nullptr)
    {
        showError (words::session::titles::couldntImport (file.getFileName()), read->error);
        return;
    }

    // One from a version of this project: a branch from that version, with what changed in it.
    const auto versions = getVersions (context);

    if (read->fromVersion.isNotEmpty() && project != nullptr
        && std::any_of (versions.begin(), versions.end(), [&read] (const VersionInfo& version) { return version.id == read->fromVersion; }))
    {
        // Once the plug-ins that said they changed have given their states, which the branch left keeps (known bug 166).
        const auto importing = state.begin (Doing::importing, context.getProjectNumber());
        context.withPluginStates (
            [this, session = std::weak_ptr<bool> (alive), read, file,
             waiting = SessionState::move (importing, Waiting::pluginStates)] (bool go)
            {
                if (session.expired())
                    return;

                if (! go)
                {
                    SessionState::end (waiting);
                    return;
                }

                // Said once it is over (the commit read, the branch made and switched to, the window held meanwhile), or not at
                // all if it was cancelled, which ends the import with what it dropped.
                importDawProjectAsBranch (
                    context, read, [this] (std::function<void (bool)> then) { saveThen (std::move (then)); },
                    [this, session, file, working = SessionState::move (waiting, Waiting::work)] (bool imported,
                                                                                                  const juce::StringArray& said)
                    {
                        if (session.expired())
                            return;

                        SessionState::end (working);

                        if (imported)
                            showNotice (words::session::titles::imported (file.getFileName()),
                                        said.isEmpty()
                                            ? juce::String (words::session::messages::backAsBranch)
                                            : juce::String (words::session::messages::backAsBranchLeftOut (said.joinIntoString ("; "))));
                        else if (said.joinIntoString ({}).isNotEmpty())
                            showError (words::session::titles::couldntImport (file.getFileName()), said.joinIntoString (" "));
                    });
            });

        return;
    }

    // Any other: a new project of its own, in place of the open one: its audio unpacked first, on a thread of its own, in the
    // progress window, whose Cancel leaves the open project as it was (found in review of known bug 126: the message thread
    // unpacked it, for seconds with a large file); then the open one closed, its changes saved first if the user wants.
    unpackThenImport (file, read, state.begin (Doing::importing, context.getProjectNumber()));
}

namespace
{
    // An import's audio unpacked into a folder of its own beside the new projects, on a thread of its own, as the progress
    // window shows it; its Cancel (the window going before it is done) stops it, ending the import, and what was unpacked is
    // taken away.
    struct UnpackForImport final : ProgressItem
    {
        struct State
        {
            std::atomic<float> progress { 0.0f };
            std::atomic<bool> stop { false }; // what the thread unpacking it reads
        };

        UnpackForImport (juce::String t, std::shared_ptr<State> s, std::shared_ptr<UnsavedFolder> staged, SessionState::Ticket unpacking)
            : title (std::move (t)),
              state (std::move (s)),
              staging (std::move (staged)),
              step (std::move (unpacking))
        {
        }

        ~UnpackForImport() override
        {
            SessionState::endIfCurrent (step); // cancelled before it was done: the import with it
            state->stop = true;
            jobs.removeAll (true); // then the staging folder goes with the last of what holds it: cancelled, nothing left
        }

        float getProgress() const override { return state->progress.load(); }
        juce::String getTitle() const override { return title; }

        juce::String title;
        std::shared_ptr<State> state;
        std::shared_ptr<UnsavedFolder> staging; // locked while it lives, as a new project's folder is, and deleted as it goes
        SessionState::Ticket step;              // the import's, while it unpacks
        BackgroundJobs jobs { "Phazite import", 1, juce::Thread::Priority::normal };
    };
} // namespace

void ProjectSession::unpackThenImport (const juce::File& file, std::shared_ptr<DawProjectFile> read, const Ticket& importing)
{
    // A folder of its own beside the new projects' (on their drive, so that its files move into the project by a rename),
    // locked as theirs are, so that another Phazite starting leaves it alone; one a crash left, which holds no project, is
    // deleted at the next start (UnsavedFolder::findProjectToRestore()).
    const std::shared_ptr<UnsavedFolder> staging = UnsavedFolder::create (unsavedFolder);

    if (staging == nullptr)
    {
        showError (words::session::titles::couldntImport (file.getFileName()),
                   words::session::messages::noImportFolder (unsavedFolder.getFullPathName()));
        SessionState::end (importing);
        return;
    }

    // Without a window to show it (a session of the tests' without one), unpacked here, at once.
    if (progressHost == nullptr)
    {
        closeThenImport (file, read, unpackDawProjectAudio (*read, staging->getFolder()), staging, importing);
        return;
    }

    const juce::String title = words::session::work::unpacking (file.getFileName());
    const auto unpackState = std::make_shared<UnpackForImport::State>();
    const auto unpacking = SessionState::move (importing, Waiting::work);
    auto window = std::make_unique<UnpackForImport> (title, unpackState, staging, unpacking);
    const ProgressItem* shown = window.get(); // there while the import unpacks
    window->jobs.add (
        [this, session = std::weak_ptr<bool> (alive), unpackState, staging, read, file, title, shown,
         unpacking] (const BackgroundJobs::ShouldStop& shouldStop)
        {
            auto audio = std::make_shared<UnpackedAudio> (unpackDawProjectAudio (
                *read, staging->getFolder(), [&shouldStop, unpackState] { return shouldStop() || unpackState->stop.load(); },
                [unpackState] (float done) { unpackState->progress = done; }));

            juce::MessageManager::callAsync (
                [this, session, staging, read, file, title, shown, audio, unpacking]
                {
                    if (session.expired() || ! unpacking.isCurrent()) // cancelled meanwhile
                        return;

                    // The window goes (progressFinished() deletes it), what was unpacked kept: then into the new project.
                    const auto next = SessionState::move (unpacking, Waiting::nothing);

                    if (progressHost != nullptr)
                        progressHost->progressFinished (shown, title, juce::Result::ok());

                    closeThenImport (file, read, *audio, staging, next);
                });
        });

    progressHost->runProgress (std::move (window));
}

void ProjectSession::closeThenImport (const juce::File& file, std::shared_ptr<DawProjectFile> read, UnpackedAudio audio,
                                      std::shared_ptr<UnsavedFolder> staging, const Ticket& importing)
{
    // Unpacked: now the open project closes, asking whether to save its changes; left open, what was unpacked goes with the
    // staging folder.
    closeThen (
        [this, file, read, audio, staging, closing = SessionState::move (importing, Waiting::close)] (bool closed)
        {
            if (closed)
                importUnpacked (file, read, audio, staging->getFolder());

            SessionState::end (closing);
        });
}

void ProjectSession::importUnpacked (const juce::File& file, std::shared_ptr<DawProjectFile> read, UnpackedAudio audio,
                                     const juce::File& staging)
{
    // What it couldn't bring in, told by track (known bug 91: it was said nowhere).
    auto said = std::make_shared<juce::StringArray>();
    const auto result = createUntitled (file.getFileNameWithoutExtension(),
                                        [read, said, &audio] (Song& song) { *said = importDawProjectAsNew (song, *read, audio); });
    juce::ignoreUnused (staging); // deleted with its folder's holder, by the caller

    if (result.failed())
        showError (words::session::titles::couldntImport (file.getFileName()), result.getErrorMessage());
    else if (! said->isEmpty())
        showNotice (words::session::titles::imported (file.getFileName()), words::session::messages::leftOut (said->joinIntoString ("; ")));
}
} // namespace phazite
