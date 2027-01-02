// SPDX-License-Identifier: AGPL-3.0-or-later
// The main window as the app makes it (src/app/MainWindow.cpp, in Main.cpp's order), on no screen: its menus, its own
// commands (themes, interface sizes, keymaps, full screen), its dialogs and the New Project window, the windows that stand
// beside it (src/app/SideWindow.h: the Genre Guide's, the Sound Generator's), and its close, with and without unsaved changes;
// and the devices' windows (src/app/PluginWindow.cpp). The window, its dialogs and those beside it are on the desktop through
// peers with no window behind them (MainWindow::Surroundings, createHeadlessPeer()); quitting does what Main.cpp's
// systemRequestedQuit() does, without JUCE's application, which the tests have none of.
//
// On every system: the window takes the screens through MainWindow::Surroundings, and what else it reads of the system
// (its dark mode, the keyboard's layout, the transparency setting) is there without a display server, as Linux CI has
// none. On Windows also what needs a real window, as AppShellTests.cpp's detached panels do: the devices' windows, and
// Full Screen, which Windows' kiosk mode makes of the window's own style; on Linux, Full Screen fills the display JUCE
// knows of, as it centres the dialogs on it, which ScopedDisplay gives a machine without one.
#include "TestHelpers.h"

#include "GoldenFiles.h"
#include "HelperWindows.h"
#include "PaintCheck.h"
#include "SandboxedPlugins.h"
#include "SharingStandIn.h"
#include "TestClips.h"
#include "TestDeviceValues.h"
#include "TestEngine.h"
#include "TestLabels.h"
#include "TestPacks.h"
#include "TestSong.h"
#include "UiTestHelpers.h"
#include "UndoCheck.h"
#include "app/AppCommands.h"
#include "app/AppServices.h"
#include "app/InputHold.h"
#include "app/MainWindow.h"
#include "app/PluginWindow.h"
#include "app/ProjectSession.h"
#include "app/SideWindow.h"
#include "devices/drums/DrumSampler.h"
#include "devices/eq/Equalizer.h"
#include "player/engine/internal/EngineContext.h"
#include "player/plugins/internal/PluginHost.h"
#include "song/arrangement/AudioClipModel.h"
#include "song/arrangement/Outlines.h"
#include "song/arrangement/PlaylistModel.h"
#include "song/arrangement/SongSelection.h"
#include "song/arrangement/internal/AudioWork.h"
#include "song/arrangement/internal/Sections.h"
#include "song/arrangement/internal/Tracks.h"
#include "song/chords/ChordModel.h"
#include "song/commands/internal/Undo.h"
#include "song/devices/DeviceHandle.h"
#include "song/devices/internal/DeviceHandle.h"
#include "song/mixer/MixerModel.h"
#include "song/mixer/internal/Freeze.h"
#include "song/mixer/internal/Mixer.h"
#include "song/notes/NotesModel.h"
#include "song/project/NewProject.h"
#include "song/project/ProjectContents.h"
#include "song/project/UnusedAudio.h"
#include "song/project/internal/ProjectContext.h"
#include "song/transport/TransportModel.h"
#include "song/transport/internal/Playhead.h"
#include "song/transport/internal/Tempo.h"
#include "song/versions/VersionsModel.h"
#include "song/versions/internal/VersionHistory.h"
#include "ui/audioclip/AudioClipEditor.h"
#include "ui/browser/CataloguePage.h"
#include "ui/components/DisplayTicker.h"
#include "ui/components/ModalCard.h"
#include "ui/components/WindowFrame.h"
#include "ui/components/WindowServices.h"
#include "ui/devices/DeviceWindowContent.h"
#include "ui/input/Keymap.h"
#include "ui/input/KeymapStore.h"
#include "ui/input/PresetPick.h"
#include "ui/pianoroll/PianoRoll.h"
#include "ui/playlist/Playlist.h"
#include "ui/project/ProjectView.h"
#include "ui/shell/AudioToMidiPanel.h"
#include "ui/shell/CleanUpPanel.h"
#include "ui/shell/CrashReportPanel.h"
#include "ui/shell/ExportPanel.h"
#include "ui/shell/GenreGuidePanel.h"
#include "ui/shell/Lessons.h"
#include "ui/shell/ModelPanel.h"
#include "ui/shell/ProgressPanel.h"
#include "ui/shell/ProgressionsPanel.h"
#include "ui/shell/SettingsPanel.h"
#include "ui/shell/ShareForm.h"
#include "ui/shell/SharedSongsPanel.h"
#include "ui/shell/SoundGeneratorPanel.h"
#include "ui/shell/TitleBar.h"
#include "ui/shell/UsagePanels.h"
#include "ui/shell/Welcome.h"
#include "ui/theme/LookAndFeel.h"

#include <juce_cryptography/juce_cryptography.h>

#include <algorithm>
#include <array>
#include <cstdlib>
#include <initializer_list>
#include <memory>
#include <optional>
#include <tuple>
#include <vector>

namespace
{
using phazite::test::dispatchPendingMessages;

// A dialog of the main window's (or the New Project window), as ui::launchDialog() makes it, modal and deleted once it is closed,
// but on the desktop through a peer with no window behind it.
class HeadlessDialog final : public phazite::ui::Dialog
{
public:
    explicit HeadlessDialog (juce::DialogWindow::LaunchOptions& options)
        : phazite::ui::Dialog (options),
          owner (options.associatedComponent)
    {
        addToDesktop();
        enterModalState (true, nullptr, true);
    }

    const juce::Component* const owner; // the window it stays above

protected:
    juce::ComponentPeer* createNewPeer (const juce::DesktopWindowOptions& options) override
    {
        return phazite::test::createHeadlessPeer (*this, options);
    }
};

// Checks that a dialog has room for all it shows, at the size it opens in: each control whole inside what holds it, and none
// too small to click.
void checkRoom (juce::Component& content)
{
    INFO ("the room in " << content.getTitle());
    CHECK (phazite::test::findCutControls (content).joinIntoString (", ") == juce::String());

    for (auto* button : phazite::test::findAll<juce::Button> (content))
    {
        INFO ("the button " << button->getButtonText());
        CHECK ((! button->isShowing() || std::min (button->getWidth(), button->getHeight()) >= 24)); // as WCAG 2.2 asks (2.5.8)
    }

    for (auto* label : phazite::test::findAll<juce::Label> (content))
    {
        if (! label->isShowing() || label->getText().isEmpty() || dynamic_cast<juce::ComboBox*> (label->getParentComponent()) != nullptr)
            continue;

        INFO ("the text " << label->getText() << " in " << label->getBounds().toString());
        CHECK (phazite::test::showsWhole (*label));
    }
}

// The main window, put on the desktop once it is made, through a peer with no window behind it, or a real one where a
// test needs one (never shown).
class HeadlessMainWindow final : public phazite::MainWindow
{
public:
    using phazite::MainWindow::MainWindow;

    void putOnDesktop (bool onNoScreen)
    {
        headless = onNoScreen;
        addToDesktop();
    }

protected:
    juce::ComponentPeer* createNewPeer (const juce::DesktopWindowOptions& options) override
    {
        return headless ? phazite::test::createHeadlessPeer (*this, options) : phazite::MainWindow::createNewPeer (options);
    }

private:
    bool headless = true;
};

// What the app makes, in Main.cpp's order, so that it goes in the app's order (the window, then the session, the commands,
// the look and the services). The project at startup is a new one; nothing asks the user: the save dialog takes what it
// suggests, and the question about unsaved changes gives answerToSave.
struct MainScreen
{
    enum class Peer
    {
        onNoScreen,
        real // a window of the system's own, never shown
    };

    // setUp: what to do before the window is made (the settings it starts with); screens: the screens' areas it sees (none:
    // one of 1920 by 1040, so that the window is as large on every machine); server: where songs are shared, none for a
    // Phazite without one (the address given leads nowhere, and is asked nothing until a song is shared); crash: the report
    // that the last run left, if it crashed.
    explicit MainScreen (std::function<void (phazite::Settings&)> setUp = {}, juce::Array<juce::Rectangle<int>> screensToUse = {},
                         Peer peer = Peer::onNoScreen, const juce::String& server = "https://share.example.com",
                         const juce::String& crash = {})
        : sharingServer (server),
          crashFolder (makeCrashFolder (temp.folder.getChildFile ("Crash Reports"), crash)),
          screens (screensToUse.isEmpty() ? juce::Array<juce::Rectangle<int>> { juce::Rectangle<int> (0, 0, 1920, 1040) }
                                          : std::move (screensToUse))
    {
        if (setUp != nullptr)
            setUp (services.settings);

        session.chooseSaveFile = [] (const juce::File& suggested, std::function<void (const juce::File&)> callback)
        { callback (suggested); };
        session.askToRestore = [] (const juce::File&, bool, std::function<void (bool)> callback) { callback (false); };
        session.askToSave =
            [this] (const juce::File&, const juce::String&, std::function<void (phazite::ProjectSession::UnsavedChanges)> answer)
        {
            ++askedToSave;
            answer (answerToSave);
        };
        session.launchDialog = [this] (juce::DialogWindow::LaunchOptions& options) { return launch (options); };

        window = std::make_unique<HeadlessMainWindow> (
            commands, session, lookAndFeel, services,
            phazite::MainWindow::Surroundings { .addToDesktop = false,
                                                .launchDialog = [this] (juce::DialogWindow::LaunchOptions& options)
                                                { return launch (options); },
                                                .quit = [this] { quit(); },
                                                .screens = [this] { return screens; },
                                                .isInFront = [this] { return isInFront; },
                                                .createPeer = [] (juce::Component& c, const juce::DesktopWindowOptions& options)
                                                { return phazite::test::createHeadlessPeer (c, options); } });
        window->putOnDesktop (peer == Peer::onNoScreen);
        phazite::addSongCommands (registry, session.getContext(), services.engineContext, *window);
        session.addCommands (registry, *window);
        window->addCommands();
        phazite::ui::loadKeySettings (commands, services.settings);
        window->getShell().refreshShortcutTexts();

        session.openAtStartup();
        dispatchPendingMessages();
        REQUIRE (session.getProject() != nullptr);

        // Its first version, which is the song as it is once the folder was read: before a test edits it.
        REQUIRE (phazite::test::waitForVersionHistory (session.getContext()));
    }

    ~MainScreen()
    {
        // As Main.cpp's shutdown(): the window first; then the New Project window, which the session opened.
        window = nullptr;

        for (auto& dialog : dialogs)
            delete dialog.getComponent();

        phazite::test::runTimersUntil ([this] { return ! services.library.isIndexing(); });
    }

    // As Phazite's start finds the folder of the crashes' reports after a run that left one there, or none.
    static juce::File makeCrashFolder (const juce::File& folder, const juce::String& report)
    {
        if (report.isNotEmpty())
        {
            REQUIRE (folder.createDirectory().wasOk());
            REQUIRE (folder.getChildFile ("Running.txt").replaceWithText (report, false, false, "\n"));
            phazite::CrashReports::begin (folder);
        }

        return folder;
    }

    // A track with a note on it, so that there is a song to export (an empty one has nothing).
    void addNotes()
    {
        REQUIRE (registry.invoke ("track.add"));
        auto& song = *phazite::findSong (session.getContext());
        const auto clip = phazite::test::addMidiClip (song, phazite::getAllPlaylistTracks (session.getContext()).back(),
                                                      { phazite::test::at (0.0), phazite::test::at (4.0) });
        phazite::test::addMidiNote (song, clip, 60, phazite::test::at (0.0), phazite::test::lasting (1.0));
        dispatchPendingMessages();
    }

    // The dialogs open now, in the order they opened.
    juce::Array<juce::DialogWindow*> getOpenDialogs() const
    {
        juce::Array<juce::DialogWindow*> open;

        for (const auto& dialog : dialogs)
            if (dialog != nullptr && dialog->isVisible())
                open.add (dialog.getComponent());

        return open;
    }

    // What quitting does in the app (Main.cpp: systemRequestedQuit()): the work that holds the window is cancelled, and waited
    // for while it still holds it, the question after a crash goes, the session asks about unsaved changes, then Phazite
    // quits, the window going first.
    void quit()
    {
        session.cancelWork();
        window->dropCrashQuestion();

        if (session.getContext().isHoldingForWork())
        {
            session.afterWorkHold (
                [this]
                {
                    window->closeCleanUp();
                    quit();
                });
            return;
        }

        // A dialog waits to be answered first (Main.cpp: isDialogShowing()).
        if (const auto* modal = juce::Component::getCurrentlyModalComponent();
            dialogsHoldUpQuit && modal != nullptr && ! phazite::ui::isModalCard (modal) && ! session.isHoldingInput (modal))
            return;

        session.closeThen (
            [this] (bool closed)
            {
                if (closed)
                    quitting = true;
            });
    }

    juce::DialogWindow* launch (juce::DialogWindow::LaunchOptions& options)
    {
        const phazite::test::ScopedDisplay display; // JUCE centres a dialog on its display
        auto* dialog = new HeadlessDialog (options);
        CHECK (dialog->owner == window.get()); // or a click beside it could leave it behind the main window
        checkRoom (*dialog->getContentComponent());
        dialogs.add (dialog);
        return dialog;
    }

    phazite::test::TemporaryFolder temp;

    // Dialogs and menus take the app's look, as Main.cpp sets it, in the app's own font, whose words take the room they take there;
    // the interface's size is the normal one again after.
    const phazite::test::AppFontLook appLook;
    phazite::ui::LookAndFeel& lookAndFeel = appLook.get();

    struct Globals
    {
        ~Globals() { juce::Desktop::getInstance().setGlobalScaleFactor (1.0f); }
    } globals;

    const juce::String sharingServer;
    const juce::File crashFolder;
    juce::File updateFile = temp.folder.getChildFile ("Releases/phazite-update.json"); // none: a check fails, offline
    phazite::AppServices services {
        phazite::test::getEngineContext(),
        { .settingsInMemory = true,
          .packsFolder = temp.folder.getChildFile ("Packs"),
          .presetsFolder = temp.folder.getChildFile ("Presets"),
          .generatedSoundsFolder = temp.folder.getChildFile ("Generated Sounds"),
          .updatesFolder = temp.folder.getChildFile ("Updates"),
          .updateSource = { .updateFile = juce::URL (updateFile),
                            .installerPrefix = juce::URL (temp.folder.getChildFile ("Releases")).toString (false) + "/",
                            .releasesPage = juce::URL (temp.folder.getChildFile ("Releases")) },
          .modelsFolder = temp.folder.getChildFile ("Models"),
          .pluginInstalls = { .folder = temp.folder.getChildFile ("Plug-ins"), .discard = phazite::PluginInstalls::deleteInstead },
          .sharingServer = sharingServer,
          .sharedSoundsFolder = temp.folder.getChildFile ("Shared Songs"),
          .usageFolder = temp.folder.getChildFile ("Usage Numbers"),
          .crashFolder = crashFolder }
    };
    phazite::CommandRegistry registry;
    phazite::ui::CommandBridge commands { registry };
    phazite::ProjectSession session { phazite::test::getEngineContext(), services.recentProjects, temp.folder.getChildFile ("Projects"),
                                      temp.folder.getChildFile ("Unsaved") };
    juce::Array<juce::Component::SafePointer<juce::DialogWindow>> dialogs;
    juce::Array<juce::Rectangle<int>> screens;
    std::unique_ptr<HeadlessMainWindow> window;

    phazite::ProjectSession::UnsavedChanges answerToSave = phazite::ProjectSession::UnsavedChanges::cancel;
    int askedToSave = 0;
    bool quitting = false;
    bool dialogsHoldUpQuit = false; // as in the app; off for the tests in which the window goes with its dialogs open
    bool isInFront = true;          // of the screen's other programs
};

// The windows on the desktop that stand beside the main one with a panel of a kind: none until it is asked for, then the one.
template <typename Panel>
juce::Array<phazite::SideWindow<Panel>*> findSideWindows()
{
    juce::Array<phazite::SideWindow<Panel>*> found;
    auto& desktop = juce::Desktop::getInstance();

    for (int i = 0; i < desktop.getNumComponents(); ++i)
        if (auto* window = dynamic_cast<phazite::SideWindow<Panel>*> (desktop.getComponent (i)))
            found.add (window);

    return found;
}

template <typename Panel>
phazite::SideWindow<Panel>& openSideWindow (MainScreen& screen, const char* command)
{
    REQUIRE (screen.registry.invoke (command));
    dispatchPendingMessages();
    const auto found = findSideWindows<Panel>();
    REQUIRE (found.size() == 1);
    CHECK (found[0]->isVisible());
    return *found[0];
}

using GenreGuideWindow = phazite::SideWindow<phazite::ui::GenreGuidePanel>;
using SoundGeneratorWindow = phazite::SideWindow<phazite::ui::SoundGeneratorPanel>;

juce::Array<GenreGuideWindow*> findGenreGuides()
{
    return findSideWindows<phazite::ui::GenreGuidePanel>();
}

GenreGuideWindow& openGenreGuide (MainScreen& screen)
{
    return openSideWindow<phazite::ui::GenreGuidePanel> (screen, "section.genreGuide");
}

SoundGeneratorWindow& openSoundGenerator (MainScreen& screen)
{
    return openSideWindow<phazite::ui::SoundGeneratorPanel> (screen, "sound.generator");
}

// The window's menus, as its title bar shows them.
juce::MenuBarModel& getMenus (MainScreen& screen)
{
    auto* bar = phazite::test::findAll<juce::MenuBarComponent> (screen.window->getShell()).getFirst();
    REQUIRE (bar != nullptr);
    REQUIRE (bar->getModel() != nullptr);
    return *bar->getModel();
}

// Checks every item of a menu and its submenus: a command of the app's, named, enabled and ticked as the command is now; a
// submenu, with something in it (but Open Recent while there is no recent project); or a recent project. Adds the commands
// it found to found, and counts the recent projects.
void checkMenu (const juce::PopupMenu& menu, const juce::String& path, MainScreen& screen, juce::StringArray& found, int& recent)
{
    for (juce::PopupMenu::MenuItemIterator it (menu); it.next();)
    {
        const auto& item = it.getItem();

        if (item.isSeparator)
            continue;

        const auto here = path + " > " + item.text;
        CAPTURE (here.toStdString());

        if (item.subMenu != nullptr)
        {
            if (item.text != "Open Recent")
                CHECK (item.subMenu->getNumItems() > 0);

            checkMenu (*item.subMenu, here, screen, found, recent);
            continue;
        }

        if (item.commandManager == nullptr)
        {
            // Open Recent's items, which the window's menuItemSelected() opens.
            CHECK (path.endsWith ("Open Recent"));
            ++recent;
            continue;
        }

        const phazite::Command* command = nullptr;

        for (const auto* each : screen.registry.getAll())
            if (screen.commands.getCommandID (each->id) == item.itemID)
                command = each;

        REQUIRE (command != nullptr);
        CAPTURE (command->id.toStdString());
        CHECK (item.text == phazite::getCurrentName (*command));
        CHECK (item.isEnabled == phazite::CommandRegistry::isEnabled (*command));
        CHECK (item.isTicked == (command->isTicked != nullptr && command->isTicked()));
        found.add (command->id);
    }
}

// Every menu, as the menu bar asks for it now; the commands found in them, in order.
juce::StringArray checkMenus (MainScreen& screen, int& recent)
{
    // What a command may do can depend on what another thread is doing (Clean Up Unused Audio waits for a commit or a snapshot
    // being written): the menus are compared once the versions' writes are in, so that both sides read the same state.
    // A message delivered after such a wait can start the next write (a snapshot of Local History), which ended between
    // the menu's making and its check, once, on CI: so the history is at rest when the last message has been delivered,
    // and nothing is delivered between that and the menus.
    REQUIRE (phazite::test::waitForVersionHistory (screen.session.getContext()));
    phazite::test::waitForVersionsWrites();
    REQUIRE (phazite::test::dispatchMessagesUntil (
        [&screen]
        {
            const auto* history = phazite::getVersionHistory (screen.session.getContext());
            return history == nullptr || (! history->isReading() && ! history->isBusy() && ! history->isWriting());
        }));

    auto& menus = getMenus (screen);
    const auto names = menus.getMenuBarNames();
    CHECK (names == phazite::getMainMenuNames());
    juce::StringArray found;
    recent = 0;

    for (int i = 0; i < names.size(); ++i)
        checkMenu (menus.getMenuForIndex (i, names[i]), names[i], screen, found, recent);

    return found;
}

// The dialog a command opens (with none open before), checked: one, named, with its panel.
juce::DialogWindow* openDialog (MainScreen& screen, const juce::String& commandID)
{
    INFO ("opening a dialog with " << commandID);
    REQUIRE (screen.getOpenDialogs().isEmpty());
    REQUIRE (screen.registry.invoke (commandID));
    dispatchPendingMessages();

    const auto open = screen.getOpenDialogs();
    REQUIRE (open.size() == 1);
    auto* dialog = open.getFirst();
    CHECK (dialog->getName().isNotEmpty());
    REQUIRE (dialog->getContentComponent() != nullptr);
    CHECK_FALSE (dialog->getContentComponent()->getBounds().isEmpty());
    CHECK (dialog->isCurrentlyModal());
    return dialog;
}

// Closes a dialog as its close button does, and checks that it went.
void closeDialog (MainScreen& screen, juce::DialogWindow* dialog)
{
    juce::Component::SafePointer<juce::DialogWindow> closing (dialog);
    dialog->closeButtonPressed();
    dispatchPendingMessages();
    CHECK (closing == nullptr);
    CHECK (screen.getOpenDialogs().isEmpty());
}

// Gives a dialog's window the keyboard as a window manager on Linux does: only once it has put the window on the screen, long
// after it opened.
void giveKeyboardLate (juce::DialogWindow* dialog)
{
    dispatchPendingMessages();
    juce::Component::unfocusAllComponents();
    dialog->getPeer()->handleFocusGain();
}

// The modes' commands and the theme each draws in the look a window starts in, Porcelain (Settings::look).
const std::array<std::pair<const char*, phazite::ui::ThemeName>, 3> themeCommands {
    { { "options.theme.light", phazite::ui::ThemeName::porcelainLight },
      { "options.theme.highcontrast", phazite::ui::ThemeName::highContrast },
      { "options.theme.dark", phazite::ui::ThemeName::porcelainDark } }
};
} // namespace

TEST_CASE ("The main window's menus name the app's commands, each shown as its command is, enabled, ticked and named")
{
    MainScreen screen;
    CHECK (screen.window->isOnDesktop());
    CHECK (screen.window->getName() == "Untitled - Phazite");

    // As it opens: a new project, and no recent one.
    int recent = 0;
    const auto found = checkMenus (screen, recent);
    CHECK (recent == 0);

    // Each menu holds what it is for: a few of each, and the window's own commands.
    for (const auto* id : { "project.new", "project.save", "app.quit", "edit.undo", "note.transposeUp", "track.add", "view.fullScreen",
                            "view.interfaceLarger", "grid.snap", "view.hoverHelp", "help.about", "help.checkForUpdates", "help.welcome",
                            "section.genreGuide" })
    {
        INFO ("command " << std::string (id));
        CHECK (found.contains (id));
    }

    // Another state: a track added and selected, hover help off, and the project saved, so that Open Recent has it.
    REQUIRE (screen.registry.invoke ("track.add"));
    REQUIRE (screen.registry.invoke ("view.hoverHelp"));
    REQUIRE (screen.registry.invoke ("project.save"));
    REQUIRE (phazite::test::dispatchMessagesUntil ([&screen] { return ! screen.session.isUntitled(); })); // copied in the background
    dispatchPendingMessages();
    CHECK_FALSE (screen.registry.find ("view.hoverHelp")->isTicked());
    checkMenus (screen, recent);
    CHECK (recent == 1);

    // Open Recent's item opens the project.
    const auto file = screen.session.getProject()->getFile();
    getMenus (screen).menuItemSelected (100, 0);
    dispatchPendingMessages();
    REQUIRE (screen.session.getProject() != nullptr);
    CHECK (screen.session.getProject()->getFile() == file);

    REQUIRE (screen.registry.invoke ("view.hoverHelp"));
    checkMenus (screen, recent);
}

TEST_CASE ("The main window's dialogs open by their commands, show their panels in each theme of Porcelain and Classic, and close")
{
    MainScreen screen;
    phazite::test::dispatchPendingMessages();
    screen.addNotes();
    REQUIRE (screen.registry.invoke ("project.save")); // Clean Up Unused Audio is for a project with a folder of its own
    REQUIRE (phazite::test::dispatchMessagesUntil ([&screen] { return ! screen.session.isUntitled(); }));

    // Each once, in each theme, then the dark one again; a second time while it is open, it stays the one. Scan for Plug-ins
    // isn't among them: it scans the machine's VST3 folders. The settings aren't a dialog: they show in a card over the window
    // (below).
    for (const auto* id : { "project.export", "project.sharedSongs", "help.about", "help.checkForUpdates", "chords.progressions",
                            "project.cleanUpAudio", "help.welcome" })
    {
        INFO ("command " << std::string (id));
        auto* dialog = openDialog (screen, id);
        REQUIRE (screen.registry.invoke (id));
        dispatchPendingMessages();
        CHECK (screen.getOpenDialogs().size() == 1);
        CHECK (dialog->isResizable() == (juce::String (id) == "chords.progressions")); // the one that may be made larger

        // Its keys go to what it shows, which has a name for a screen reader to say, and from there Tab leads into it.
        const auto& content = *dialog->getContentComponent();
        CHECK (juce::Component::getCurrentlyFocusedComponent() == &content);
        giveKeyboardLate (dialog);
        CHECK (juce::Component::getCurrentlyFocusedComponent() == &content);
        CHECK (content.getTitle().isNotEmpty());
        dialog->getPeer()->handleKeyPress (juce::KeyPress (juce::KeyPress::tabKey));
        CHECK (content.isParentOf (juce::Component::getCurrentlyFocusedComponent()));

        // In Porcelain, the look a window starts in, then in Classic.
        for (const auto* look : { "options.look.porcelain", "options.look.classic" })
        {
            REQUIRE (screen.registry.invoke (look));

            for (const auto& [theme, name] : themeCommands)
            {
                REQUIRE (screen.registry.invoke (theme));
                dispatchPendingMessages();
                const auto expected = juce::String (look) == "options.look.classic"
                                          ? phazite::ui::getThemeFor (phazite::ui::Look::classic, phazite::ui::getMode (name))
                                          : name;
                CHECK (screen.lookAndFeel.getTheme() == expected);
                phazite::test::checkPaints (*dialog->getContentComponent(), dialog->getName() + " in " + theme + " (" + look + ")");
            }
        }

        REQUIRE (screen.registry.invoke ("options.look.porcelain"));
        closeDialog (screen, dialog);
    }

    // The welcome window's other pages.
    auto* sounds = openDialog (screen, "help.phaziteSounds");
    phazite::test::checkPaints (*sounds->getContentComponent(), "Phazite Sounds");
    auto* welcome = dynamic_cast<phazite::ui::WelcomePanel*> (sounds->getContentComponent());
    REQUIRE (welcome != nullptr);

    // Not its sound page, whose rows are as many as the machine's sound devices ask for (tests/WelcomeTests.cpp has it).
    for (const auto page : { phazite::ui::WelcomePanel::usage, phazite::ui::WelcomePanel::start })
    {
        CAPTURE (page);
        welcome->showPage (page);
        checkRoom (*welcome);
    }

    closeDialog (screen, sounds);

    // The New Project window, last: the session opens it once the open project may close.
    screen.answerToSave = phazite::ProjectSession::UnsavedChanges::discard;
    auto* newProject = openDialog (screen, "project.new");
    CHECK (newProject->getName() == "New Project");
    phazite::test::checkPaints (*newProject->getContentComponent(), "New Project");
    closeDialog (screen, newProject);
}

TEST_CASE ("The main window and the windows beside it wear one title bar: Phazite's, or the system's where Linux's settings ask for it")
{
    for (const auto systems : { false, true })
    {
        CAPTURE (systems);
        MainScreen screen ([systems] (phazite::Settings& settings) { settings.set (phazite::Settings::systemTitleBars, systems); });
#if JUCE_WINDOWS
        const auto drawn = true; // whatever that setting says, which is Linux's
#elif JUCE_LINUX || JUCE_BSD
        const auto drawn = ! systems;
#else
        const auto drawn = false;
#endif
        CHECK (screen.window->isUsingNativeTitleBar() == ! drawn);
        CHECK (screen.window->getShell().getTitleBar().hasWindowButtons() == drawn);

        // The main window's own, and the session's (New Project).
        screen.answerToSave = phazite::ProjectSession::UnsavedChanges::discard;

        for (const auto* id : { "help.about", "project.new" })
        {
            INFO (id);
            auto* dialog = openDialog (screen, id);
            CHECK (dialog->isUsingNativeTitleBar() == ! drawn);

            // What it shows has the size it was made for, whatever is around it.
            const auto frame = dialog->getContentComponentBorder();
            CHECK (frame.getTop() == (drawn ? phazite::ui::Shell::titleBarHeight : 0));
            CHECK (dialog->getContentComponent()->getBounds() == frame.subtractedFrom (dialog->getLocalBounds()));
            closeDialog (screen, dialog);
        }

        // And the Genre Guide's, which is no dialog.
        auto& guide = openGenreGuide (screen);
        CHECK (guide.isUsingNativeTitleBar() == ! drawn);
        CHECK (guide.getContentComponentBorder().getTop() == (drawn ? phazite::ui::Shell::titleBarHeight : 0));
        CHECK (guide.getPanel().getWidth() == phazite::ui::GenreGuidePanel::defaultWidth);
        CHECK (guide.getPanel().getHeight() == phazite::ui::GenreGuidePanel::defaultHeight);
        CHECK (openSoundGenerator (screen).isUsingNativeTitleBar() == ! drawn);
    }
}

#if JUCE_LINUX || JUCE_BSD
TEST_CASE ("The system's title bars are for Phazite's next start, which a notice says until they are set back")
{
    MainScreen screen;
    auto& notices = screen.window->getShell().getNotices();
    const auto isOn = [&screen] { return screen.services.settings.get (phazite::Settings::systemTitleBars); };
    REQUIRE_FALSE (isOn());
    REQUIRE (notices.getNumNotices() == 0);

    // Nothing of the windows open now changes, so that they go on matching.
    REQUIRE (screen.registry.invoke ("options.systemTitleBars"));
    CHECK (isOn());
    CHECK (screen.registry.find ("options.systemTitleBars")->isTicked());
    CHECK_FALSE (screen.window->isUsingNativeTitleBar());
    auto* about = openDialog (screen, "help.about");
    CHECK_FALSE (about->isUsingNativeTitleBar());
    closeDialog (screen, about);
    REQUIRE (notices.getNumNotices() == 1);
    CHECK (notices.getTitle (0) == "The title bars change the next time Phazite starts");
    CHECK_FALSE (notices.isProblem (0));
    notices.countShown (10'000.0);
    CHECK (notices.getNumNotices() == 1);

    // Set back, there is nothing to say.
    REQUIRE (screen.registry.invoke ("options.systemTitleBars"));
    CHECK_FALSE (isOn());
    CHECK (notices.getNumNotices() == 0);
}
#endif

TEST_CASE ("Enter in the New Project window makes the project as soon as the window has the keyboard")
{
    MainScreen screen;
    screen.answerToSave = phazite::ProjectSession::UnsavedChanges::discard;
    const auto before = screen.session.getContext().getProjectNumber();
    auto* dialog = openDialog (screen, "project.new");
    CHECK (juce::Component::getCurrentlyFocusedComponent() == dialog->getContentComponent());
    giveKeyboardLate (dialog);
    dialog->getPeer()->handleKeyPress (juce::KeyPress (juce::KeyPress::returnKey));
    dispatchPendingMessages();
    CHECK (screen.getOpenDialogs().isEmpty());
    CHECK (screen.session.getContext().getProjectNumber() != before);
}

TEST_CASE ("Convert to MIDI and Detect Chords are for one audio clip, and offer their model first where it isn't there")
{
    MainScreen screen;
    auto& context = screen.session.getContext();
    const auto enabled = [&screen] (const char* id) { return phazite::CommandRegistry::isEnabled (*screen.registry.find (id)); };
    CHECK_FALSE (enabled ("clip.convertToMidi"));
    CHECK_FALSE (enabled ("clip.detectChords"));

    REQUIRE (screen.registry.invoke ("track.add"));
    const auto file = phazite::test::writeSound (screen.temp.folder.getChildFile ("Tone.wav"), 1.0);
    const auto clips = phazite::importFiles (context, { file.getFullPathName() }, phazite::getAllPlaylistTracks (context).back(), {});
    REQUIRE (clips.size() == 1);
    context.getSongSelection().selectOnly (clips.front());
    dispatchPendingMessages();
    CHECK (enabled ("clip.convertToMidi"));

    // Its window, whose Convert goes on to the model's, as the model isn't downloaded.
    auto* dialog = openDialog (screen, "clip.convertToMidi");
    auto* panel = dynamic_cast<phazite::ui::AudioToMidiPanel*> (dialog->getContentComponent());
    REQUIRE (panel != nullptr);
    phazite::test::checkPaints (*panel, "Convert to MIDI");
    panel->getSensitivitySlider().setValue (70.0, juce::sendNotificationSync);
    panel->getConvertButton().triggerClick();
    dispatchPendingMessages();
    CHECK (screen.services.settings.get (phazite::Settings::audioToMidiSensitivity) == doctest::Approx (70.0));

    REQUIRE (screen.getOpenDialogs().size() == 1);
    auto* model = screen.getOpenDialogs().getFirst();
    CHECK (dynamic_cast<phazite::ui::ModelPanel*> (model->getContentComponent()) != nullptr);
    closeDialog (screen, model);
    CHECK (phazite::getAllPlaylistTracks (context).size() == 1); // the clip's alone: nothing was converted

    // Detect Chords asks nothing of its own.
    auto* chords = openDialog (screen, "clip.detectChords");
    CHECK (dynamic_cast<phazite::ui::ModelPanel*> (chords->getContentComponent()) != nullptr);
    closeDialog (screen, chords);
}

TEST_CASE ("The welcome window's More sound packs... closes it and shows the catalogue's sound packs in the main window")
{
    MainScreen screen;
    auto* sounds = openDialog (screen, "help.phaziteSounds");
    juce::Component::SafePointer<juce::DialogWindow> closing (sounds);
    auto* panel = dynamic_cast<phazite::ui::WelcomePanel*> (sounds->getContentComponent());
    REQUIRE (panel != nullptr);
    auto& more = panel->getSoundPackPage().getMoreButton();
    CHECK (more.isShowing());
    more.triggerClick();
    dispatchPendingMessages();
    CHECK (closing == nullptr);
    CHECK (screen.getOpenDialogs().isEmpty());

    auto* card = screen.window->getShell().getModal();
    REQUIRE (card != nullptr);
    auto* page = dynamic_cast<phazite::ui::CataloguePage*> (&card->getContent());
    REQUIRE (page != nullptr);
    CHECK (page->getShown() == phazite::ui::CataloguePage::Show::soundPacks);
}

TEST_CASE ("The look commands choose what the window is made of in each mode, each ticked alone, kept in the settings, and "
           "greyed with the look kept still ticked while the mode is high contrast")
{
    using phazite::ui::ThemeName;
    MainScreen screen;
    const auto ticked = [&screen] (const char* id) { return screen.registry.find (id)->isTicked(); };
    const auto enabled = [&screen] (const char* id) { return phazite::CommandRegistry::isEnabled (*screen.registry.find (id)); };
    const char* const looks[] { "options.look.classic", "options.look.porcelain", "options.look.slate" };
    const auto checkTicked = [&] (const char* id)
    {
        for (const auto* other : looks)
            CHECK (ticked (other) == (juce::String (other) == id));
    };

    // A first start: Porcelain, dark.
    CHECK (screen.services.settings.get (phazite::Settings::look) == "porcelain");
    CHECK (screen.lookAndFeel.getTheme() == ThemeName::porcelainDark);
    checkTicked ("options.look.porcelain");

    // Each look in the dark mode, then the light: the theme the two make, the window re-themed at once.
    const std::tuple<const char*, const char*, ThemeName, ThemeName> each[] {
        { "options.look.porcelain", "porcelain", ThemeName::porcelainDark, ThemeName::porcelainLight },
        { "options.look.slate", "slate", ThemeName::slateDark, ThemeName::slateLight },
        { "options.look.classic", "classic", ThemeName::dark, ThemeName::light },
    };

    for (const auto& [id, word, dark, light] : each)
    {
        INFO ("command " << std::string (id));
        REQUIRE (screen.registry.invoke ("options.theme.dark"));
        REQUIRE (screen.registry.invoke (id));
        dispatchPendingMessages();
        CHECK (screen.lookAndFeel.getTheme() == dark);
        CHECK (screen.services.settings.get (phazite::Settings::look) == word);
        checkTicked (id);

        for (const auto* other : looks)
            CHECK (enabled (other));

        REQUIRE (screen.registry.invoke ("options.theme.light"));
        CHECK (screen.lookAndFeel.getTheme() == light);
        checkTicked (id);
        phazite::test::checkPaints (screen.window->getShell(), id);
    }

    // High contrast draws the Classic way whatever the look: every look greyed, the chosen look still ticked (a greyed control
    // keeps its value, as the settings' row shows it), kept, and back with another mode.
    REQUIRE (screen.registry.invoke ("options.look.slate"));
    REQUIRE (screen.registry.invoke ("options.theme.highcontrast"));
    CHECK (screen.lookAndFeel.getTheme() == ThemeName::highContrast);
    checkTicked ("options.look.slate");

    for (const auto* id : looks)
        CHECK_FALSE (enabled (id));

    CHECK (screen.services.settings.get (phazite::Settings::look) == "slate");
    REQUIRE (screen.registry.invoke ("options.theme.dark"));
    CHECK (screen.lookAndFeel.getTheme() == ThemeName::slateDark);
    checkTicked ("options.look.slate");
}

TEST_CASE ("A look kept in the settings is the one the window opens in, with the mode kept beside it; with none kept, Porcelain")
{
    using phazite::ui::ThemeName;

    for (const auto& [look, theme, expected] :
         { std::tuple { "porcelain", "light", ThemeName::porcelainLight }, std::tuple { "slate", "dark", ThemeName::slateDark },
           std::tuple { "slate", "highContrast", ThemeName::highContrast }, std::tuple { "classic", "light", ThemeName::light } })
    {
        INFO (look << ", " << theme);
        MainScreen screen (
            [&] (phazite::Settings& settings)
            {
                settings.set (phazite::Settings::look, look);
                settings.set (phazite::Settings::theme, theme);
            });
        CHECK (screen.lookAndFeel.getTheme() == expected);
        CHECK (screen.services.settings.get (phazite::Settings::look) == look);
    }

    // No look kept (settings from before there were looks, or a first start with a mode chosen elsewhere): Porcelain, in the
    // mode kept.
    MainScreen screen ([] (phazite::Settings& settings) { settings.set (phazite::Settings::theme, "light"); });
    CHECK (screen.lookAndFeel.getTheme() == ThemeName::porcelainLight);
}

TEST_CASE ("The main window's commands switch the theme, the interface size, the keymap, hover help and the computer keyboard")
{
    MainScreen screen;
    auto& desktop = juce::Desktop::getInstance();
    const auto ticked = [&screen] (const char* id) { return screen.registry.find (id)->isTicked(); };

    // Each theme, ticked alone, in the settings, and painted; then Follow System, dark or light as Windows is set.
    for (const auto& [id, theme] : themeCommands)
    {
        INFO ("command " << std::string (id));
        REQUIRE (screen.registry.invoke (id));
        dispatchPendingMessages();
        CHECK (screen.lookAndFeel.getTheme() == theme);

        for (const auto& [other, otherTheme] : themeCommands)
            CHECK (ticked (other) == (otherTheme == theme));

        CHECK_FALSE (ticked ("options.theme.followsystem"));
        phazite::test::checkPaints (screen.window->getShell(), id);
    }

    CHECK (screen.services.settings.get (phazite::Settings::theme) == "dark");
    REQUIRE (screen.registry.invoke ("options.theme.followsystem"));
    CHECK (ticked ("options.theme.followsystem"));
    CHECK (screen.lookAndFeel.getTheme()
           == (desktop.isDarkModeActive() ? phazite::ui::ThemeName::porcelainDark : phazite::ui::ThemeName::porcelainLight));
    CHECK (screen.services.settings.get (phazite::Settings::theme) == "system");
    REQUIRE (screen.registry.invoke ("options.theme.dark"));

    CHECK (screen.lookAndFeel.getTheme() == phazite::ui::ThemeName::porcelainDark);

    // The interface sizes, larger to the largest and smaller to the smallest, each kept in the settings; painted at both.
    REQUIRE (screen.registry.invoke ("view.interfaceNormal"));
    std::vector<float> sizes;

    while (phazite::CommandRegistry::isEnabled (*screen.registry.find ("view.interfaceLarger")))
    {
        REQUIRE (screen.registry.invoke ("view.interfaceLarger"));
        sizes.push_back (desktop.getGlobalScaleFactor());
        REQUIRE (sizes.size() < 20u);
    }

    phazite::test::checkPaints (screen.window->getShell(), "the largest interface", desktop.getGlobalScaleFactor());

    while (phazite::CommandRegistry::isEnabled (*screen.registry.find ("view.interfaceSmaller")))
    {
        REQUIRE (screen.registry.invoke ("view.interfaceSmaller"));
        sizes.push_back (desktop.getGlobalScaleFactor());
        REQUIRE (sizes.size() < 20u);
    }

    phazite::test::checkPaints (screen.window->getShell(), "the smallest interface", desktop.getGlobalScaleFactor());
    const std::vector<float> expected { 1.1f, 1.25f, 1.5f, 1.75f, 2.0f, 1.75f, 1.5f, 1.25f, 1.1f, 1.0f, 0.9f, 0.75f };
    REQUIRE (sizes.size() == expected.size());

    for (size_t i = 0; i < sizes.size(); ++i)
        CHECK (sizes[i] == doctest::Approx (expected[i]));

    CHECK (screen.services.settings.get (phazite::Settings::interfaceScale) == doctest::Approx (0.75));
    REQUIRE (screen.registry.invoke ("view.interfaceNormal"));
    CHECK (desktop.getGlobalScaleFactor() == doctest::Approx (1.0f));

    // Each keymap, ticked alone; then the default again.
    for (const auto& keymap : phazite::ui::Keymap::getBuiltIn())
    {
        const auto id = "options.keymap." + keymap.name.removeCharacters (" ").toLowerCase();
        CAPTURE (id.toStdString());
        REQUIRE (screen.registry.invoke (id));
        CHECK (screen.commands.getKeymap().name == keymap.name);
        CHECK (screen.registry.find (id)->isTicked());
    }

    REQUIRE (
        screen.registry.invoke ("options.keymap." + juce::String (phazite::ui::Keymap::defaultName).removeCharacters (" ").toLowerCase()));

    // Full Screen ("view.fullScreen") is switched in a case of its own, below: Windows' kiosk mode needs a real window.

    // Hover help and the computer keyboard, off and on again.
    for (const auto* id : { "view.hoverHelp", "input.computerKeyboard" })
    {
        INFO ("command " << std::string (id));
        const auto was = ticked (id);
        REQUIRE (screen.registry.invoke (id));
        CHECK (ticked (id) != was);
        REQUIRE (screen.registry.invoke (id));
        CHECK (ticked (id) == was);
    }
}

TEST_CASE ("Full Screen fills the screen the window is on, and puts it back where it was; the place kept stays")
{
    // Not maximized, so that the whole screen is larger than the window.
    const auto restoredWindow = [] (phazite::Settings& settings) { settings.set (phazite::Settings::windowMaximized, false); };

    // Known bug 150: switched in no test, as Windows' kiosk mode changes a real window's style (JUCE asserts for one on no
    // screen); Linux's fills the display JUCE knows of, which a machine without a display has none of.
#if JUCE_WINDOWS
    MainScreen screen (restoredWindow, {}, MainScreen::Peer::real);
#else
    const phazite::test::ScopedDisplay display;
    MainScreen screen (restoredWindow);
#endif
    auto& desktop = juce::Desktop::getInstance();
    auto& window = *screen.window;
    const auto ticked = [&screen] { return screen.registry.find ("view.fullScreen")->isTicked(); };
    using phazite::Settings;

    const auto restored = window.getBounds();
    const auto place = screen.services.settings.get (Settings::windowPlace);
    const auto* onScreen = desktop.getDisplays().getDisplayForRect (window.getScreenBounds());
    REQUIRE (onScreen != nullptr);
    const auto whole = onScreen->logicalBounds.getSmallestIntegerContainer();
    REQUIRE (whole != restored);
    CHECK_FALSE (ticked());
    CHECK (desktop.getKioskModeComponent() == nullptr);

    // On: the whole screen, the menus ticked so, painted; the place kept for the next start is where it was.
    REQUIRE (screen.registry.invoke ("view.fullScreen"));
    dispatchPendingMessages();
    CHECK (ticked());
    CHECK (desktop.getKioskModeComponent() == &window);
    CHECK (window.getBounds() == whole);
    CHECK (screen.services.settings.get (Settings::windowPlace) == place);
    CHECK_FALSE (screen.services.settings.get (Settings::windowMaximized));
    int recent = 0;
    checkMenus (screen, recent);
    phazite::test::checkPaints (window.getShell(), "full screen");

    // Off: back where it was.
    REQUIRE (screen.registry.invoke ("view.fullScreen"));
    dispatchPendingMessages();
    CHECK_FALSE (ticked());
    CHECK (desktop.getKioskModeComponent() == nullptr);
    CHECK (window.getBounds() == restored);
    CHECK (screen.services.settings.get (Settings::windowPlace) == place);

    // Closed while it fills the screen: it lets go of it as it goes, and the place kept is still the one it had.
    REQUIRE (screen.registry.invoke ("view.fullScreen"));
    REQUIRE (desktop.getKioskModeComponent() == &window);
    screen.window = nullptr;
    CHECK (desktop.getKioskModeComponent() == nullptr);
    CHECK (screen.services.settings.get (Settings::windowPlace) == place);
}

TEST_CASE ("Closing the main window quits at once without unsaved changes, and asks first with them")
{
    using Answer = phazite::ProjectSession::UnsavedChanges;

    SUBCASE ("Nothing to save")
    {
        MainScreen screen;
        phazite::test::dispatchPendingMessages();
        REQUIRE_FALSE (screen.session.getProject()->hasUnsavedChanges());
        screen.window->closeButtonPressed();
        CHECK (screen.quitting);
        CHECK (screen.askedToSave == 0);
    }

    SUBCASE ("Unsaved changes: Cancel keeps it open, Don't Save quits, with dialogs open")
    {
        MainScreen screen;
        screen.addNotes();
        REQUIRE (screen.session.getProject()->hasUnsavedChanges());

        screen.window->closeButtonPressed();
        CHECK (screen.askedToSave == 1);
        CHECK_FALSE (screen.quitting);
        CHECK (screen.session.getProject() != nullptr);

        // The window goes with its dialogs open: an export and the progressions hold the song.
        openDialog (screen, "project.export");
        REQUIRE (screen.registry.invoke ("chords.progressions"));
        dispatchPendingMessages();
        CHECK (screen.getOpenDialogs().size() == 2);

        screen.answerToSave = Answer::discard;
        REQUIRE (screen.registry.invoke ("app.quit"));
        CHECK (screen.askedToSave == 2);
        CHECK (screen.quitting);
    }

    SUBCASE ("Unsaved changes: Save saves them first, where the save dialog says")
    {
        MainScreen screen;
        REQUIRE (screen.registry.invoke ("track.add"));
        screen.answerToSave = Answer::save;
        screen.window->closeButtonPressed();
        CHECK (phazite::test::dispatchMessagesUntil ([&screen] { return screen.quitting; })); // once its copy is in place
        REQUIRE (screen.session.getProject() != nullptr);
        CHECK_FALSE (screen.session.isUntitled());
        CHECK_FALSE (screen.session.getProject()->hasUnsavedChanges());
        CHECK (screen.session.getProject()->getFile().existsAsFile());
    }
}

TEST_CASE ("The windows that hold a project's song close as another project opens; About and the songs shared stay")
{
    MainScreen screen;
    phazite::test::dispatchPendingMessages();
    screen.addNotes();
    REQUIRE (screen.registry.invoke ("project.save")); // Clean Up Unused Audio is for a project with a folder of its own
    REQUIRE (phazite::test::dispatchMessagesUntil ([&screen] { return ! screen.session.isUntitled(); }));

    juce::Array<juce::Component::SafePointer<juce::DialogWindow>> projects;

    for (const auto* id : { "project.export", "chords.progressions", "project.cleanUpAudio" })
    {
        REQUIRE (screen.registry.invoke (id));
        dispatchPendingMessages();
        projects.add (screen.getOpenDialogs().getLast());
    }

    REQUIRE (screen.registry.invoke ("help.about"));
    dispatchPendingMessages();
    const juce::Component::SafePointer<juce::DialogWindow> about (screen.getOpenDialogs().getLast());
    REQUIRE (screen.registry.invoke ("project.sharedSongs"));
    dispatchPendingMessages();
    const juce::Component::SafePointer<juce::DialogWindow> sharedSongs (screen.getOpenDialogs().getLast());
    REQUIRE (screen.getOpenDialogs().size() == 5);

    // As the New Project window's Create does.
    REQUIRE (screen.session.createProject (phazite::NewProjectSettings {}).wasOk());
    dispatchPendingMessages();

    for (const auto& dialog : projects)
        CHECK (dialog == nullptr);

    CHECK (about != nullptr);
    CHECK (sharedSongs != nullptr);
    CHECK (screen.session.getProject() != nullptr);
}

TEST_CASE ("The Genre Guide's window stays open beside the song, no dialog, and closed and opened again is as it was left")
{
    MainScreen screen ([] (phazite::Settings& settings) { settings.set (phazite::Settings::windowMaximized, false); });
    CHECK (findGenreGuides().isEmpty());
    auto& guide = openGenreGuide (screen);
    CHECK (guide.getName() == "Genre Guide");
    CHECK (guide.isResizable());
    CHECK (screen.getOpenDialogs().isEmpty());
    CHECK (juce::Component::getCurrentlyModalComponent() == nullptr); // the song can be worked on meanwhile
    CHECK (&openGenreGuide (screen) == &guide);                       // asked for again, the same one

    // In the middle of the window, with room for all it shows.
    checkRoom (guide.getPanel());
    CHECK (std::abs (guide.getBounds().getCentreX() - screen.window->getBounds().getCentreX()) <= 1);
    CHECK (std::abs (guide.getBounds().getCentreY() - screen.window->getBounds().getCentreY()) <= 1);

    // In every theme, as the window's.
    auto& panel = guide.getPanel();
    panel.showGenre (*phazite::findOutline ("house"));

    for (const auto& [theme, name] : themeCommands)
    {
        REQUIRE (screen.registry.invoke (theme));
        dispatchPendingMessages();
        phazite::test::checkPaints (panel, juce::String ("the Genre Guide in ") + theme);
        CHECK (guide.getBackgroundColour() == screen.lookAndFeel.getPalette().surface);
    }

    // Looking things up is no change to save, and the guide stays as another project opens.
    panel.getSectionList().selectRow (1);
    panel.play();
    dispatchPendingMessages();
    CHECK_FALSE (screen.session.getProject()->hasUnsavedChanges());
    REQUIRE (screen.session.createProject (phazite::NewProjectSettings {}).wasOk());
    dispatchPendingMessages();
    CHECK (guide.isVisible());
    CHECK (panel.getGenre().id == juce::String ("house"));

    // Its close button hides it and stops what it plays; so does Escape, once nothing plays.
    const juce::Rectangle<int> place (300, 100, 900, 650);
    guide.setBounds (place);
    panel.play();
    REQUIRE (panel.isPlaying());
    guide.closeButtonPressed();
    CHECK_FALSE (guide.isVisible());
    CHECK_FALSE (panel.isPlaying());

    CHECK (&openGenreGuide (screen) == &guide);
    CHECK (guide.getBounds() == place);
    CHECK (panel.getGenre().id == juce::String ("house"));
    REQUIRE (guide.getPeer() != nullptr);
    guide.getPeer()->handleKeyPress (juce::KeyPress (juce::KeyPress::escapeKey));
    CHECK_FALSE (guide.isVisible());

    // It goes with the main window.
    openGenreGuide (screen);
    screen.window = nullptr;
    CHECK (findGenreGuides().isEmpty());
}

TEST_CASE ("The Genre Guide's window is no larger than the screen it opens on")
{
    MainScreen screen ({}, { juce::Rectangle<int> (0, 0, 1024, 600) });
    auto& guide = openGenreGuide (screen);
    CHECK (juce::Rectangle<int> (0, 0, 1024, 600).contains (guide.getBounds()));
    CHECK (guide.getPanel().getHeight() < phazite::ui::GenreGuidePanel::leastHeight);
    phazite::test::checkPaints (guide.getPanel(), "the Genre Guide on a small screen");
}

TEST_CASE ("The shortcuts work in the Genre Guide's window as in the main one")
{
    MainScreen screen;
    auto& guide = openGenreGuide (screen);
    REQUIRE (guide.getPeer() != nullptr);

    // Ctrl+Z undoes in the song; the arrows are the guide's lists'.
    REQUIRE (screen.registry.invoke ("track.add"));
    auto* song = phazite::findSong (screen.session.getContext());
    REQUIRE (song != nullptr);
    REQUIRE (phazite::describeUndo (song) != juce::String ("Undo"));
    guide.getPanel().takeKeys();
    guide.getPeer()->handleKeyPress (juce::KeyPress ('z', juce::ModifierKeys::commandModifier, 0));
    dispatchPendingMessages();
    CHECK (phazite::describeUndo (song) == juce::String ("Undo"));

    const auto* before = &guide.getPanel().getGenre();
    guide.getPeer()->handleKeyPress (juce::KeyPress (juce::KeyPress::downKey));
    CHECK (&guide.getPanel().getGenre() == before + 1);
}

TEST_CASE ("The Genre Guide puts into the song only what its buttons are pressed for: the sections, one undo step, and the chords "
           "where the user says")
{
    MainScreen screen;
    auto& context = screen.session.getContext();
    auto& panel = openGenreGuide (screen).getPanel();
    auto* song = phazite::findSong (context);
    REQUIRE (song != nullptr);
    const auto& house = *phazite::findOutline ("house");
    panel.showGenre (house);

    panel.getUseSectionsButton().triggerClick();
    dispatchPendingMessages();
    REQUIRE (phazite::getSections (*song).size() == house.sections.size());
    CHECK (phazite::getAppliedOutline (context) == &house);
    CHECK (phazite::describeUndo (song) == juce::String ("Undo Apply Outline: House"));
    phazite::undo (*song);
    CHECK (phazite::getSections (*song).empty());
    CHECK (phazite::getAppliedOutline (context) == nullptr);

    // Use These Chords... opens the Chord Progressions window at the genre's, with the one selected, and puts none in itself.
    panel.getProgressionList().selectRow (2);
    const auto* selected = panel.getSelectedProgression();
    REQUIRE (selected != nullptr);
    panel.getUseProgressionButton().triggerClick();
    dispatchPendingMessages();
    REQUIRE (screen.getOpenDialogs().size() == 1);
    auto* dialog = screen.getOpenDialogs().getFirst();
    auto* progressions = dynamic_cast<phazite::ui::ProgressionsPanel*> (dialog->getContentComponent());
    REQUIRE (progressions != nullptr);
    CHECK (progressions->getSelected() == selected);
    CHECK (progressions->getShown() == phazite::findProgressions ({}, "house"));
    CHECK (phazite::getLaneChords (context).empty());
    progressions->getApplyButton().triggerClick();
    dispatchPendingMessages();
    CHECK_FALSE (phazite::getLaneChords (context).empty());
    closeDialog (screen, dialog);
    CHECK (findGenreGuides().size() == 1);
}

TEST_CASE ("The Sound Generator's window stays open beside the song, no dialog, and hidden and shown again has its sounds still")
{
    MainScreen screen ([] (phazite::Settings& settings) { settings.set (phazite::Settings::windowMaximized, false); });
    auto& window = openSoundGenerator (screen);
    auto& panel = window.getPanel();
    CHECK (window.getName() == "Sound Generator");
    CHECK (window.isResizable());
    CHECK (screen.getOpenDialogs().isEmpty());
    CHECK (juce::Component::getCurrentlyModalComponent() == nullptr); // its sounds are dragged into the song
    CHECK (&openSoundGenerator (screen) == &window);                  // asked for again, the same one

    // Everything has room at the least size, and the sounds too at the one it opens at.
    const auto opened = window.getBounds();
    window.setContentBounds ({ 100, 100, phazite::ui::SoundGeneratorPanel::leastWidth, phazite::ui::SoundGeneratorPanel::leastHeight });
    checkRoom (panel);
    window.setBounds (opened);

    // The words have the keys as it opens, and Enter makes the sounds.
    auto* peer = window.getPeer();
    REQUIRE (peer != nullptr);

    for (const auto letter : { 's', 'n', 'a', 'r', 'e' })
        peer->handleKeyPress (juce::KeyPress (letter, {}, (juce::juce_wchar) letter));

    peer->handleKeyPress (juce::KeyPress (juce::KeyPress::returnKey));
    dispatchPendingMessages();
    CHECK (panel.getNumCards() == 5);
    CHECK (panel.getKindBox().getText() == juce::String ("Snare"));
    checkRoom (panel);

    for (const auto& [theme, name] : themeCommands)
    {
        REQUIRE (screen.registry.invoke (theme));
        dispatchPendingMessages();
        phazite::test::checkPaints (panel, juce::String ("the Sound Generator in ") + theme);
        CHECK (window.getBackgroundColour() == screen.lookAndFeel.getPalette().surface);
    }

    // From a sound, which has the keys once it is clicked, Space plays the song and stops it, as anywhere.
    auto* song = phazite::findSong (screen.session.getContext());
    REQUIRE (song != nullptr);
    panel.getCard (0).getPlayButton().grabKeyboardFocus();

    for (const auto plays : { true, false })
    {
        peer->handleKeyPress (juce::KeyPress (juce::KeyPress::spaceKey));
        dispatchPendingMessages();
        CHECK (phazite::isSongPlaying (*song) == plays);
        peer->handleKeyUpOrDown (false);
    }

    // Escape hides it, from there and from the words, which have the keys once it shows again.
    for (auto times = 0; times < 2; ++times)
    {
        peer->handleKeyPress (juce::KeyPress (juce::KeyPress::escapeKey));
        dispatchPendingMessages();
        CHECK_FALSE (window.isVisible());
        CHECK (&openSoundGenerator (screen) == &window);
        CHECK (window.getBounds() == opened);
        CHECK (panel.getNumCards() == 5);
    }

    // Looking for a sound is no change to save; and it goes with the main window.
    CHECK_FALSE (screen.session.getProject()->hasUnsavedChanges());
    screen.window = nullptr;
    CHECK (findSideWindows<phazite::ui::SoundGeneratorPanel>().isEmpty());
}

TEST_CASE ("What the Sound Generator tries on a track's pad goes back as its window hides and as another project opens, where it "
           "stays open with its sounds")
{
    MainScreen screen;
    auto& context = screen.session.getContext();
    REQUIRE (screen.registry.invoke ("track.add"));
    const auto track = phazite::getAllPlaylistTracks (context).back();
    const auto drums = phazite::test::setOwnInstrument (*phazite::findSong (context), track, phazite::devices::DrumSampler::typeID);
    phazite::getSelection (context).selectOnly (track);
    dispatchPendingMessages();
    const auto getKick = [&context, drums] { return phazite::getDeviceHandle (context, drums).getPadName (36); };
    const auto kickBefore = getKick();

    auto& window = openSoundGenerator (screen);
    auto& panel = window.getPanel();
    panel.generate(); // kicks, as its list starts
    panel.getTryButton().triggerClick();
    dispatchPendingMessages();
    REQUIRE (panel.getNumCards() == 5);
    REQUIRE (panel.getTryButton().getToggleState());

    panel.play (0);
    REQUIRE (getKick() != kickBefore);
    window.closeButtonPressed();
    CHECK (getKick() == kickBefore);

    openSoundGenerator (screen);
    panel.play (1);
    REQUIRE (getKick() != kickBefore);
    CHECK (panel.getMessage().isNotEmpty()); // that it plays on the track

    // As the New Project window's Create does.
    REQUIRE (screen.session.createProject (phazite::NewProjectSettings {}).wasOk());
    CHECK (panel.getMessage().isEmpty());
    dispatchPendingMessages();
    CHECK (window.isVisible());
    CHECK (panel.getNumCards() == 5);
}

TEST_CASE ("What the Sound Generator tries goes back before its project is saved as it closes, and before it is copied elsewhere")
{
    MainScreen screen;
    auto& context = screen.session.getContext();
    REQUIRE (screen.registry.invoke ("track.add"));
    REQUIRE (screen.registry.invoke ("project.save"));
    REQUIRE (phazite::test::dispatchMessagesUntil ([&screen] { return ! screen.session.isUntitled(); })); // copied in the background
    dispatchPendingMessages();

    // A change for Auto Save to save as the project closes, then a sound tried.
    const auto track = phazite::getAllPlaylistTracks (context).back();
    const auto drums = phazite::test::setOwnInstrument (*phazite::findSong (context), track, phazite::devices::DrumSampler::typeID);
    phazite::getSelection (context).selectOnly (track);
    dispatchPendingMessages();
    const auto getKick = [&context, drums] { return phazite::getDeviceHandle (context, drums).getPadName (36); };
    const auto kickBefore = getKick();
    auto& panel = openSoundGenerator (screen).getPanel();
    panel.generate(); // kicks, as its list starts
    panel.getTryButton().triggerClick();
    dispatchPendingMessages();
    REQUIRE (panel.getNumCards() == 5);
    panel.play (0);
    REQUIRE (getKick() != kickBefore);

    auto closed = false;
    screen.session.setAutoSave (true);
    screen.session.closeThen ([&closed] (bool mayClose) { closed = mayClose; });
    REQUIRE (phazite::test::dispatchMessagesUntil ([&closed] { return closed; }));
    CHECK (screen.askedToSave == 0);
    CHECK (getKick() == kickBefore);
    CHECK_FALSE (screen.session.getProject()->hasUnsavedChanges());
    const auto file = screen.session.getProject()->getFile();
    CHECK (file.loadFileAsString().contains (phazite::devices::DrumSampler::typeID)); // the change
    CHECK_FALSE (file.loadFileAsString().contains ("Generated sounds"));              // the folder of what is tried

    // Save As: the copy, which opens in its place.
    panel.play (1);
    REQUIRE (getKick() != kickBefore);
    REQUIRE (screen.registry.invoke ("project.saveAs"));
    REQUIRE (phazite::test::dispatchMessagesUntil (
        [&screen, &file]
        {
            const auto* open = screen.session.getProject();
            return open != nullptr && open->getFile() != file;
        }));
    CHECK (getKick() == kickBefore);
    CHECK_FALSE (screen.session.getProject()->getFile().loadFileAsString().contains ("Generated sounds"));
}

TEST_CASE ("An untitled project that a sound was kept in asks as it closes, though nothing in its song changed, and saves it along")
{
    MainScreen screen;
    auto& panel = openSoundGenerator (screen).getPanel();
    panel.generate();
    dispatchPendingMessages();
    REQUIRE (panel.getNumCards() == 5);
    panel.keep (0);
    REQUIRE (screen.session.getProject()->hasKeptSounds());
    REQUIRE_FALSE (screen.session.getProject()->hasUnsavedChanges());

    screen.window->closeButtonPressed();
    CHECK (screen.askedToSave == 1);
    CHECK_FALSE (screen.quitting);

    screen.answerToSave = phazite::ProjectSession::UnsavedChanges::save;
    screen.window->closeButtonPressed();
    CHECK (phazite::test::dispatchMessagesUntil ([&screen] { return screen.quitting; })); // once its copy is in place
    REQUIRE (screen.session.getProject() != nullptr);
    CHECK_FALSE (screen.session.isUntitled());
    CHECK (screen.session.getProject()->hasKeptSounds());
}

// Real windows, on a screen.
TEST_CASE ("A device's window and a plug-in's window open, show their device, and close when the device goes")
{
    if (phazite::test::isScreenMissing())
        return;

    phazite::test::SandboxedPlugins sandboxed;
    phazite::test::TestSong song;
    song.rename (song.firstTrack, "Bass");
    const auto eq = song.addEffect (song.firstTrack, phazite::devices::Equalizer::typeID);
    const auto plugin = song.addEffect (song.firstTrack, "PhaziteTestEffect");
    phazite::DeviceWindows windows (song.context);

    // As the Devices view's window buttons ask for them.
    phazite::showDeviceWindow (song.context, eq);
    phazite::showDeviceWindow (song.context, plugin);
    dispatchPendingMessages();

    auto* eqWindow = windows.findWindow (eq);
    REQUIRE (eqWindow != nullptr);
    CHECK (eqWindow->isShowing());
    CHECK (eqWindow->getName() == "EQ - Bass");
    auto* eqContent = dynamic_cast<phazite::ui::DeviceWindowContent*> (eqWindow->getContentComponent());
    REQUIRE (eqContent != nullptr);
    CHECK (eqContent->getEditor() != nullptr);
    CHECK (phazite::isDeviceWindowOpen (song.context, eq));
    CHECK (phazite::DeviceWindows::isInDeviceWindow (*eqContent->getEditor()));
    CHECK_FALSE (phazite::DeviceWindows::isInPluginWindow (*eqContent));

    // A plug-in's once its helper has made its editor, which it is asked for without waiting (known bug 166).
    REQUIRE (phazite::test::dispatchMessagesUntil ([&] { return windows.findWindow (plugin) != nullptr; }));
    auto* pluginWindow = windows.findWindow (plugin);
    REQUIRE (pluginWindow != nullptr);
    CHECK (pluginWindow->isShowing());
    CHECK (pluginWindow->getName() == phazite::getDeviceName (*phazite::findSong (song.context), plugin));
    CHECK (phazite::test::findComponentWithTitle (*pluginWindow, "Plug-in window's header") != nullptr);
    REQUIRE (pluginWindow->getContentComponent() != nullptr);
    CHECK (phazite::DeviceWindows::isInPluginWindow (*pluginWindow->getContentComponent()));
    CHECK_FALSE (phazite::DeviceWindows::isInDeviceWindow (*pluginWindow));

    // Asked again, the same windows.
    phazite::showDeviceWindow (song.context, eq);
    CHECK (windows.findWindow (eq) == eqWindow);

    // Each goes when its device does (the windows look twice a second).
    phazite::removeDevice (song.context, eq);
    CHECK (phazite::test::dispatchMessagesUntil ([&] { return windows.findWindow (eq) == nullptr; }));
    CHECK (windows.findWindow (plugin) != nullptr);
    phazite::removeDevice (song.context, plugin);
    CHECK (phazite::test::dispatchMessagesUntil ([&] { return windows.findWindow (plugin) == nullptr; }));
    CHECK_FALSE (phazite::isDeviceWindowOpen (song.context, plugin));
}

TEST_CASE ("Escape while the song exports asks before it stops; the window closed while it exports stops it and says so")
{
    // Escape closed the export's window, which threw a long export away without a word (the audit, ui-shell-browser 8).
    MainScreen screen;
    screen.addNotes();
    auto* dialog = openDialog (screen, "project.export");
    auto* panel = dynamic_cast<phazite::ui::ExportPanel*> (dialog->getContentComponent());
    REQUIRE (panel != nullptr);
    int asked = 0;
    auto stop = false;
    panel->askToStop = [&asked, &stop] (std::function<void (bool)> answer)
    {
        ++asked;
        answer (stop);
    };
    panel->askToReplace = [] (const juce::File&, std::function<void (bool)> answer) { answer (true); };

    const auto pressEscape = [] (juce::DialogWindow& window)
    {
        REQUIRE (window.getPeer() != nullptr);
        window.getPeer()->handleKeyPress (juce::KeyPress (juce::KeyPress::escapeKey));
    };

    // Exporting (nothing is dispatched, so it is still going): Escape asks, and kept, it goes on, its window open.
    panel->getExportButton().onClick();
    REQUIRE (panel->isExporting());
    pressEscape (*dialog);
    CHECK (asked == 1);
    CHECK (panel->isExporting());
    CHECK (dialog->isVisible());

    // Told to stop: stopped, and the window says so.
    stop = true;
    pressEscape (*dialog);
    CHECK (asked == 2);
    CHECK_FALSE (panel->isExporting());
    CHECK (panel->getStatus() == "Export canceled.");
    CHECK (dialog->isVisible());

    // With nothing exporting, Escape closes the window, as any dialog's.
    juce::Component::SafePointer<juce::DialogWindow> closing (dialog);
    pressEscape (*dialog);
    dispatchPendingMessages();
    CHECK (asked == 2);
    CHECK (closing == nullptr);

    // Its window gone while it exports (as its close button, or another project opening, closes it): stopped, and a notice
    // says so.
    auto& notices = screen.window->getShell().getNotices();
    const auto before = notices.getNumNotices();
    dialog = openDialog (screen, "project.export");
    panel = dynamic_cast<phazite::ui::ExportPanel*> (dialog->getContentComponent());
    REQUIRE (panel != nullptr);
    panel->askToReplace = [] (const juce::File&, std::function<void (bool)> answer) { answer (true); };
    panel->getExportButton().onClick();
    REQUIRE (panel->isExporting());
    delete dialog;
    REQUIRE (notices.getNumNotices() == before + 1);
    CHECK (notices.getTitle (before) == "Export canceled");
    CHECK_FALSE (notices.isProblem (before));
}

TEST_CASE ("The Export window shares the open project's song under its name and its version's, and opens the list of those shared")
{
    const phazite::test::WithWeb web; // without which it doesn't begin to share
    MainScreen screen;
    screen.addNotes();
    REQUIRE (screen.registry.invoke ("project.save"));
    REQUIRE (phazite::test::dispatchMessagesUntil ([&screen] { return ! screen.session.isUntitled(); }));
    auto& context = screen.session.getContext();

    // The names a link has unless the user says otherwise, in an Export window opened now.
    struct Names
    {
        juce::String title, version;
    };

    const auto getNames = [&screen]
    {
        auto* dialog = openDialog (screen, "project.export");
        auto* panel = dynamic_cast<phazite::ui::ExportPanel*> (dialog->getContentComponent());
        REQUIRE (panel != nullptr);
        REQUIRE (panel->getShareForm() != nullptr);
        const Names names { panel->getShareForm()->getSongTitle(), panel->getShareForm()->getVersionName() };
        closeDialog (screen, dialog);
        return names;
    };

    const auto saveVersion = [&context] (const juce::String& name)
    {
        REQUIRE (phazite::test::waitForVersionHistory (context));
        phazite::setVersionDraft (context, name, {});
        std::optional<juce::Result> result;
        REQUIRE (phazite::saveVersion (context, [&result] (juce::Result r) { result = r; }));
        REQUIRE (phazite::test::dispatchMessagesUntil ([&result] { return result.has_value(); }));
        REQUIRE (result->wasOk());
        REQUIRE (phazite::test::waitForVersionHistory (context));
    };

    CHECK (getNames().title == screen.session.getProject()->getFile().getFileNameWithoutExtension());
    CHECK (getNames().version == "Mix");
    saveVersion ({}); // one that only says what changed
    CHECK (getNames().version == "Mix");
    screen.addNotes();
    saveVersion ("Louder drums");
    CHECK (getNames().version == "Louder drums");
    const auto louder = phazite::getLastVersion (context)->id;
    screen.addNotes(); // no longer that one
    CHECK (getNames().version == "Mix");
    saveVersion ("Softer drums");
    CHECK (getNames().version == "Softer drums");

    // While another version is open to look at, an export is of the song as it is now, not of that one.
    REQUIRE (phazite::test::finished (context, [&] { return phazite::openVersion (context, louder); }));
    REQUIRE (phazite::getOpenVersion (context) == louder);
    CHECK (getNames().version != "Louder drums");
    CHECK (phazite::getOpenVersion (context).isEmpty());

    // The list of the songs shared, in the Export window itself, whose button for it is named after the command.
    auto* dialog = openDialog (screen, "project.export");
    auto* panel = dynamic_cast<phazite::ui::ExportPanel*> (dialog->getContentComponent());
    REQUIRE (panel != nullptr);
    auto& listButton = panel->getShareForm()->getListButton();
    CHECK (listButton.getButtonText() == "Shared Songs...");
    listButton.onClick();
    dispatchPendingMessages();
    CHECK (screen.getOpenDialogs().size() == 1);
    REQUIRE (panel->isShowingSongs());
    panel->getSongsList()->getCloseButton().onClick();
    CHECK_FALSE (panel->isShowingSongs());

    // The Export window closed while it shares: stopped, and a notice says that, not that an export was.
    auto& notices = screen.window->getShell().getNotices();
    const auto before = notices.getNumNotices();
    panel->getWhatBox().setSelectedId (3, juce::sendNotificationSync);
    REQUIRE (panel->isSharing());
    panel->getExportButton().onClick();
    REQUIRE (panel->isExporting());
    delete dialog;
    REQUIRE (notices.getNumNotices() == before + 1);
    CHECK (notices.getTitle (before) == "Sharing canceled");
    CHECK (notices.getText (before) == "The window closed before the song had its link, so the song isn't shared.");
}

TEST_CASE ("A share link isn't called by the version that Phazite saves as a project begins, whose name nobody gave it")
{
    MainScreen screen;
    screen.session.openExampleSong ("houseGroove");
    auto& context = screen.session.getContext();
    REQUIRE (phazite::test::waitForVersionHistory (context));
    REQUIRE (phazite::getLastVersion (context).has_value());
    REQUIRE (phazite::getLastVersion (context)->hasOwnName);
    REQUIRE_FALSE (phazite::mayHaveChangesSinceLastVersion (phazite::test::withChangesIn (context))); // it is that very song
    auto* dialog = openDialog (screen, "project.export");
    auto* panel = dynamic_cast<phazite::ui::ExportPanel*> (dialog->getContentComponent());
    REQUIRE (panel != nullptr);
    REQUIRE (panel->getShareForm() != nullptr);
    CHECK (panel->getShareForm()->getVersionName() == "Mix");
    closeDialog (screen, dialog);
}

TEST_CASE ("A song's next mix goes to the link it was shared on, also once its project was saved elsewhere and opened again")
{
    const phazite::test::WithWeb web;
    phazite::test::SharingStandIn server;
    server.now = juce::Time::currentTimeMillis();
    MainScreen screen ({}, {}, MainScreen::Peer::onNoScreen, server.getAddress());
    screen.addNotes();

    // The link that the Export window offers for the song, once it knows which there are; and the song shared from it.
    const auto openForm = [&screen]
    {
        auto* dialog = openDialog (screen, "project.export");
        auto* panel = dynamic_cast<phazite::ui::ExportPanel*> (dialog->getContentComponent());
        REQUIRE (panel != nullptr);
        panel->getWhatBox().setSelectedId (3, juce::sendNotificationSync);
        REQUIRE (phazite::test::dispatchMessagesUntil ([&screen] { return ! screen.services.sharing.isAsking(); }));
        dispatchPendingMessages();
        return std::pair (dialog, panel);
    };

    const auto getOffered = [&]
    {
        const auto [dialog, panel] = openForm();
        const auto offered = panel->getShareForm()->getChosenLink();
        closeDialog (screen, dialog);
        return offered;
    };

    const auto share = [&]
    {
        const auto [dialog, panel] = openForm();
        panel->getShareForm()->copyText = [] (const juce::String&) {};
        panel->getExportButton().onClick();
        REQUIRE (phazite::test::dispatchMessagesUntil ([panel = panel] { return ! panel->isExporting(); }));
        CHECK (panel->getStatus().contains ("copied"));
        closeDialog (screen, dialog);
    };

    CHECK (getOffered().isEmpty());
    share();
    CHECK (server.getMixes ("link-1").joinIntoString (", ") == "Mix");
    CHECK (getOffered() == "link-1");

    // Its first save moves the project, and the link with it.
    const auto untitled = screen.session.getProject()->getFile();
    CHECK (phazite::SongLinks::getIDFile (untitled).existsAsFile());
    REQUIRE (screen.registry.invoke ("project.save"));
    REQUIRE (phazite::test::dispatchMessagesUntil ([&screen] { return ! screen.session.isUntitled(); }));
    const auto file = screen.session.getProject()->getFile();
    CHECK (phazite::SongLinks::getIDFile (file).existsAsFile());
    CHECK_FALSE (phazite::SongLinks::getIDFile (untitled).exists());
    CHECK (getOffered() == "link-1");
    share();
    CHECK (server.getMixes ("link-1").joinIntoString (", ") == "Mix 2, Mix");

    // Another project has a link of its own, or none.
    REQUIRE (screen.session.createProject (phazite::NewProjectSettings {}).wasOk());
    screen.addNotes();
    CHECK (getOffered().isEmpty());
    screen.answerToSave = phazite::ProjectSession::UnsavedChanges::discard;
    screen.session.openFile (file);
    REQUIRE (phazite::test::dispatchMessagesUntil (
        [&] { return screen.session.getProject() != nullptr && screen.session.getProject()->getFile() == file; }));
    CHECK (getOffered() == "link-1");
    CHECK (server.getSharedIDs() == juce::StringArray { "link-1" });

    // The window closed with the next mix on its way there: stopped, which a notice says.
    const auto [dialog, panel] = openForm();
    server.holdsSound = true;
    panel->getExportButton().onClick();
    REQUIRE (panel->isExporting());
    delete dialog;
    const auto& notices = screen.window->getShell().getNotices();
    REQUIRE (notices.getNumNotices() > 0);
    CHECK (notices.getTitle (notices.getNumNotices() - 1) == "Sharing canceled");
    CHECK (notices.getText (notices.getNumNotices() - 1)
           == "The window closed before the new mix was on its link, so the link's listeners don't get it.");
}

TEST_CASE ("What listeners wrote on a song's link shows above its tracks and in the Project view, from where a click goes to it")
{
    const phazite::test::WithWeb web;
    phazite::test::SharingStandIn server;
    server.now = juce::Time::currentTimeMillis();
    MainScreen screen ({}, {}, MainScreen::Peer::onNoScreen, server.getAddress());
    screen.addNotes();
    auto& shell = screen.window->getShell();
    auto& notices = shell.getNotices();
    auto& playlist = *phazite::test::findAll<phazite::ui::Playlist> (shell).getFirst();
    auto& view = *phazite::test::findAll<phazite::ui::ProjectView> (shell).getFirst();
    auto& pane = view.getListenerNotes();
    const auto& strip = *phazite::test::findAll<phazite::ui::ListenerNotesLane> (playlist).getFirst();
    REQUIRE (screen.registry.invoke ("view.project"));
    dispatchPendingMessages();
    int recent = 0;

    const auto isEnabled = [&screen] (const juce::String& id)
    {
        const auto* command = screen.registry.find (id);
        REQUIRE (command != nullptr);
        return phazite::CommandRegistry::isEnabled (*command);
    };

    const auto look = [&]
    {
        const auto before = notices.getNumNotices();
        REQUIRE (screen.registry.invoke ("project.lookForListenerNotes"));
        REQUIRE (phazite::test::dispatchMessagesUntil ([&] { return notices.getNumNotices() > before; }));
        dispatchPendingMessages();
        return notices.getTitle (notices.getNumNotices() - 1);
    };

    // The song was never shared: nothing of it anywhere, and nothing to look for.
    CHECK_FALSE (strip.isVisible());
    CHECK_FALSE (pane.isVisible());
    CHECK_FALSE (isEnabled ("project.lookForListenerNotes"));
    CHECK_FALSE (isEnabled ("transport.nextListenerNote"));
    const auto found = checkMenus (screen, recent);

    for (const auto* id : { "transport.previousListenerNote", "transport.nextListenerNote", "project.listenerNoteDone",
                            "project.openListenerNoteVersion", "project.replyToListenerNote", "project.deleteListenerNote",
                            "project.lookForListenerNotes", "project.allListenerNotesDone", "view.listenerNotes" })
    {
        CAPTURE (id);
        CHECK (found.contains (id));
    }

    // Shared, and nobody has written yet.
    {
        auto* dialog = openDialog (screen, "project.export");
        auto* panel = dynamic_cast<phazite::ui::ExportPanel*> (dialog->getContentComponent());
        REQUIRE (panel != nullptr);
        panel->getWhatBox().setSelectedId (3, juce::sendNotificationSync);
        REQUIRE (phazite::test::dispatchMessagesUntil ([&screen] { return ! screen.services.sharing.isAsking(); }));
        panel->getShareForm()->copyText = [] (const juce::String&) {};
        panel->getExportButton().onClick();
        REQUIRE (phazite::test::dispatchMessagesUntil ([panel] { return ! panel->isExporting(); }));
        closeDialog (screen, dialog);
    }

    REQUIRE (server.getMixes ("link-1").size() == 1);
    REQUIRE (phazite::test::dispatchMessagesUntil ([&screen] { return ! screen.services.listenerNotes.isLooking(); }));
    dispatchPendingMessages();
    CHECK (look() == "No new listener notes");
    CHECK_FALSE (strip.isVisible());
    CHECK (pane.isVisible());
    CHECK (pane.getEmptyText().isNotEmpty());

    // Two do.
    server.setNotes ("link-1", { { .id = "early", .at = 0.5, .bar = 1.25, .text = "Softer here", .name = "Mia" },
                                 { .id = "later", .at = 8.0, .bar = 5.0, .text = "Louder drums" } });
    CHECK (look() == "2 new listener notes");
    CHECK (notices.getText (notices.getNumNotices() - 1)
           == juce::String::fromUTF8 ("Bar 1 \xc2\xb7 Mia: Softer here\nBar 5 \xc2\xb7 No name: Louder drums"));
    CHECK (strip.isVisible());
    CHECK (strip.getNumMarks() == 2);
    CHECK (pane.getNumNotes() == 2);
    CHECK (pane.isShowing());
    checkMenus (screen, recent);

    // A click in the Project view goes there, also from a window that doesn't show the playlist.
    REQUIRE (screen.registry.invoke ("view.toggleSong"));
    dispatchPendingMessages();
    REQUIRE_FALSE (playlist.isShowing());
    phazite::test::Mouse mouse (pane.getList());
    const auto box = pane.getBoxPosition (1);
    mouse.click ({ box.getRight() + 40, box.getCentreY() });
    dispatchPendingMessages();
    CHECK (playlist.isShowing());
    auto* words = dynamic_cast<juce::TextEditor*> (phazite::test::findComponentWithTitle (playlist, "What the listener wrote"));
    REQUIRE (words != nullptr);
    CHECK (words->isShowing());
    CHECK (words->getText() == "Louder drums");
    const auto getBeat = [&screen] { return phazite::getPlayheadBeat (*phazite::findSong (screen.session.getContext())).inBeats(); };
    CHECK (getBeat() == doctest::Approx (16.0));

    // And so does a click in the notice, to the first; which does nothing any more once another song is open.
    const auto showNote = [&]
    {
        for (int notice = notices.getNumNotices(); --notice >= 0;)
            if (notices.getTitle (notice) == "2 new listener notes")
                if (auto* show = notices.getActionButton (notice))
                    return show->onClick;

        return std::function<void()>();
    }();
    REQUIRE (showNote != nullptr);
    REQUIRE (screen.registry.invoke ("view.toggleSong"));
    dispatchPendingMessages();
    REQUIRE_FALSE (playlist.isShowing());
    showNote();
    dispatchPendingMessages();
    CHECK (playlist.isShowing());
    CHECK (words->getText() == "Softer here");
    CHECK (getBeat() == doctest::Approx (1.0));

    // Replied to from there too, by the menu's command: the playlist comes into sight, and the name is kept for the next one.
    const auto writeReply = [&] (const juce::String& says) -> juce::TextEditor*
    {
        REQUIRE (screen.registry.invoke ("project.replyToListenerNote"));
        dispatchPendingMessages();
        CHECK (playlist.isShowing());
        auto* text = dynamic_cast<juce::TextEditor*> (phazite::test::findComponentWithTitle (playlist, "Your reply"));
        REQUIRE (text != nullptr);
        CHECK (text->isShowing());
        CHECK (text->hasKeyboardFocus (false));
        text->insertTextAtCaret (says);
        return dynamic_cast<juce::TextEditor*> (phazite::test::findComponentWithTitle (playlist, "Your name under the reply"));
    };

    REQUIRE (screen.registry.invoke ("view.toggleSong"));
    dispatchPendingMessages();
    REQUIRE_FALSE (playlist.isShowing());
    auto* name = writeReply ("The strings?");
    REQUIRE (name != nullptr);
    CHECK (name->isEmpty());
    name->insertTextAtCaret ("August");
    REQUIRE (name->keyPressed (juce::KeyPress (juce::KeyPress::returnKey)));
    REQUIRE (phazite::test::dispatchMessagesUntil ([&server] { return server.getNotes ("link-1").front().replies.size() == 1; }));
    CHECK (server.getNotes ("link-1").front().replies[0].text == "The strings?");
    CHECK (server.getNotes ("link-1").front().replies[0].name == "August");
    CHECK (screen.services.settings.get (phazite::Settings::listenerReplyName) == "August");
    REQUIRE (writeReply ("And the keys?") != nullptr);
    CHECK (name->getText() == "August");

    // What was begun under a note that its writer deletes is offered, once the user has closed the form.
    server.setNotes ("link-1", { server.getNotes ("link-1").back() });
    REQUIRE (phazite::test::dispatchMessagesUntil (
        [&]
        {
            screen.services.listenerNotes.look();
            return pane.getNumNotes() == 1;
        }));
    REQUIRE (name->keyPressed (juce::KeyPress (juce::KeyPress::escapeKey)));
    dispatchPendingMessages();
    CHECK (notices.getTitle (notices.getNumNotices() - 1) == "The note you were replying to is gone");
    CHECK (notices.getText (notices.getNumNotices() - 1) == "You wrote: And the keys?");
    mouse.click ({ pane.getBoxPosition (0).getRight() + 40, pane.getBoxPosition (0).getCentreY() });
    dispatchPendingMessages();
    CHECK (words->getText() == "Louder drums");

    // It is dealt with: the server has it, and so has the menu's name for the command.
    CHECK (phazite::getCurrentName (*screen.registry.find ("project.listenerNoteDone")) == "Mark Listener Note as Done");
    REQUIRE (screen.registry.invoke ("project.listenerNoteDone"));
    REQUIRE (phazite::test::dispatchMessagesUntil ([&server] { return server.getNotes ("link-1").back().isDone; }));
    dispatchPendingMessages();
    CHECK (phazite::getCurrentName (*screen.registry.find ("project.listenerNoteDone")) == "Mark Listener Note as Not Done");
    checkMenus (screen, recent);

    // Away from above the tracks, and from what Phazite asks by itself, by the View menu's own switch, which is kept.
    const auto* shown = screen.registry.find ("view.listenerNotes");
    CHECK (shown->isTicked());

    // Shared on another link too, whether it asks for that one's notes at once.
    const auto looksAtNewLink = [&] (const juce::String& id)
    {
        server.add (id, "Night Drive", 0.0, 0);
        const juce::Time now (server.now);
        const auto ends = now + juce::RelativeTime::days (28.0);
        screen.services.songLinks.addMix ({ .id = id,
                                            .page = server.getAddress() + "/s/" + id,
                                            .ends = ends,
                                            .mixes = { { .number = 1, .title = "Night Drive", .made = now, .ends = ends } } });
        dispatchPendingMessages();
        REQUIRE (phazite::test::dispatchMessagesUntil ([&screen] { return ! screen.services.listenerNotes.isLooking(); }));
        return ! server.getRequests ("GET", "/" + id + "/notes").empty();
    };

    REQUIRE (screen.registry.invoke ("view.listenerNotes"));
    CHECK_FALSE (shown->isTicked());
    CHECK_FALSE (screen.services.settings.get (phazite::Settings::showListenerNotes));
    CHECK_FALSE (playlist.areListenerNotesShown());
    CHECK (pane.getNumNotes() == 1);
    CHECK_FALSE (looksAtNewLink ("link-2"));
    REQUIRE (screen.registry.invoke ("view.listenerNotes"));
    CHECK (playlist.areListenerNotesShown());
    CHECK (strip.isVisible());
    CHECK (looksAtNewLink ("link-3"));
    dispatchPendingMessages();

    // None of it is the song's: nothing to undo, nothing more to save. And another project has none of it.
    CHECK_FALSE (phazite::findSong (screen.session.getContext())->getHistory().getUndoName().contains ("Listener"));
    screen.answerToSave = phazite::ProjectSession::UnsavedChanges::discard;
    REQUIRE (screen.session.createProject (phazite::NewProjectSettings {}).wasOk());
    dispatchPendingMessages();
    CHECK_FALSE (strip.isVisible());
    CHECK_FALSE (pane.isVisible());
}

TEST_CASE ("A note about one stem shows its track's clip at the note's bar in the clip editor, after another about the same stem too")
{
    const phazite::test::WithWeb web;
    phazite::test::SharingStandIn server;
    server.now = juce::Time::currentTimeMillis();
    MainScreen screen ({}, {}, MainScreen::Peer::onNoScreen, server.getAddress());
    auto& context = screen.session.getContext();
    auto& shell = screen.window->getShell();
    REQUIRE (phazite::test::waitForVersionHistory (context));
    REQUIRE (screen.registry.invoke ("view.pianoRoll"));
    dispatchPendingMessages();
    auto& playlist = *phazite::test::findAll<phazite::ui::Playlist> (shell).getFirst();
    const auto* pianoRoll = phazite::test::findAll<phazite::ui::PianoRoll> (shell).getFirst();
    const auto* audioEditor = phazite::test::findAll<phazite::ui::AudioClipEditor> (shell).getFirst();
    REQUIRE (pianoRoll != nullptr);
    REQUIRE (audioEditor != nullptr);

    // A bass and a beat, each with a clip in the first bar and another in the second; and pads with two long ones, the second
    // a hair after its bar, as a copy put at the end of a file's clip is: a file ends on a whole sample.
    const phazite::test::TemporaryFolder temp;
    const auto sound = phazite::test::writeSound (temp.folder.getChildFile ("Beat.wav"), 2.0);
    auto& song = *phazite::findSong (context);
    phazite::setTempo (song, 120.0);
    const auto tracks = phazite::ensureTracks (song, 3);
    const auto pads = phazite::test::addMidiClip (song, tracks[2], { phazite::test::at (0.0), phazite::test::at (256.0) });
    const auto morePads = phazite::test::addMidiClip (song, tracks[2], { phazite::test::at (256.00002), phazite::test::at (512.0) });
    std::vector<phazite::ClipID> bass, beats;

    for (const auto bar : { 0.0, 1.0 })
    {
        bass.push_back (
            phazite::test::addMidiClip (song, tracks[0], { phazite::test::at (4.0 * bar), phazite::test::at (4.0 * bar + 4.0) }));
        beats.push_back (phazite::test::addAudioClip (song, tracks[1], "Beat", sound, 2.0 * bar, 2.0));
    }

    // Shared with their stems, and written about.
    const juce::Time now (server.now);
    const auto ends = now + juce::RelativeTime::days (28.0);
    server.add ("link-1", "Night Drive", 0.0, 0);
    server.setNotes ("link-1", { { .id = "bass-1", .at = 0.0, .bar = 1.0, .text = "Bass, bar 1", .stem = "Bass" },
                                 { .id = "bass-2", .at = 2.0, .bar = 2.0, .text = "Bass, bar 2", .stem = "Bass" },
                                 { .id = "beat-1", .at = 0.0, .bar = 1.0, .text = "Beat, bar 1", .stem = "Beat" },
                                 { .id = "beat-2", .at = 2.0, .bar = 2.0, .text = "Beat, bar 2", .stem = "Beat" },
                                 { .id = "pads-2", .at = 2.0, .bar = 2.0, .text = "Pads, bar 2", .stem = "Pads" },
                                 { .id = "pads-50", .at = 98.0, .bar = 50.0, .text = "Pads, bar 50", .stem = "Pads" },
                                 { .id = "pads-65", .at = 128.0, .bar = 65.0, .text = "Pads, bar 65", .stem = "Pads" },
                                 { .id = "pads-99", .at = 196.0, .bar = 99.0, .text = "Pads, bar 99", .stem = "Pads" } });
    screen.services.songLinks.addMix (
        { .id = "link-1",
          .page = server.getAddress() + "/s/link-1",
          .ends = ends,
          .mixes = { { .number = 1, .title = "Night Drive", .made = now, .ends = ends } } },
        { { .name = "Bass", .track = tracks[0] }, { .name = "Beat", .track = tracks[1] }, { .name = "Pads", .track = tracks[2] } });
    screen.services.listenerNotes.look();
    REQUIRE (phazite::test::dispatchMessagesUntil ([&screen] { return screen.services.listenerNotes.getAll().size() == 8; }));

    const auto goTo = [&] (const juce::String& text)
    {
        for (const auto& note : screen.services.listenerNotes.getAll())
            if (note.said.text == text)
            {
                playlist.goToListenerNote (note.name);
                break;
            }

        dispatchPendingMessages();
    };

    for (const auto bar : { 1, 2, 1 })
    {
        CAPTURE (bar);
        goTo ("Bass, bar " + juce::String (bar));
        CHECK (context.getSongSelection().getTracks() == std::vector { tracks[0] });
        CHECK (pianoRoll->isVisible());
        CHECK (pianoRoll->getClips() == std::vector { bass[(size_t) bar - 1] });
    }

    for (const auto bar : { 2, 1, 2 })
    {
        CAPTURE (bar);
        goTo ("Beat, bar " + juce::String (bar));
        CHECK (context.getSongSelection().getTracks() == std::vector { tracks[1] });
        CHECK (audioEditor->isVisible());
        CHECK (audioEditor->getClip() == beats[(size_t) bar - 1]);
    }

    CHECK (pianoRoll->getClips() == std::vector { bass[0] }); // as it was, behind the other

    // In a long clip the bar comes into view too.
    for (const auto bar : { 50, 2, 50, 99, 65, 99 })
    {
        CAPTURE (bar);
        goTo ("Pads, bar " + juce::String (bar));
        CHECK (pianoRoll->isVisible());
        CHECK (pianoRoll->getClips() == std::vector { bar < 65 ? pads : morePads });
        const auto x = pianoRoll->getView().beatToX (phazite::test::at (4.0 * (bar - 1)));
        CHECK (x >= 0.0);
        CHECK (x < pianoRoll->getWidth());
    }
}

TEST_CASE ("A listener's note brings back the song as it was shared: the version of it that was taken as Share was clicked, and the "
           "track whose stem it is about")
{
    const phazite::test::WithWeb web;
    phazite::test::SharingStandIn server;
    server.now = juce::Time::currentTimeMillis();
    MainScreen screen ({}, {}, MainScreen::Peer::onNoScreen, server.getAddress());
    auto& context = screen.session.getContext();
    auto& playlist = *phazite::test::findAll<phazite::ui::Playlist> (screen.window->getShell()).getFirst();
    const auto countTracks = [&context] { return phazite::getAllPlaylistTracks (context).size(); };

    const auto share = [&] (bool withStems)
    {
        auto* dialog = openDialog (screen, "project.export");
        auto* panel = dynamic_cast<phazite::ui::ExportPanel*> (dialog->getContentComponent());
        REQUIRE (panel != nullptr);
        panel->getWhatBox().setSelectedId (3, juce::sendNotificationSync);
        REQUIRE (phazite::test::dispatchMessagesUntil ([&screen] { return ! screen.services.sharing.isAsking(); }));
        panel->getShareForm()->copyText = [] (const juce::String&) {};
        CHECK (panel->getShareForm()->getStemsBox().isEnabled() == withStems); // as there are two that play something, or one
        panel->getShareForm()->getStemsBox().setToggleState (withStems, juce::sendNotificationSync);
        panel->getExportButton().onClick();
        REQUIRE (phazite::test::dispatchMessagesUntil ([panel] { return ! panel->isExporting(); }));
        closeDialog (screen, dialog);
        REQUIRE (phazite::test::waitForVersionHistory (context));
    };

    // Two mixes of it, the second with a track more, and one more since.
    screen.addNotes();
    REQUIRE (phazite::test::waitForVersionHistory (context));
    const auto numTracks = countTracks();
    const auto numVersions = phazite::getVersions (context).size();
    share (false);
    screen.addNotes();
    const auto last = phazite::getAllPlaylistTracks (context).back(); // the second that plays something
    share (true);
    screen.addNotes();
    REQUIRE (server.getMixes ("link-1").joinIntoString (", ") == "Mix 2 with 2 stems, Mix");
    const auto versions = phazite::getVersions (context);
    REQUIRE (versions.size() == numVersions + 2);
    CHECK (versions[0].name == "Mix 2");
    CHECK (versions[1].name == "Mix");
    CHECK (screen.session.isUntitled()); // no save of the project's own

    // Each note opens the one its writer heard, at its bar.
    server.setNotes ("link-1", { { .id = "early", .mix = 1, .at = 0.5, .bar = 1.25, .text = "Softer here" },
                                 { .id = "later",
                                   .mix = 2,
                                   .at = 1.0,
                                   .bar = 1.5,
                                   .text = "Louder drums",
                                   .stem = phazite::getTrackName (*phazite::findSong (context), last) } });
    screen.services.listenerNotes.look();
    REQUIRE (phazite::test::dispatchMessagesUntil ([&screen] { return ! screen.services.listenerNotes.isLooking(); }));
    const auto goTo = [&] (const juce::String& text)
    {
        for (const auto& note : screen.services.listenerNotes.getAll())
            if (note.said.text == text)
            {
                playlist.goToListenerNote (note.name);
                break;
            }
    };

    const auto open = [&] (const juce::String& text)
    {
        goTo (text);
        REQUIRE (phazite::test::finished (context, [&] { return screen.registry.invoke ("project.openListenerNoteVersion"); }));
        dispatchPendingMessages();
        return phazite::getOpenVersion (context);
    };

    // Its stem's track, though it is called otherwise by now.
    phazite::setTrackName (*phazite::findSong (context), last, "Kit");
    goTo ("Louder drums");
    CHECK (context.getSongSelection().getTracks() == std::vector { last });

    const auto getPlayhead = [&context] { return phazite::getPlayheadBeat (*phazite::findSong (context)).inBeats(); };
    CHECK (open ("Softer here") == versions[1].id);
    CHECK (countTracks() == numTracks);
    CHECK (getPlayhead() == doctest::Approx (1.0));
    CHECK (open ("Louder drums") == versions[0].id);
    CHECK (countTracks() == numTracks + 1);
    CHECK (getPlayhead() == doctest::Approx (2.0));
    const auto* pianoRoll = phazite::test::findAll<phazite::ui::PianoRoll> (screen.window->getShell()).getFirst();
    CHECK (pianoRoll->getClips() == std::vector { phazite::getMidiClipNearest (context, last, phazite::test::at (2.0)).value() });
    CHECK (phazite::getCurrentName (*screen.registry.find ("project.openListenerNoteVersion")) == "Back to Now");
    REQUIRE (screen.registry.invoke ("project.openListenerNoteVersion"));
    CHECK (phazite::getOpenVersion (context).isEmpty());
    CHECK (countTracks() == numTracks + 2);

    // Which it is is known still once the project was saved, closed and opened again, and never went to the server.
    REQUIRE (screen.registry.invoke ("project.save"));
    REQUIRE (phazite::test::dispatchMessagesUntil ([&screen] { return ! screen.session.isUntitled(); }));
    const auto file = screen.session.getProject()->getFile();
    screen.answerToSave = phazite::ProjectSession::UnsavedChanges::discard;
    REQUIRE (screen.session.createProject (phazite::NewProjectSettings {}).wasOk());
    screen.session.openFile (file);
    REQUIRE (phazite::test::dispatchMessagesUntil (
        [&] { return screen.session.getProject() != nullptr && screen.session.getProject()->getFile() == file; }));
    REQUIRE (phazite::test::waitForVersionHistory (context));
    REQUIRE (phazite::test::dispatchMessagesUntil ([&screen] { return ! screen.services.listenerNotes.isLooking(); }));
    CHECK (open ("Softer here") == versions[1].id);
    CHECK (countTracks() == numTracks);

    for (const auto& request : server.getRequests ("POST"))
        for (const auto& version : versions)
            CHECK (request.body.find (version.id.toStdString()) == std::string::npos);

    // One that can't be read, as what it is made of has gone from the project's folder: a notice says why.
    const auto pieces = phazite::getVersionsFolder (*phazite::findSong (context)).getChildFile ("pieces");

    for (const auto& pack : pieces.findChildFiles (juce::File::findFiles, false, "*.pack"))
        REQUIRE (pack.deleteFile());

    auto& notices = screen.window->getShell().getNotices();
    const auto numNotices = notices.getNumNotices();
    goTo ("Louder drums");
    REQUIRE (screen.registry.invoke ("project.openListenerNoteVersion"));
    REQUIRE (phazite::test::dispatchMessagesUntil ([&] { return notices.getNumNotices() > numNotices; }));
    CHECK (notices.getTitle (numNotices) == "Couldn't open the listener note's version");
    CHECK (notices.getText (numNotices) == phazite::getReadingProblem (context));
    CHECK (notices.getText (numNotices).startsWith ("\"Mix 2\" can't be opened"));
    CHECK (notices.isProblem (numNotices));
    CHECK (phazite::getOpenVersion (context) == versions[1].id); // still
}

TEST_CASE ("The Export window says that the project keeps the version shared, unless it can't be saved")
{
    const phazite::test::WithWeb web;
    phazite::test::SharingStandIn server;
    MainScreen screen ([] (phazite::Settings& settings) { settings.set (phazite::Settings::autoSave, false); }, {},
                       MainScreen::Peer::onNoScreen, server.getAddress());
    auto& context = screen.session.getContext();
    const auto saysSo = [&]
    {
        auto* dialog = openDialog (screen, "project.export");
        auto* panel = dynamic_cast<phazite::ui::ExportPanel*> (dialog->getContentComponent());
        REQUIRE (panel != nullptr);
        panel->getWhatBox().setSelectedId (3, juce::sendNotificationSync);
        const auto labels = phazite::test::findAll<juce::Label> (*panel->getShareForm());
        const auto says = std::ranges::any_of (labels, [] (const juce::Label* label)
                                               { return label->getText().contains ("The project keeps this version of the song"); });
        closeDialog (screen, dialog);
        return says;
    };

    const auto saveVersion = [&context] (const juce::String& name)
    {
        std::optional<juce::Result> saved;
        REQUIRE (phazite::saveVersionWith (context, name, {}, {}, [&saved] (juce::Result result) { saved = result; }));
        REQUIRE (phazite::test::dispatchMessagesUntil ([&saved] { return saved.has_value(); }));
        REQUIRE (saved->wasOk());
        REQUIRE (phazite::test::waitForVersionHistory (context));
    };

    screen.addNotes();
    REQUIRE (phazite::test::waitForVersionHistory (context));
    CHECK (saysSo());

    // A version saved and then the project, and one more, without which it is closed: the branch goes on from the file's song.
    saveVersion ("Verse 1");
    REQUIRE (screen.registry.invoke ("project.save"));
    REQUIRE (phazite::test::dispatchMessagesUntil ([&screen] { return ! screen.session.isUntitled(); }));
    REQUIRE (phazite::test::waitForVersionHistory (context));
    const auto file = screen.session.getProject()->getFile();
    screen.addNotes();
    saveVersion ("Verse 2");
    screen.answerToSave = phazite::ProjectSession::UnsavedChanges::discard;
    REQUIRE (screen.session.createProject (phazite::NewProjectSettings {}).wasOk());
    screen.session.openFile (file);
    REQUIRE (phazite::test::dispatchMessagesUntil (
        [&] { return screen.session.getProject() != nullptr && screen.session.getProject()->getFile() == file; }));
    REQUIRE (phazite::test::waitForVersionHistory (context));
    REQUIRE (phazite::countNewerVersions (context) == 1);
    phazite::test::withChangesIn (context);
    CHECK (saysSo()); // as the song is a version still
    screen.addNotes();
    CHECK_FALSE (saysSo());
}

TEST_CASE ("The welcome window asks for the usage numbers on a page of its own, where nothing is chosen beforehand")
{
    using Welcome = phazite::ui::WelcomePanel;
    MainScreen screen;
    auto& numbers = screen.services.usageNumbers;
    CHECK_FALSE (numbers.wasAsked());
    auto* dialog = openDialog (screen, "help.welcome");
    auto* panel = dynamic_cast<Welcome*> (dialog->getContentComponent());
    REQUIRE (panel != nullptr);
    CHECK (panel->getStepText() == "1 of 5");
    CHECK_FALSE (numbers.wasAsked()); // not before that page shows

    for (const auto expected : { Welcome::sound, Welcome::sounds, Welcome::usage })
    {
        panel->getNextButton().triggerClick();
        dispatchPendingMessages();
        CHECK (panel->getPage() == expected);
    }

    auto* page = panel->getUsagePage();
    REQUIRE (page != nullptr);
    CHECK (page->isShowing());
    CHECK (panel->getStepText() == "4 of 5");
    CHECK (numbers.wasAsked());
    CHECK_FALSE (numbers.isOn());
    CHECK (page->getState() == "");

    // A yes and a no look alike: as large as each other, and neither in the colour of the one to press.
    auto& send = page->getSendButton();
    auto& dontSend = page->getDontSendButton();
    CHECK (send.getButtonText() == "Send Usage Numbers");
    CHECK (dontSend.getButtonText() == "Don't Send");
    CHECK (send.getBounds().getWidth() == dontSend.getBounds().getWidth());
    CHECK (send.getBounds().getHeight() == dontSend.getBounds().getHeight());

    for (const auto colour : { juce::TextButton::buttonColourId, juce::TextButton::textColourOffId })
        CHECK (send.findColour (colour) == dontSend.findColour (colour));

    CHECK (panel->getCloseButton().getButtonText() == "Not Now");
    phazite::test::checkPaints (*panel, "The page that asks");

    juce::StringArray opened;
    page->openPage = [&opened] (const juce::String& address) { opened.add (address); };
    page->getTotalsButton().triggerClick();
    dispatchPendingMessages();
    CHECK (opened == juce::StringArray { "https://share.example.com/usage" });

    SUBCASE ("A no")
    {
        dontSend.triggerClick();
        dispatchPendingMessages();
        CHECK_FALSE (numbers.isOn());
        CHECK (page->getState() == "Phazite doesn't send them.");
    }

    SUBCASE ("A yes, which a no takes back")
    {
        send.triggerClick();
        dispatchPendingMessages();
        CHECK (numbers.isOn());
        CHECK (page->getState() == "Phazite sends them now.");
        CHECK (screen.registry.find ("options.usageNumbers")->isTicked());
        dontSend.triggerClick();
        dispatchPendingMessages();
        CHECK_FALSE (numbers.isOn());
        CHECK (page->getState() == "Phazite doesn't send them.");
    }

    CHECK (panel->getPage() == Welcome::usage);
    CHECK (panel->getCloseButton().getButtonText() == "Done");
    panel->getNextButton().triggerClick();
    dispatchPendingMessages();
    CHECK (panel->getPage() == Welcome::start);
    CHECK (panel->getStepText() == "5 of 5");

    // Opened again, it says what was answered.
    closeDialog (screen, dialog);
    panel = dynamic_cast<Welcome*> (openDialog (screen, "help.welcome")->getContentComponent());
    REQUIRE (panel != nullptr);
    panel->showPage (Welcome::usage);
    CHECK (panel->getUsagePage()->getState() == "Phazite doesn't send them.");
    CHECK (panel->getCloseButton().getButtonText() == "Done");
}

TEST_CASE ("Who wasn't asked for the usage numbers in the welcome window is asked once in a notice, as Phazite opens")
{
    using Welcome = phazite::ui::WelcomePanel;
    MainScreen screen ([] (phazite::Settings& settings) { settings.set (phazite::Settings::welcomeShown, true); });
    auto& numbers = screen.services.usageNumbers;
    auto& notices = screen.window->getShell().getNotices();

    SUBCASE ("Not asked yet")
    {
        screen.window->showWelcomeOnFirstRun();
        dispatchPendingMessages();
        CHECK (screen.getOpenDialogs().isEmpty());
        REQUIRE (notices.getNumNotices() == 1);
        CHECK (notices.getTitle (0) == "Help make Phazite better?");
        CHECK_FALSE (notices.isProblem (0));
        CHECK_FALSE (numbers.isOn());
        notices.countShown (10'000.0);
        CHECK (notices.getNumNotices() == 1); // until it is answered or closed

        SUBCASE ("Its button opens the page that asks")
        {
            notices.getActionButton (0)->triggerClick();
            dispatchPendingMessages();
            CHECK (notices.getNumNotices() == 0);
            REQUIRE (screen.getOpenDialogs().size() == 1);
            auto* panel = dynamic_cast<Welcome*> (screen.getOpenDialogs().getFirst()->getContentComponent());
            REQUIRE (panel != nullptr);
            CHECK (panel->getPage() == Welcome::usage);

            // Asked by now, and not answered.
            CHECK (panel->getUsagePage()->getState() == "");
            CHECK (panel->getCloseButton().getButtonText() == "Not Now");
        }

        SUBCASE ("Answered with a no meanwhile, on the page that Help opens, it goes")
        {
            numbers.answer (false);
            notices.countShown (1.0);
            CHECK (notices.getNumNotices() == 0);
        }

        SUBCASE ("Switched on in the settings meanwhile, it goes")
        {
            REQUIRE (screen.registry.invoke ("options.usageNumbers"));
            notices.countShown (1.0);
            CHECK (notices.getNumNotices() == 0);
        }

        SUBCASE ("Closed, it doesn't come back")
        {
            notices.getCloseButton (0).triggerClick();
            dispatchPendingMessages();
            screen.window->showWelcomeOnFirstRun();
            dispatchPendingMessages();
            CHECK (notices.getNumNotices() == 0);
            CHECK_FALSE (numbers.isOn());
        }
    }

    SUBCASE ("Asked before")
    {
        numbers.answer (false);
        screen.window->showWelcomeOnFirstRun();
        dispatchPendingMessages();
        CHECK (notices.getNumNotices() == 0);
    }
}

TEST_CASE ("The settings switch the usage numbers, and show what was sent of them last")
{
    MainScreen screen;
    auto& numbers = screen.services.usageNumbers;
    REQUIRE (screen.registry.invoke ("options.settings"));
    dispatchPendingMessages();
    auto* settings = dynamic_cast<phazite::ui::SettingsPanel*> (&screen.window->getShell().getModal()->getContent());
    REQUIRE (settings != nullptr);
    auto* row = settings->findRow ("Send Usage Numbers");
    REQUIRE (row != nullptr);
    CHECK (row->group == phazite::ui::SettingsPanel::privacy);
    CHECK (phazite::ui::getGroupName (row->group) == "Privacy");
    auto* box = dynamic_cast<juce::Button*> (row->getControl());
    REQUIRE (box != nullptr);
    CHECK_FALSE (box->getToggleState());
    box->setToggleState (true, juce::sendNotificationSync);
    dispatchPendingMessages();
    CHECK (numbers.isOn());
    CHECK (numbers.wasAsked());

    auto* sent = settings->findRow ("Usage Numbers Sent");
    REQUIRE (sent != nullptr);
    CHECK (sent->group == phazite::ui::SettingsPanel::privacy);
    auto* show = dynamic_cast<juce::Button*> (sent->getControl());
    REQUIRE (show != nullptr);
    CHECK (show->getButtonText() == "Show...");

    // Its window, from the button; another each time, as what it shows is read as it opens.
    const auto open = [&]
    {
        show->triggerClick();
        dispatchPendingMessages();
        REQUIRE (screen.getOpenDialogs().size() == 1);
        auto* dialog = screen.getOpenDialogs().getFirst();
        CHECK (dialog->getName() == "Usage Numbers Sent");
        auto* panel = dynamic_cast<phazite::ui::SentUsagePanel*> (dialog->getContentComponent());
        REQUIRE (panel != nullptr);
        phazite::test::checkPaints (*panel, "What was sent");
        return panel;
    };

    // Nothing was sent yet: today's, as they stand.
    numbers.countCommand ("edit.undo");
    auto* panel = open();
    CHECK (panel->getAbout() == "Nothing was sent yet. This is today so far, which goes once the day is over:");
    CHECK (panel->getText().contains ("\"edit.undo\": 1"));
    panel->getCloseButton().triggerClick();
    dispatchPendingMessages();
    CHECK (screen.getOpenDialogs().isEmpty());

    // What went last, word for word.
    const auto folder = screen.temp.folder.getChildFile ("Usage Numbers");
    REQUIRE (folder.createDirectory());
    REQUIRE (folder.getChildFile ("Sent.json").replaceWithText ("{ what was sent }"));
    panel = open();
    CHECK (panel->getAbout() == "This is what Phazite sent last, word for word:");
    CHECK (panel->getText() == "{ what was sent }");
    juce::StringArray opened;
    panel->openPage = [&opened] (const juce::String& address) { opened.add (address); };
    panel->getTotalsButton().triggerClick();
    dispatchPendingMessages();
    CHECK (opened == juce::StringArray { "https://share.example.com/usage" });
    panel->getCloseButton().triggerClick();
    dispatchPendingMessages();

    // Off again, and nothing was sent.
    REQUIRE (folder.getChildFile ("Sent.json").deleteFile());
    box->setToggleState (false, juce::sendNotificationSync);
    dispatchPendingMessages();
    CHECK_FALSE (numbers.isOn());
    panel = open();
    CHECK (panel->getAbout() == "Phazite hasn't sent any usage numbers.");
    CHECK (panel->getText() == "");
}

namespace
{
const juce::String crashReport = "Phazite crash report\n\nVersion: 0.2.0 (9173cdc1d0)\nSystem: Linux\nDay: 2026-12-30\n"
                                 "Open for: 12 minutes\nWhat happened: access violation reading 0x18\nThread: message thread\n\n"
                                 "Where:\n  Phazite+0x209e9\n  libc.so.6+0x2a1ca";

// The window that asks about the last run's crash, once it asks, which the main window's look around once a second leads to.
phazite::ui::CrashReportPanel& waitForCrashQuestion (MainScreen& screen)
{
    REQUIRE (phazite::test::dispatchMessagesUntil ([&screen] { return ! screen.getOpenDialogs().isEmpty(); }));
    REQUIRE (screen.getOpenDialogs().size() == 1);
    auto* panel = dynamic_cast<phazite::ui::CrashReportPanel*> (screen.getOpenDialogs().getFirst()->getContentComponent());
    REQUIRE (panel != nullptr);
    return *panel;
}

// Whether a dialog more is open once the window has tried to ask, as it does once a second.
bool asksAboutCrash (MainScreen& screen)
{
    const auto before = screen.getOpenDialogs().size();
    screen.window->askAboutCrash();
    dispatchPendingMessages();
    return screen.getOpenDialogs().size() > before;
}
} // namespace

TEST_CASE ("After a crash Phazite shows its report and asks whether it goes, which only a click says")
{
    const phazite::test::WithWeb web;
    std::atomic<int> status { 204 };
    phazite::test::ChatServer server { [&status] (const phazite::test::ChatServer::Request&)
                                       {
                                           phazite::test::ChatServer::Answer answer { .status = status };

                                           if (answer.status == 400)
                                               answer.pieces = { R"({"error":"bad_request","message":"No."})" };

                                           return answer;
                                       } };
    MainScreen screen ({}, {}, MainScreen::Peer::onNoScreen, server.getAddress(), crashReport);
    auto& notices = screen.window->getShell().getNotices();
    auto& panel = waitForCrashQuestion (screen);
    auto* dialog = screen.getOpenDialogs().getFirst();
    CHECK (dialog->getName() == "Send a crash report?");
    CHECK (panel.getText() == crashReport); // all that would go
    phazite::test::checkPaints (panel, "The question after a crash");

    // A yes and a no look alike, and neither has the keyboard: a key meant for the song presses none.
    auto& send = panel.getSendButton();
    auto& dontSend = panel.getDontSendButton();
    CHECK (send.getButtonText() == "Send");
    CHECK (dontSend.getButtonText() == "Don't Send");
    CHECK (send.getWidth() == dontSend.getWidth());
    CHECK (send.getHeight() == dontSend.getHeight());

    for (const auto colour : { juce::TextButton::buttonColourId, juce::TextButton::textColourOffId })
        CHECK (send.findColour (colour) == dontSend.findColour (colour));

    CHECK (juce::Component::getCurrentlyFocusedComponent() == &panel);
    giveKeyboardLate (dialog);
    CHECK (juce::Component::getCurrentlyFocusedComponent() == &panel);

    for (const auto key : { juce::KeyPress::spaceKey, juce::KeyPress::returnKey, juce::KeyPress::escapeKey })
        dialog->getPeer()->handleKeyPress (juce::KeyPress (key));

    // Tab leads to them all, first to what goes, into which nothing can be typed; nor is Escape an answer there.
    auto* text = phazite::test::findAll<juce::TextEditor> (panel).getFirst();
    REQUIRE (text != nullptr);

    for (juce::Component* next : std::initializer_list<juce::Component*> { text, &send, &dontSend })
    {
        dialog->getPeer()->handleKeyPress (juce::KeyPress (juce::KeyPress::tabKey));
        CHECK (juce::Component::getCurrentlyFocusedComponent() == next);

        for (const auto& key : { juce::KeyPress ('x', {}, 'x'), juce::KeyPress (juce::KeyPress::escapeKey) })
            dialog->getPeer()->handleKeyPress (key);
    }

    dispatchPendingMessages();
    CHECK (screen.getOpenDialogs().size() == 1);
    CHECK (panel.getText() == crashReport);
    CHECK (screen.services.crashReports.getReport() == crashReport);
    CHECK (server.countRequests() == 0);

    const auto isTold = [&notices] { return notices.getNumNotices() > 0; };
    const auto isForgotten = [&screen] { return ! screen.crashFolder.getChildFile ("Last.txt").existsAsFile(); };

    SUBCASE ("Sent, which it says")
    {
        send.triggerClick();
        REQUIRE (phazite::test::dispatchMessagesUntil (isTold));
        CHECK (notices.getTitle (0) == "Crash report sent");
        CHECK_FALSE (notices.isProblem (0));
        REQUIRE (server.countRequests() == 1);
        CHECK (server.getRequests()[0].path == "/api/v1/crashes");
        CHECK (phazite::toString (server.getRequests()[0].body) == crashReport);
    }

    SUBCASE ("Not sent yet, as the server can't take it")
    {
        status = 503;
        send.triggerClick();
        REQUIRE (phazite::test::dispatchMessagesUntil (isTold));
        CHECK (notices.getTitle (0) == "The crash report wasn't sent yet");
        CHECK (notices.getText (0) == "Phazite tries again the next time it opens.");
        CHECK_FALSE (notices.isProblem (0));
    }

    SUBCASE ("Not sent, as the server won't have it")
    {
        status = 400;
        send.triggerClick();
        REQUIRE (phazite::test::dispatchMessagesUntil (isTold));
        CHECK (notices.getTitle (0) == "The crash report wasn't sent");
        CHECK (notices.getText (0) == "Phazite's server didn't take it.");
    }

    SUBCASE ("A no")
    {
        dontSend.triggerClick();
        REQUIRE (phazite::test::dispatchMessagesUntil (isForgotten));
        CHECK (server.countRequests() == 0);
        CHECK (notices.getNumNotices() == 0);
    }

    SUBCASE ("Closed, which is a no")
    {
        dialog->closeButtonPressed();
        screen.window->askAboutCrash(); // at once, while that window is still there
        CHECK (screen.getOpenDialogs().isEmpty());
        REQUIRE (phazite::test::dispatchMessagesUntil (isForgotten));
        CHECK (server.countRequests() == 0);
        CHECK (notices.getNumNotices() == 0);
    }

    // Asked once.
    CHECK (screen.getOpenDialogs().isEmpty());
    CHECK (screen.services.crashReports.getReport().isEmpty());
    CHECK_FALSE (asksAboutCrash (screen));
}

TEST_CASE ("The question about a crash waits for whatever else has the window, and for the next start where nobody answers it")
{
    // This has the window from before Phazite is there, but for each of the looks below: the window looks by itself too, at a
    // time of its own, and would ask between two of them.
    juce::Component another;
    another.enterModalState (false);
    MainScreen screen ({}, {}, MainScreen::Peer::onNoScreen, "https://share.example.com", crashReport);
    CHECK_FALSE (asksAboutCrash (screen));

    const auto asksWithoutThat = [&another, &screen]
    {
        another.exitModalState();
        const auto asks = asksAboutCrash (screen);
        another.enterModalState (false);
        return asks;
    };

    // The settings.
    REQUIRE (screen.registry.invoke ("options.settings"));
    REQUIRE (screen.window->getShell().getModal() != nullptr);
    CHECK_FALSE (asksWithoutThat());
    screen.window->getShell().closeModal();

    // A dialog.
    auto* dialog = openDialog (screen, "help.about");
    CHECK_FALSE (asksWithoutThat());
    closeDialog (screen, dialog);

    // The mouse, with its button down.
    phazite::test::Mouse mouse (*screen.window);
    mouse.press (screen.window->getLocalBounds().getCentre());
    CHECK_FALSE (asksWithoutThat());
    mouse.release();

    // A text field, as it would take the keys from there in the middle of a word.
    {
        juce::TextEditor field;
        screen.window->getShell().addAndMakeVisible (field);
        field.setBounds (0, 0, 100, 20);
        field.grabKeyboardFocus();
        REQUIRE (field.hasKeyboardFocus (false));
        CHECK_FALSE (asksWithoutThat());
    }

    // Another program, for the same reason.
    screen.isInFront = false;
    CHECK_FALSE (asksWithoutThat());
    screen.isInFront = true;

    // The session at work: here a close, which waits for its question's answer.
    std::function<void (phazite::ProjectSession::UnsavedChanges)> answerToClose;
    screen.session.askToSave = [&answerToClose] (const juce::File&, const juce::String&, auto answer)
    { answerToClose = std::move (answer); };
    screen.addNotes();
    screen.quit();
    REQUIRE (phazite::test::dispatchMessagesUntil ([&answerToClose] { return answerToClose != nullptr; }));
    CHECK_FALSE (asksWithoutThat());
    answerToClose (phazite::ProjectSession::UnsavedChanges::cancel);

    // Nothing else: it asks, and once at a time.
    another.exitModalState();
    waitForCrashQuestion (screen);
    CHECK_FALSE (asksAboutCrash (screen));

    // It holds up no quit: it goes without an answer, and comes back where Phazite goes on after all.
    answerToClose = nullptr;
    screen.quit();
    REQUIRE (phazite::test::dispatchMessagesUntil ([&answerToClose] { return answerToClose != nullptr; }));
    CHECK (screen.getOpenDialogs().isEmpty());
    answerToClose (phazite::ProjectSession::UnsavedChanges::cancel);
    waitForCrashQuestion (screen);

    // Phazite closes with the question open.
    screen.window = nullptr;
    dispatchPendingMessages();
    CHECK (screen.services.crashReports.getReport() == crashReport);
    CHECK (screen.crashFolder.getChildFile ("Last.txt").existsAsFile());
}

TEST_CASE ("That Phazite crashed is one of the usage numbers, whatever becomes of the crash's report")
{
    for (const auto& report : { juce::String(), crashReport })
    {
        MainScreen screen ([] (phazite::Settings& settings) { settings.set (phazite::Settings::sendUsageNumbers, true); }, {},
                           MainScreen::Peer::onNoScreen, "https://share.example.com", report);
        CHECK (screen.services.usageNumbers.getToday().contains (report.isEmpty() ? "\"crashed\": false" : "\"crashed\": true"));
    }
}

TEST_CASE ("A key held down in the main window is one use of its command")
{
    MainScreen screen ([] (phazite::Settings& settings) { settings.set (phazite::Settings::sendUsageNumbers, true); });
    auto& numbers = screen.services.usageNumbers;
    auto* peer = screen.window->getPeer();
    REQUIRE (peer != nullptr);

    for (int i = 0; i < 5; ++i)
        peer->handleKeyPress (juce::KeyPress ('='));

    CHECK (numbers.getToday().contains ("\"view.zoomIn\": 1"));

    // Let go, as no key is really down here, and pressed again.
    peer->handleKeyUpOrDown (false);
    peer->handleKeyPress (juce::KeyPress ('='));
    CHECK (numbers.getToday().contains ("\"view.zoomIn\": 2"));
}

TEST_CASE ("The usage numbers know which part of Phazite a component is in, wherever it shows")
{
    using Part = phazite::UsageNumbers::Part;
    phazite::test::SandboxedPlugins sandboxed;
    MainScreen screen;
    auto& shell = screen.window->getShell();
    const auto find = [&screen] (juce::Component* component)
    {
        REQUIRE (component != nullptr);
        return screen.window->findPart (*component);
    };

    CHECK (find (&shell.getTitleBar()) == Part::topBar);
    CHECK (find (&shell.getStatusBar()) == Part::topBar);
    CHECK (find (&shell.getActivityBar()) == Part::topBar);
    CHECK (find (phazite::test::findAll<phazite::ui::Browser> (shell).getFirst()) == Part::browser);
    CHECK (find (phazite::test::findAll<phazite::ui::ProjectView> (shell).getFirst()) == Part::project);
    CHECK (find (phazite::test::findAll<phazite::ui::VersionsView> (shell).getFirst()) == Part::versions);
    CHECK (find (phazite::test::findAll<phazite::ui::AssistantView> (shell).getFirst()) == Part::assistant);
    CHECK (find (phazite::test::findAll<phazite::ui::Inspector> (shell).getFirst()) == Part::inspector);
    CHECK (find (phazite::test::findAll<phazite::ui::PianoRoll> (shell).getFirst()) == Part::pianoRoll);
    CHECK (find (phazite::test::findAll<phazite::ui::AudioClipEditor> (shell).getFirst()) == Part::audioClipEditor);

    // One deep inside; and what is in none.
    auto* playlist = phazite::test::findAll<phazite::ui::Playlist> (shell).getFirst();
    REQUIRE (playlist != nullptr);
    CHECK (find (playlist) == Part::playlist);
    CHECK (find (phazite::test::findAll<juce::ScrollBar> (*playlist).getFirst()) == Part::playlist);
    CHECK (find (&shell) == std::nullopt);
    CHECK (find (phazite::test::findAll<phazite::ui::PanelDivider> (shell).getFirst()) == std::nullopt);

    // These once they show, in the playlist's place or beside it.
    REQUIRE (screen.registry.invoke ("view.mixer"));
    dispatchPendingMessages();
    CHECK (find (phazite::test::findAll<phazite::ui::MixerView> (shell).getFirst()) == Part::mixer);
    REQUIRE (screen.registry.invoke ("view.devices"));
    dispatchPendingMessages();
    CHECK (find (phazite::test::findAll<phazite::ui::DevicesView> (shell).getFirst()) == Part::devices);

    // The settings, in their card over the rest.
    REQUIRE (screen.registry.invoke ("options.settings"));
    dispatchPendingMessages();
    CHECK (find (&shell.getModal()->getContent()) == Part::windows);
    shell.closeModal();

    // A dialog, in a window of its own.
    auto* about = openDialog (screen, "help.about");
    CHECK (find (about) == Part::windows);
    CHECK (find (about->getContentComponent()->getChildComponent (0)) == Part::windows);
    closeDialog (screen, about);

    // The Genre Guide, in the one it stays open in.
    CHECK (find (&openGenreGuide (screen).getPanel().getUseSectionsButton()) == Part::windows);
}

TEST_CASE ("Without a sharing server the main window has no word of sharing")
{
    MainScreen screen ({}, {}, MainScreen::Peer::onNoScreen, {});
    auto recent = 0;
    const auto found = checkMenus (screen, recent);

    for (const auto* id : { "project.sharedSongs", "project.lookForListenerNotes", "project.openListenerNoteVersion",
                            "transport.nextListenerNote", "view.listenerNotes", "options.usageNumbers", "options.sentUsageNumbers" })
    {
        CAPTURE (id);
        CHECK (screen.registry.find (id) == nullptr);
        CHECK_FALSE (found.contains (id));
    }

    screen.addNotes();
    auto* panel = dynamic_cast<phazite::ui::ExportPanel*> (openDialog (screen, "project.export")->getContentComponent());
    REQUIRE (panel != nullptr);
    CHECK (panel->getShareForm() == nullptr);
    closeDialog (screen, screen.getOpenDialogs().getFirst());

    // Nor does it ask for anything to be sent there.
    auto* welcome = dynamic_cast<phazite::ui::WelcomePanel*> (openDialog (screen, "help.welcome")->getContentComponent());
    REQUIRE (welcome != nullptr);
    CHECK (welcome->getStepText() == "1 of 4");
    CHECK (welcome->getUsagePage() == nullptr);
    closeDialog (screen, screen.getOpenDialogs().getFirst());
    screen.services.settings.set (phazite::Settings::welcomeShown, true);
    screen.window->showWelcomeOnFirstRun();
    dispatchPendingMessages();
    CHECK (screen.window->getShell().getNotices().getNumNotices() == 0);
    REQUIRE (screen.registry.invoke ("options.settings"));
    dispatchPendingMessages();
    auto* settings = dynamic_cast<phazite::ui::SettingsPanel*> (&screen.window->getShell().getModal()->getContent());
    REQUIRE (settings != nullptr);

    for (const auto* row : settings->getShownRows())
        CHECK (row->group != phazite::ui::SettingsPanel::privacy);
}

TEST_CASE ("A window maximized on another screen than the one it goes back to opens maximized on that screen next time")
{
    using phazite::Settings;
    const juce::Array<juce::Rectangle<int>> twoScreens { juce::Rectangle<int> (0, 0, 1920, 1040),
                                                         juce::Rectangle<int> (1920, 0, 1280, 984) };

    // Where it goes back to, moved onto the screen it is maximized on: as far from its corner, no larger, on it.
    const juce::Rectangle<int> restored (320, 120, 1280, 800);
    CHECK (phazite::keepRestoredOnScreen (restored, twoScreens[0], twoScreens) == restored);
    CHECK (phazite::keepRestoredOnScreen (restored, twoScreens[1], twoScreens) == juce::Rectangle<int> (1920, 120, 1280, 800));
    CHECK (phazite::keepRestoredOnScreen ({ 100, 50, 400, 300 }, twoScreens[1], twoScreens) == juce::Rectangle<int> (2020, 50, 400, 300));
    CHECK (phazite::keepRestoredOnScreen ({ 0, 0, 2000, 1100 }, twoScreens[1], twoScreens) == twoScreens[1]);
    CHECK (phazite::keepRestoredOnScreen ({ 5000, 0, 400, 300 }, twoScreens[1], twoScreens)
           == juce::Rectangle<int> (400, 300).withCentre (twoScreens[1].getCentre()));
    CHECK (phazite::keepRestoredOnScreen (restored, { 9000, 0, 100, 100 }, twoScreens) == restored);

    juce::String place;

    {
        // The first start, maximized on the main screen; then, still maximized, moved to the second screen and closed so.
        MainScreen screen ({}, twoScreens);
        REQUIRE (screen.window->isFullScreen());
        screen.window->setBounds (twoScreens[1]);
        screen.window = nullptr;
        place = screen.services.settings.get (Settings::windowPlace);
        CHECK (place == "1920 120 1280 800");
        CHECK (screen.services.settings.get (Settings::windowMaximized));
    }

    {
        // Opened again: maximized, going back to a place on the second screen.
        MainScreen screen ([place] (Settings& settings) { settings.set (Settings::windowPlace, place); }, twoScreens);
        CHECK (screen.window->isFullScreen());
        REQUIRE (screen.window->getPeer() != nullptr);
        CHECK (screen.window->getPeer()->getNonFullScreenBounds() == juce::Rectangle<int> (1920, 120, 1280, 800));
    }
}

TEST_CASE ("The main window opens where it was closed, maximized if it was, and only on a screen that still exists")
{
    // Roadmap S1.15: it opened at 1280 by 800 on the main screen every time.
    using phazite::Settings;
    const juce::Array<juce::Rectangle<int>> twoScreens { juce::Rectangle<int> (0, 0, 1920, 1040),
                                                         juce::Rectangle<int> (1920, 0, 1280, 984) };
    const auto startingWith = [] (const juce::String& place, bool maximized)
    {
        return [place, maximized] (Settings& settings)
        {
            settings.set (Settings::windowPlace, place);
            settings.set (Settings::windowMaximized, maximized);
        };
    };

    juce::String place;
    auto maximized = false;

    {
        // The first time: maximized, so that the device editors have the whole screen's room; un-maximized, its default
        // size, centred on the main screen.
        MainScreen screen ({}, twoScreens);
        CHECK (screen.services.settings.get (Settings::windowMaximized));
        CHECK (screen.window->isFullScreen());
        REQUIRE (screen.window->getPeer() != nullptr);
        CHECK (screen.window->getPeer()->getNonFullScreenBounds() == juce::Rectangle<int> (320, 120, 1280, 800));
        screen.window->setFullScreen (false);
        CHECK_FALSE (screen.window->isFullScreen());
        CHECK_FALSE (screen.services.settings.get (Settings::windowMaximized));
        CHECK (screen.window->getBounds() == juce::Rectangle<int> (320, 120, 1280, 800));

        // Moved onto the second screen, and smaller: kept as it goes.
        screen.window->setBounds (2000, 40, 1000, 700);
        CHECK (screen.services.settings.get (Settings::windowPlace) == "2000 40 1000 700");

        // Maximized there, and closed so: the place it goes back to stays.
        screen.window->setFullScreen (true);
        screen.window = nullptr;
        place = screen.services.settings.get (Settings::windowPlace);
        maximized = screen.services.settings.get (Settings::windowMaximized);
        CHECK (place == "2000 40 1000 700");
        CHECK (maximized);
    }

    {
        // Opened again: maximized, going back to where it was.
        MainScreen screen (startingWith (place, maximized), twoScreens);
        CHECK (screen.window->isFullScreen());
        REQUIRE (screen.window->getPeer() != nullptr);
        CHECK (screen.window->getPeer()->getNonFullScreenBounds() == juce::Rectangle<int> (2000, 40, 1000, 700));
    }

    {
        // The second screen gone: the default place on the main one.
        MainScreen screen (startingWith (place, false), { twoScreens.getFirst() });
        CHECK (screen.window->getBounds() == juce::Rectangle<int> (320, 120, 1280, 800));
    }

    {
        // Larger than the screen it is mostly on, and partly off it: fitted to it.
        MainScreen screen (startingWith ("-50 -30 2500 1400", false), { twoScreens.getFirst() });
        CHECK (screen.window->getBounds() == twoScreens.getFirst());
    }
}

namespace
{
// A render of the test's own, which renders nothing, for the progress window to show; gone says when it is deleted.
struct StandInRender final : phazite::ProgressItem
{
    explicit StandInRender (juce::String name, bool* goneFlag = nullptr)
        : title (std::move (name)),
          gone (goneFlag)
    {
    }

    ~StandInRender() override
    {
        if (gone != nullptr)
            *gone = true;
    }

    float getProgress() const override { return 0.0f; }
    juce::String getTitle() const override { return title; }

    const juce::String title;
    bool* const gone;
};

// Hands a stand-in to the window to run, and returns it as the window's host names it.
const phazite::ProgressItem* runStandIn (MainScreen& screen, const juce::String& title, bool* gone = nullptr)
{
    auto render = std::make_unique<StandInRender> (title, gone);
    const phazite::ProgressItem* item = render.get();
    screen.window->runProgress (std::move (render));
    dispatchPendingMessages();
    return item;
}

// The dialogs open now with a title.
int countShowing (const MainScreen& screen, const juce::String& title)
{
    int count = 0;

    for (auto* dialog : screen.getOpenDialogs())
        if (dialog->getName() == title)
            ++count;

    return count;
}

// Whether the progress window shows that one (compared, never touched: it may be gone).
bool isShowingItem (const MainScreen& screen, const phazite::ProgressItem* item)
{
    for (auto* dialog : screen.getOpenDialogs())
        if (const auto* panel = dynamic_cast<const phazite::ui::ProgressPanel*> (dialog->getContentComponent());
            panel != nullptr && panel->shows (item))
            return true;

    return false;
}

bool isShowing (const MainScreen& screen, const juce::String& title)
{
    for (auto* dialog : screen.getOpenDialogs())
        if (dialog->getName() == title)
            return true;

    return false;
}

// Holds every job's read where it starts until let go (known bug 123's review: a slow read).
struct ReadGate
{
    explicit ReadGate (phazite::AudioWork& w)
        : work (w)
    {
        work.setOnReadStep (
            [this] (int, const phazite::BackgroundJobs::ShouldStop& stop)
            {
                while (! letGo && ! stop())
                    juce::Thread::sleep (1);
            });
    }

    ~ReadGate() { work.setOnReadStep (nullptr); }

    phazite::AudioWork& work;
    std::atomic<bool> letGo { false };
};
} // namespace

TEST_CASE ("While audio work reads, the window takes no input: an undo, a click, a drag and the wheel change nothing and wait for "
           "nothing, and the work's step comes right after the step before it")
{
    MainScreen screen;
    auto& context = screen.session.getContext();
    auto& song = *phazite::findSong (context);
    REQUIRE (screen.registry.invoke ("track.add"));
    const auto track = phazite::getAllPlaylistTracks (context).back();
    const auto clips =
        phazite::importFiles (context, { phazite::test::writeSound (screen.temp.folder.getChildFile ("Tone.wav"), 2.0).getFullPathName() },
                              track, phazite::test::at (0.0));
    REQUIRE (clips.size() == 1);
    dispatchPendingMessages();

    const auto stepBefore = phazite::describeUndo (&song);
    const auto songBefore = phazite::test::writeSong (song, phazite::test::SongPart::whole);
    ReadGate gate (phazite::getAudioWork (context));
    phazite::normalizeClip (context, clips[0]);
    CHECK (phazite::InputHold::isHold (juce::Component::getCurrentlyModalComponent()));

    // In the first second: Ctrl+Z, a click and a drag in the middle of the window, and the wheel there.
    auto* peer = screen.window->getPeer();
    REQUIRE (peer != nullptr);
    peer->handleKeyPress (juce::KeyPress ('z', juce::ModifierKeys::commandModifier, 0));
    phazite::test::Mouse mouse (*screen.window);
    const auto middle = screen.window->getLocalBounds().getCentre();
    mouse.click (middle);
    mouse.press (middle);
    mouse.dragTo (middle + juce::Point<int> (80, 30));
    mouse.release();
    mouse.wheel (middle, 0.5f);
    dispatchPendingMessages();
    CHECK (phazite::describeUndo (&song) == stepBefore);
    CHECK (phazite::test::writeSong (song, phazite::test::SongPart::whole) == songBefore);

    // Let go: its step, and nothing of what was tried meanwhile after it.
    gate.letGo = true;
    phazite::test::waitForAudioWork (context);
    dispatchPendingMessages();
    CHECK (juce::Component::getCurrentlyModalComponent() == nullptr);
    CHECK (phazite::describeUndo (&song) == juce::String ("Undo Normalize Clip"));
    phazite::undo (song);
    CHECK (phazite::describeUndo (&song) == stepBefore);
    CHECK (phazite::test::writeSong (song, phazite::test::SongPart::whole) == songBefore);
}

TEST_CASE ("A render asked for while another's window shows waits its turn, whichever came first, and neither is cancelled")
{
    MainScreen screen;
    auto& context = screen.session.getContext();
    auto& work = phazite::getAudioWork (context);
    work.setShowAfter (0);
    REQUIRE (screen.registry.invoke ("track.add"));
    const auto track = phazite::getAllPlaylistTracks (context).back();
    const auto sound = phazite::test::writeSound (screen.temp.folder.getChildFile ("Take.wav"), 2.0);

    SUBCASE ("The import's window first: a save's wait asked for meanwhile waits for it")
    {
        ReadGate gate (work);
        REQUIRE (phazite::importFilesInBackground (context, { sound.getFullPathName() }, track, phazite::test::at (0.0)));
        REQUIRE (phazite::test::dispatchMessagesUntil ([&screen] { return isShowing (screen, "Importing Take.wav"); }));

        const auto* waiting = runStandIn (screen, "Waiting for the plug-ins");
        CHECK (isShowing (screen, "Importing Take.wav"));
        CHECK_FALSE (isShowing (screen, "Waiting for the plug-ins"));

        gate.letGo = true;
        phazite::test::waitForAudioWork (context);
        CHECK (phazite::getClips (context, track).size() == 1); // not cancelled: it landed
        REQUIRE (phazite::test::dispatchMessagesUntil ([&screen] { return isShowing (screen, "Waiting for the plug-ins"); }));
        screen.window->progressFinished (waiting, "Waiting for the plug-ins", juce::Result::ok());
    }

    SUBCASE ("Another's window first: the import's waits for it, and reads meanwhile")
    {
        const auto* freezing = runStandIn (screen, "Freezing Bass");
        REQUIRE (isShowing (screen, "Freezing Bass"));

        ReadGate gate (work);
        REQUIRE (phazite::importFilesInBackground (context, { sound.getFullPathName() }, track, phazite::test::at (0.0)));
        dispatchPendingMessages();
        CHECK (isShowing (screen, "Freezing Bass"));
        CHECK_FALSE (isShowing (screen, "Importing Take.wav"));

        screen.window->progressFinished (freezing, "Freezing Bass", juce::Result::ok());
        REQUIRE (phazite::test::dispatchMessagesUntil ([&screen] { return isShowing (screen, "Importing Take.wav"); }));
        gate.letGo = true;
        phazite::test::waitForAudioWork (context);
        CHECK (phazite::getClips (context, track).size() == 1);
    }

    work.setShowAfter (phazite::AudioWork::showAfterMilliseconds);
}

TEST_CASE ("The progress window tells apart two of the same title: the one that ends goes, the other still shows or waits")
{
    bool firstGone = false, secondGone = false, thirdGone = false; // before the screen, whose window deletes the stand-ins
    MainScreen screen;

    SUBCASE ("The one that shows ends while one of its title waits: the one waiting shows next")
    {
        const auto* first = runStandIn (screen, "Freezing Bass", &firstGone);
        const auto* second = runStandIn (screen, "Freezing Bass", &secondGone);
        REQUIRE (isShowingItem (screen, first));

        screen.window->progressFinished (first, "Freezing Bass", juce::Result::ok());
        CHECK (firstGone);
        CHECK_FALSE (secondGone);
        REQUIRE (phazite::test::dispatchMessagesUntil ([&screen, second] { return isShowingItem (screen, second); }));
        CHECK (countShowing (screen, "Freezing Bass") == 1);
    }

    SUBCASE ("Two of a title wait, and the second ends first: it goes, and the first shows in its turn")
    {
        const auto* shown = runStandIn (screen, "Bouncing Lead", &firstGone);
        const auto* second = runStandIn (screen, "Freezing Bass", &secondGone);
        const auto* third = runStandIn (screen, "Freezing Bass", &thirdGone);

        screen.window->progressFinished (third, "Freezing Bass", juce::Result::ok());
        CHECK (thirdGone);
        CHECK_FALSE (secondGone);
        CHECK (isShowingItem (screen, shown));

        screen.window->progressFinished (shown, "Bouncing Lead", juce::Result::ok());
        CHECK (firstGone);
        REQUIRE (phazite::test::dispatchMessagesUntil ([&screen, second] { return isShowingItem (screen, second); }));
        CHECK_FALSE (secondGone);
    }

    SUBCASE ("One that couldn't start, of the title of the one that shows: told, and the one that shows stays")
    {
        const auto* shown = runStandIn (screen, "Freezing Bass", &firstGone);
        screen.window->progressFinished (nullptr, "Freezing Bass", juce::Result::fail ("Bass is frozen already."));
        dispatchPendingMessages();
        CHECK_FALSE (firstGone);
        CHECK (isShowingItem (screen, shown));
    }
}

namespace
{
// Something in progress that ends only as its window says, as a command's wait for the plug-ins' states does
// (app/ProjectSession.cpp: WaitForStates, whose second way out is Go On Without Them): what it was told, and when it is gone.
struct WindowEndedItem final : phazite::ProgressItem
{
    // Each call stamped with its place in the order they came, from 1; 0 while it hasn't come.
    struct Told
    {
        int calls = 0, cancelled = 0, wentOn = 0;
        bool gone = false;
    };

    WindowEndedItem (juce::String goOnName, Told& toldTo)
        : goOnText (std::move (goOnName)),
          told (toldTo)
    {
    }

    ~WindowEndedItem() override { told.gone = true; }

    float getProgress() const override { return -1.0f; }
    juce::String getTitle() const override { return "Waiting for the plug-ins"; }
    juce::String getGoOnName() const override { return goOnText; }
    void goOn() override { told.wentOn = ++told.calls; }
    void cancel() override { told.cancelled = ++told.calls; }

    const juce::String goOnText;
    Told& told;
};

phazite::ui::ProgressPanel* findProgressWindow (const MainScreen& screen)
{
    for (auto* dialog : screen.getOpenDialogs())
        if (auto* panel = dynamic_cast<phazite::ui::ProgressPanel*> (dialog->getContentComponent()))
            return panel;

    return nullptr;
}
} // namespace

TEST_CASE ("The progress window's Cancel, clicked, cancels what it shows and closes; its Go On, where offered, goes on first")
{
    WindowEndedItem::Told told; // before the screen, whose window deletes the stand-in
    MainScreen screen;

    // What the window shows, once it shows it.
    const auto show = [&screen, &told] (const juce::String& goOnName)
    {
        screen.window->runProgress (std::make_unique<WindowEndedItem> (goOnName, told));
        REQUIRE (phazite::test::dispatchMessagesUntil ([&screen] { return findProgressWindow (screen) != nullptr; }));
        return findProgressWindow (screen);
    };

    const auto closed = [&screen]
    { return phazite::test::dispatchMessagesUntil ([&screen] { return screen.getOpenDialogs().isEmpty(); }); };

    SUBCASE ("A render, which has Cancel alone")
    {
        auto* panel = show ({});
        CHECK_FALSE (panel->getGoOnButton().isVisible());
        auto& cancel = panel->getCancelButton();
        REQUIRE (cancel.isShowing());

        phazite::test::Mouse (cancel).click (cancel.getLocalBounds().getCentre());
        CHECK (told.cancelled == 1);
        CHECK (told.wentOn == 0);
        CHECK (told.gone);
        CHECK (closed());
    }

    SUBCASE ("A command's wait, which offers to go on without what it waits for: Go On goes on, then closes as Cancel does")
    {
        auto* panel = show ("Go On Without Them");
        auto& goOn = panel->getGoOnButton();
        REQUIRE (goOn.isShowing());
        CHECK (goOn.getButtonText() == "Go On Without Them");

        phazite::test::Mouse (goOn).click (goOn.getLocalBounds().getCentre());
        CHECK (told.wentOn == 1);    // first
        CHECK (told.cancelled == 2); // then the window's Cancel, as it closes
        CHECK (told.gone);
        CHECK (closed());
    }

    SUBCASE ("The same wait's Cancel drops it, without going on")
    {
        auto* panel = show ("Go On Without Them");
        auto& cancel = panel->getCancelButton();
        REQUIRE (cancel.isShowing());

        phazite::test::Mouse (cancel).click (cancel.getLocalBounds().getCentre());
        CHECK (told.cancelled == 1);
        CHECK (told.wentOn == 0);
        CHECK (told.gone);
        CHECK (closed());
    }
}

TEST_CASE ("A wait of the project's and a render share the progress window's queue, each in its turn, each going as it ends")
{
    bool renderGone = false; // before the screen, whose window deletes the stand-in
    MainScreen screen;
    auto& context = screen.session.getContext();
    screen.session.setWorkShownAfter (0);

    SUBCASE ("A render shows: the wait waits its turn, and shows once the render ends")
    {
        const auto* render = runStandIn (screen, "Freezing Bass", &renderGone);
        auto hold = context.holdForWork ("Reading branch 'main'", [] (const juce::String&) {}, {});
        dispatchPendingMessages();
        CHECK (isShowing (screen, "Freezing Bass"));
        CHECK_FALSE (isShowing (screen, "Reading branch 'main'"));

        screen.window->progressFinished (render, "Freezing Bass", juce::Result::ok());
        CHECK (renderGone);
        REQUIRE (phazite::test::dispatchMessagesUntil ([&screen] { return isShowing (screen, "Reading branch 'main'"); }));

        hold = nullptr; // the work done: its window goes
        dispatchPendingMessages();
        CHECK (screen.getOpenDialogs().isEmpty());
    }

    SUBCASE ("The wait shows, and a render of its title waits: the wait's end takes its own window, and the render shows")
    {
        auto hold = context.holdForWork ("Freezing Bass", [] (const juce::String&) {}, {});
        REQUIRE (phazite::test::dispatchMessagesUntil ([&screen] { return isShowing (screen, "Freezing Bass"); }));
        const auto* render = runStandIn (screen, "Freezing Bass", &renderGone);
        CHECK (countShowing (screen, "Freezing Bass") == 1);
        CHECK_FALSE (isShowingItem (screen, render)); // the wait's

        hold = nullptr;
        CHECK_FALSE (renderGone);
        REQUIRE (phazite::test::dispatchMessagesUntil ([&screen, render] { return isShowingItem (screen, render); }));
        CHECK (countShowing (screen, "Freezing Bass") == 1);
    }

    screen.session.setWorkShownAfter (1000);
}

TEST_CASE ("While audio work holds the window, the transport's keys pass, each press of them, and every other key waits for "
           "nothing")
{
    MainScreen screen;
    auto& context = screen.session.getContext();
    REQUIRE (screen.registry.invoke ("track.add"));
    const auto track = phazite::getAllPlaylistTracks (context).back();
    const auto clips =
        phazite::importFiles (context, { phazite::test::writeSound (screen.temp.folder.getChildFile ("Tone.wav"), 2.0).getFullPathName() },
                              track, phazite::test::at (0.0));
    REQUIRE (clips.size() == 1);
    dispatchPendingMessages();

    // What the keys run.
    struct Invoked final : phazite::CommandRegistry::Listener
    {
        void commandAdded (const phazite::Command&) override {}
        void commandInvoked (const phazite::Command& command) override { ids.add (command.id); }
        juce::StringArray ids;
    } invoked;

    screen.registry.addListener (&invoked);
    auto* peer = screen.window->getPeer();
    REQUIRE (peer != nullptr);
    const juce::KeyPress space (juce::KeyPress::spaceKey);
    auto& song = *phazite::findSong (context);
    ReadGate gate (phazite::getAudioWork (context));
    const auto hold = [&]
    {
        phazite::normalizeClip (context, clips[0]);
        REQUIRE (phazite::InputHold::isHold (juce::Component::getCurrentlyModalComponent()));
    };
    const auto letGo = [&]
    {
        gate.letGo = true;
        phazite::test::waitForAudioWork (context);
        dispatchPendingMessages();
        REQUIRE (juce::Component::getCurrentlyModalComponent() == nullptr);
    };

    SUBCASE ("Space starts the song, let go and pressed again it stops it; Ctrl+Z waits for nothing")
    {
        hold();
        peer->handleKeyPress (space);
        peer->handleKeyPress (juce::KeyPress ('z', juce::ModifierKeys::commandModifier, 0));
        CHECK (invoked.ids == juce::StringArray { "transport.playStop" });
        CHECK (phazite::isSongPlaying (song));

        peer->handleKeyUpOrDown (false);
        peer->handleKeyPress (space);
        CHECK (invoked.ids == juce::StringArray { "transport.playStop", "transport.playStop" });
        CHECK_FALSE (phazite::isSongPlaying (song));
        letGo();
    }

    SUBCASE ("Space pressed before the hold and let go during it: pressed again during it, it stops the song")
    {
        peer->handleKeyPress (space);
        REQUIRE (phazite::isSongPlaying (song));
        hold();
        peer->handleKeyUpOrDown (false);
        peer->handleKeyPress (space);
        CHECK (invoked.ids == juce::StringArray { "transport.playStop", "transport.playStop" });
        CHECK_FALSE (phazite::isSongPlaying (song));
        letGo();
    }

    SUBCASE ("Space pressed during the hold and let go after it: pressed again after it, it stops the song")
    {
        hold();
        peer->handleKeyPress (space);
        REQUIRE (phazite::isSongPlaying (song));
        letGo();
        peer->handleKeyUpOrDown (false);
        peer->handleKeyPress (space);
        CHECK (invoked.ids == juce::StringArray { "transport.playStop", "transport.playStop" });
        CHECK_FALSE (phazite::isSongPlaying (song));
    }

    screen.registry.removeListener (&invoked);

    if (phazite::isSongPlaying (song))
        REQUIRE (screen.registry.invoke ("transport.playStop"));
}

TEST_CASE ("While work holds the window with the settings open over it, Space starts nothing, in the window or in the progress "
           "window; Escape still cancels the work")
{
    // Known bug 217: the hold let its own keys through (play and stop among them) over the settings' card, so Space started the
    // song behind it. Each asks the window's gate, which lets through only what both let through: nothing.
    MainScreen screen;
    auto& context = screen.session.getContext();
    auto& work = phazite::getAudioWork (context);
    REQUIRE (screen.registry.invoke ("track.add"));
    const auto track = phazite::getAllPlaylistTracks (context).back();
    const auto clips =
        phazite::importFiles (context, { phazite::test::writeSound (screen.temp.folder.getChildFile ("Tone.wav"), 2.0).getFullPathName() },
                              track, phazite::test::at (0.0));
    REQUIRE (clips.size() == 1);
    dispatchPendingMessages();
    auto& song = *phazite::findSong (context);
    auto* peer = screen.window->getPeer();
    REQUIRE (peer != nullptr);
    const juce::KeyPress space (juce::KeyPress::spaceKey);

    REQUIRE (screen.registry.invoke ("options.settings"));
    auto* card = screen.window->getShell().getModal();
    REQUIRE (card != nullptr);

    // The keys on a control of the card that isn't a text field (a group in the table of contents), which the hold takes them
    // from as it begins (a text field would keep them, and its keys pass nothing but Escape).
    auto* panel = dynamic_cast<phazite::ui::SettingsPanel*> (&card->getContent());
    REQUIRE (panel != nullptr);
    auto* group = panel->getContents().getChildComponent (0);
    REQUIRE (group != nullptr);
    group->grabKeyboardFocus();
    REQUIRE (group->hasKeyboardFocus (false));

    // Held, before its progress window shows, and once it shows.
    work.setShowAfter (0);
    ReadGate gate (work);
    const auto stepBefore = phazite::describeUndo (&song);
    phazite::normalizeClip (context, clips[0]);
    REQUIRE (phazite::InputHold::isHold (juce::Component::getCurrentlyModalComponent()));
    peer->handleKeyPress (space);
    peer->handleKeyUpOrDown (false);
    CHECK_FALSE (phazite::isSongPlaying (song));

    juce::DialogWindow* progress = nullptr;
    REQUIRE (phazite::test::dispatchMessagesUntil (
        [&screen, &progress]
        {
            for (auto* dialog : screen.getOpenDialogs())
                if (dynamic_cast<phazite::ui::ProgressPanel*> (dialog->getContentComponent()) != nullptr)
                    progress = dialog;

            return progress != nullptr;
        }));
    giveKeyboardLate (progress);
    progress->getPeer()->handleKeyPress (space);
    progress->getPeer()->handleKeyUpOrDown (false);
    CHECK_FALSE (phazite::isSongPlaying (song));

    // Escape is the work's Cancel all the same: nothing changed, and the settings still show.
    progress->getPeer()->handleKeyPress (juce::KeyPress (juce::KeyPress::escapeKey));
    gate.letGo = true;
    phazite::test::waitForAudioWork (context);
    dispatchPendingMessages();
    CHECK (phazite::describeUndo (&song) == stepBefore);
    CHECK (screen.window->getShell().getModal() != nullptr);
    CHECK_FALSE (phazite::isSongPlaying (song));
    work.setShowAfter (phazite::AudioWork::showAfterMilliseconds);
}

TEST_CASE ("While work holds the window, the settings' key opens no card, nor does anything a click would reach; once it lets go, "
           "the key opens it")
{
    // The hold is modal: no menu, button or command palette takes a click meanwhile, and its keys run only what changes
    // nothing (ui/input/InputGate.h), which opening the settings isn't.
    MainScreen screen;
    auto& context = screen.session.getContext();
    REQUIRE (screen.registry.invoke ("track.add"));
    const auto track = phazite::getAllPlaylistTracks (context).back();
    const auto clips =
        phazite::importFiles (context, { phazite::test::writeSound (screen.temp.folder.getChildFile ("Tone.wav"), 2.0).getFullPathName() },
                              track, phazite::test::at (0.0));
    REQUIRE (clips.size() == 1);
    dispatchPendingMessages();
    auto* peer = screen.window->getPeer();
    REQUIRE (peer != nullptr);
    const auto keys = screen.commands.getKeyPresses ("options.settings");
    REQUIRE_FALSE (keys.isEmpty());

    ReadGate gate (phazite::getAudioWork (context));
    phazite::normalizeClip (context, clips[0]);
    REQUIRE (phazite::InputHold::isHold (juce::Component::getCurrentlyModalComponent()));
    peer->handleKeyPress (keys[0]);
    peer->handleKeyUpOrDown (false);
    dispatchPendingMessages();
    CHECK (screen.window->getShell().getModal() == nullptr);

    gate.letGo = true;
    phazite::test::waitForAudioWork (context);
    dispatchPendingMessages();
    REQUIRE (juce::Component::getCurrentlyModalComponent() == nullptr);
    peer->handleKeyPress (keys[0]);
    peer->handleKeyUpOrDown (false);
    dispatchPendingMessages();
    CHECK (screen.window->getShell().getModal() != nullptr);
}

TEST_CASE ("The settings opened by their key over the card that offers a preset's pack drop nothing: the pack's card shows "
           "again once they close, and once the pack is in the presets asked for are put, in the order asked")
{
    MainScreen screen;
    auto& context = screen.session.getContext();
    auto& shell = screen.window->getShell();
    REQUIRE (screen.registry.invoke ("track.add"));
    const auto first = phazite::getAllPlaylistTracks (context).back();
    REQUIRE (screen.registry.invoke ("track.add"));
    const auto second = phazite::getAllPlaylistTracks (context).back();
    auto& song = *phazite::findSong (context);
    const auto pianoOn = [&song] (phazite::TrackID track)
    {
        const auto instrument = phazite::getInstrument (song, track);
        return instrument.isValid()
               && phazite::makeDeviceHandle (song, instrument).getInstrumentPath() == phazite::test::pianoInstrumentPath;
    };

    // Asked for on two tracks: one card, no download started (nothing here reaches the web).
    const auto preset = phazite::test::getFactoryPresetsFolder().getChildFile ("Sampler/Keys/Grand Piano.phazitepreset");
    REQUIRE (phazite::ui::placePreset (context, preset, first) == phazite::ui::PresetPick::offered);
    REQUIRE (phazite::ui::placePreset (context, preset, second) == phazite::ui::PresetPick::offered);
    REQUIRE (shell.getPackCard() != nullptr);

    // Ctrl+, (the settings' key): the settings in the card's place.
    auto* peer = screen.window->getPeer();
    REQUIRE (peer != nullptr);
    const auto keys = screen.commands.getKeyPresses ("options.settings");
    REQUIRE_FALSE (keys.isEmpty());
    peer->handleKeyPress (keys[0]);
    peer->handleKeyUpOrDown (false);
    dispatchPendingMessages();
    REQUIRE (shell.getModal() != nullptr);
    CHECK (dynamic_cast<phazite::ui::SettingsPanel*> (&shell.getModal()->getContent()) != nullptr);
    CHECK (shell.getPackCard() == nullptr);

    // Closed with their Close button: the pack's card again.
    auto& close = shell.getModal()->getCloseButton();
    phazite::test::Mouse (close).click (close.getLocalBounds().getCentre());
    dispatchPendingMessages();
    auto* card = shell.getPackCard();
    REQUIRE (card != nullptr);

    // The pack in (as its download leaves it), the card told: both put, each once, in the order asked.
    phazite::test::writePianoPack (card->getPack().getFolder());
    card->onInstalled();
    REQUIRE (phazite::test::dispatchMessagesUntil ([&] { return shell.getPackCard() == nullptr && pianoOn (first) && pianoOn (second); }));
    CHECK (phazite::getProjectInstruments (context).size() == 1);
    CHECK (phazite::getProjectInstruments (context)[0].uses == 2);
    phazite::undo (song);
    CHECK_FALSE (pianoOn (second));
    CHECK (pianoOn (first));
}

namespace
{
// A song with two branches, for a read of the versions to hold the window: main, and idea-2, the song on it.
juce::String makeBranches (phazite::ProjectContext& context)
{
    REQUIRE (phazite::test::waitForVersionHistory (context));
    REQUIRE (phazite::getLastVersion (context).has_value());
    const auto main = phazite::getCurrentBranch (context)->id;
    REQUIRE (phazite::newBranch (context, {}, [] (std::function<void (bool)> then) { then (true); }));
    return main;
}

const auto noSave = [] (std::function<void (bool)> then) { then (true); };

// The versions' reads held where they start while it lives, or until they are let go.
struct HeldReads
{
    HeldReads() { phazite::VersionHistory::holdReadsForTests = true; }
    ~HeldReads() { letGo(); }

    void letGo() { phazite::VersionHistory::holdReadsForTests = false; }
};
} // namespace

TEST_CASE ("A read of the versions holds the window with the one hold: Space plays and stops, and Escape before its window cancels it")
{
    // The last step of known bug 126: the versions' reads hold the window with the head's InputHold, as audio work does.
    MainScreen screen;
    auto& context = screen.session.getContext();
    const auto main = makeBranches (context);
    const auto idea = phazite::getCurrentBranch (context)->id;
    auto& song = *phazite::findSong (context);
    auto* peer = screen.window->getPeer();
    REQUIRE (peer != nullptr);
    const juce::KeyPress space (juce::KeyPress::spaceKey);
    HeldReads reads;

    REQUIRE (phazite::switchBranch (context, main, noSave));
    REQUIRE (phazite::InputHold::isHold (juce::Component::getCurrentlyModalComponent()));
    CHECK (screen.session.isHoldingInput (juce::Component::getCurrentlyModalComponent()));

    // Space plays, let go and pressed again it stops.
    peer->handleKeyPress (space);
    CHECK (phazite::isSongPlaying (song));
    peer->handleKeyUpOrDown (false);
    peer->handleKeyPress (space);
    CHECK_FALSE (phazite::isSongPlaying (song));

    // Escape, before a progress window shows: the read's Cancel, the song and the branch as they were.
    peer->handleKeyPress (juce::KeyPress (juce::KeyPress::escapeKey));
    CHECK (juce::Component::getCurrentlyModalComponent() == nullptr);
    reads.letGo();
    REQUIRE (phazite::test::waitForVersionHistory (context));
    CHECK (phazite::getCurrentBranch (context)->id == idea);
}

TEST_CASE ("A read of the versions and audio work, one after the other: each window waits its turn, and a quit stops both")
{
    // The last step of known bug 126: their progress windows go through the main window's progress queue, so that they never
    // stack; one call stops every kind of work that holds the window (ProjectSession::cancelWork()).
    MainScreen screen;
    auto& context = screen.session.getContext();
    const auto main = makeBranches (context);
    const auto idea = phazite::getCurrentBranch (context)->id;
    auto& work = phazite::getAudioWork (context);
    work.setShowAfter (0);
    screen.session.setWorkShownAfter (0);
    REQUIRE (screen.registry.invoke ("track.add"));
    const auto track = phazite::getAllPlaylistTracks (context).back();
    const auto sound = phazite::test::writeSound (screen.temp.folder.getChildFile ("Take.wav"), 2.0);
    ReadGate gate (work);
    HeldReads reads;
    const auto readsWindow = "Reading branch 'main'";

    SUBCASE ("The import's window first: the read's waits for it")
    {
        REQUIRE (phazite::importFilesInBackground (context, { sound.getFullPathName() }, track, phazite::test::at (0.0)));
        REQUIRE (phazite::test::dispatchMessagesUntil ([&screen] { return isShowing (screen, "Importing Take.wav"); }));
        REQUIRE (phazite::switchBranch (context, main, noSave));
        dispatchPendingMessages();
        CHECK (isShowing (screen, "Importing Take.wav"));
        CHECK_FALSE (isShowing (screen, readsWindow));
    }

    SUBCASE ("The read's window first: the import's waits for it")
    {
        REQUIRE (phazite::switchBranch (context, main, noSave));
        REQUIRE (phazite::test::dispatchMessagesUntil ([&screen, readsWindow] { return isShowing (screen, readsWindow); }));
        REQUIRE (phazite::importFilesInBackground (context, { sound.getFullPathName() }, track, phazite::test::at (0.0)));
        dispatchPendingMessages();
        CHECK (isShowing (screen, readsWindow));
        CHECK_FALSE (isShowing (screen, "Importing Take.wav"));
    }

    // A quit, the other waiting its turn: both stopped by the one call, nothing changed, the window free.
    screen.session.cancelWork();
    dispatchPendingMessages();
    CHECK_FALSE (isShowing (screen, readsWindow));
    CHECK_FALSE (isShowing (screen, "Importing Take.wav"));
    CHECK (juce::Component::getCurrentlyModalComponent() == nullptr);
    reads.letGo();
    gate.letGo = true;
    phazite::test::waitForAudioWork (context);
    REQUIRE (phazite::test::waitForVersionHistory (context));
    CHECK (phazite::getCurrentBranch (context)->id == idea);
    CHECK (phazite::getClips (context, track).empty());
    work.setShowAfter (phazite::AudioWork::showAfterMilliseconds);
}

TEST_CASE ("A quit while Clean Up deletes files stops the deletion, and goes on once the file it is at has gone")
{
    // Known bug 317: the deletion holds the window until its thread has stopped, and its progress window was taken for a
    // dialog to answer first, so that the quit came to nothing; and so would be Clean Up's own window under it.
    MainScreen screen;
    auto& context = screen.session.getContext();
    screen.session.setWorkShownAfter (0);
    screen.dialogsHoldUpQuit = true;
    screen.addNotes();
    REQUIRE (screen.registry.invoke ("project.save")); // Clean Up Unused Audio is for a project with a folder of its own
    REQUIRE (phazite::test::dispatchMessagesUntil ([&screen] { return ! screen.session.isUntitled(); }));
    REQUIRE (phazite::test::waitForVersionHistory (context));
    const auto audio = screen.session.getProject()->getAudioFolder();
    phazite::test::writeSound (audio.getChildFile ("Take 1.wav"), 0.2);
    phazite::test::writeSound (audio.getChildFile ("Take 2.wav"), 0.2);

    REQUIRE (screen.registry.invoke ("project.cleanUpAudio"));
    dispatchPendingMessages();
    const juce::Component::SafePointer<juce::DialogWindow> cleanUp (screen.getOpenDialogs().getLast());
    REQUIRE (cleanUp != nullptr);
    auto* panel = dynamic_cast<phazite::ui::CleanUpPanel*> (cleanUp->getContentComponent());
    REQUIRE (panel != nullptr);
    REQUIRE (phazite::test::dispatchMessagesUntil ([panel] { return ! panel->isLooking() && panel->getDeleteButton().isEnabled(); }));

    // The first file's deletion held, as a recycle bin's move that takes long; the file deleted here, so that the test puts
    // nothing into this computer's recycle bin.
    const auto going = std::make_shared<juce::WaitableEvent> (true);
    const auto reached = std::make_shared<std::atomic<int>> (0);
    phazite::UnusedAudioFinder::beforeDeletingForTests = [going, reached] (const juce::File& file)
    {
        ++*reached;
        going->wait();
        file.deleteFile();
    };
    const juce::ScopeGuard letGo { [going]
                                   {
                                       going->signal();
                                       phazite::UnusedAudioFinder::beforeDeletingForTests = nullptr;
                                   } };

    panel->getDeleteButton().triggerClick();
    const auto* title = "Deleting unused audio";
    REQUIRE (
        phazite::test::dispatchMessagesUntil ([&screen, reached, title] { return reached->load() == 1 && isShowing (screen, title); }));

    // Asked twice, as a user would who sees nothing happen: one close, once the deletion has let go of the window.
    screen.quit();
    screen.quit();
    dispatchPendingMessages();
    CHECK_FALSE (screen.quitting);
    CHECK (context.isHoldingForWork());

    going->signal();
    REQUIRE (phazite::test::dispatchMessagesUntil ([&screen] { return screen.quitting; }));
    CHECK (cleanUp == nullptr);
    CHECK_FALSE (context.isHoldingForWork());
    CHECK_FALSE (isShowing (screen, title));
    CHECK (reached->load() == 1);
}

TEST_CASE ("A quit while a clip is listened to stops it at once, and its progress window with it")
{
    MainScreen screen;
    auto& context = screen.session.getContext();
    screen.session.setWorkShownAfter (0);
    REQUIRE (screen.registry.invoke ("track.add"));
    const auto sound = phazite::test::writeSound (screen.temp.folder.getChildFile ("Tone.wav"), 1.0);
    const auto clips = phazite::importFiles (context, { sound.getFullPathName() }, phazite::getAllPlaylistTracks (context).back(), {});
    REQUIRE (clips.size() == 1);
    context.getSongSelection().selectOnly (clips.front());

    // A file as large as the model is all that is asked of it before it runs; it waits behind other work, so that it never does.
    auto& runner = screen.services.modelRunner;
    const auto model = screen.services.models.find (phazite::basicPitchModel)->getFile();
    REQUIRE (model.file.getParentDirectory().createDirectory().wasOk());
    REQUIRE (model.file.replaceWithData (juce::MemoryBlock ((size_t) model.size, true).getData(), (size_t) model.size));
    const auto letGo = std::make_shared<juce::WaitableEvent>();
    const auto words = screen.temp.folder.getChildFile ("Words.txt");
    REQUIRE (words.replaceWithText ("any"));
    const auto before = runner.start (
        { .file = words, .size = words.getSize(), .sha256 = juce::SHA256 (words).toHexString() },
        [letGo] (phazite::ModelRunner::Context&)
        {
            letGo->wait();
            return juce::Result::ok();
        },
        [] (phazite::ModelRunner::End, const juce::String&) {});

    const juce::ScopeGuard letGoAtTheEnd { [letGo] { letGo->signal(); } }; // or the runner would wait for it without end

    const auto* title = "Listening to Tone";
    REQUIRE (screen.registry.invoke ("clip.detectChords"));
    REQUIRE (phazite::test::dispatchMessagesUntil ([&screen, title] { return isShowing (screen, title); }));
    CHECK (context.isHoldingForWork());

    // As the quit looks for a dialog that waits for the user, right after it stopped the work (Main.cpp).
    screen.session.cancelWork();
    CHECK_FALSE (context.isHoldingForWork());
    CHECK (juce::Component::getCurrentlyModalComponent() == nullptr);
    dispatchPendingMessages();
    CHECK_FALSE (isShowing (screen, title));
}

TEST_CASE ("The main window closed while a wait holds it cancels the wait first, and nothing reaches the window after")
{
    // The review of known bug 166: a quit that skips systemRequestedQuit() destroyed the main window while a wait's hold lived
    // on (a value typed into a plug-in's control keeps it in its instance's ask, which goes with the session, after the
    // window): its progress window, still to show, was then shown on, or ended on, the window that had gone.
    MainScreen screen;
    auto& context = screen.session.getContext();
    screen.session.setWorkShownAfter (0); // its window at the next turn of the message loop
    auto cancelled = false;
    auto hold = context.holdForWork ("Waiting for the test", [&cancelled] (const juce::String&) { cancelled = true; });

    // Closed before its window shows: the wait told first, and its window never shown on the one that went; the hold goes
    // after the window, as the session's own does.
    screen.window = nullptr;
    CHECK (cancelled);
    dispatchPendingMessages();
    hold = nullptr;
    dispatchPendingMessages();
    CHECK_FALSE (context.isHoldingForWork());
}

TEST_CASE ("The Settings open in a card over the window at the group their command names, go to another group by its command while "
           "they show, take the keys of the few commands that run over them, and their rows switch what the window's menus switch")
{
    MainScreen screen;
    auto& shell = screen.window->getShell();
    const auto ticked = [&screen] (const char* id) { return screen.registry.find (id)->isTicked(); };
    REQUIRE (screen.registry.invoke ("options.midiSettings"));
    dispatchPendingMessages();
    CHECK (screen.getOpenDialogs().isEmpty()); // no window of their own
    REQUIRE (shell.getModal() != nullptr);
    auto* panel = dynamic_cast<phazite::ui::SettingsPanel*> (&shell.getModal()->getContent());
    REQUIRE (panel != nullptr);
    CHECK (shell.getModal()->getCardTitle() == "Settings");
    CHECK (panel->getMarkedGroup() == phazite::ui::SettingsPanel::midi);
    CHECK (panel->getSearchField().hasKeyboardFocus (false));

    // Each group's command while they show: the same card, at the group.
    auto* card = shell.getModal();
    REQUIRE (screen.registry.invoke ("options.keyboardShortcuts"));
    dispatchPendingMessages();
    CHECK (panel->showsShortcuts());
    REQUIRE (screen.registry.invoke ("options.audioSettings"));
    dispatchPendingMessages();
    CHECK_FALSE (panel->showsShortcuts());
    CHECK (panel->getMarkedGroup() == phazite::ui::SettingsPanel::audio);
    REQUIRE (screen.registry.invoke ("options.assistantSettings"));
    dispatchPendingMessages();
    CHECK (panel->findRow ("Provider") != nullptr);
    CHECK (panel->getShownRows().contains (panel->findRow ("Provider")));
    REQUIRE (screen.registry.invoke ("options.audioSettings"));
    dispatchPendingMessages();
    REQUIRE (screen.registry.invoke ("options.settings"));
    dispatchPendingMessages();
    CHECK (shell.getModal() == card);
    CHECK (panel->getMarkedGroup() == phazite::ui::SettingsPanel::audio);

    // Painted in each theme, inside the window.
    for (const auto& [theme, name] : themeCommands)
    {
        REQUIRE (screen.registry.invoke (theme));
        dispatchPendingMessages();
        CHECK (screen.lookAndFeel.getTheme() == name);
        phazite::test::checkPaints (*card, juce::String ("the settings in ") + theme);
    }

    // The window's keys: Larger Interface (Ctrl+=) runs over them; Space doesn't play.
    auto* peer = screen.window->getPeer();
    REQUIRE (peer != nullptr);
    peer->handleKeyPress (juce::KeyPress ('=', juce::ModifierKeys::commandModifier, 0));
    dispatchPendingMessages();
    CHECK (juce::Desktop::getInstance().getGlobalScaleFactor() == doctest::Approx (1.1f));
    peer->handleKeyUpOrDown (false);
    REQUIRE (screen.registry.invoke ("view.interfaceNormal"));
    peer->handleKeyPress (juce::KeyPress (juce::KeyPress::spaceKey));
    dispatchPendingMessages();
    CHECK_FALSE (phazite::isPlaying (screen.session.getContext()));
    peer->handleKeyUpOrDown (false);
    REQUIRE (shell.getModal() == card);

    // The main window's own preferences have rows here.
    for (const auto* title :
         { "Look", "Mode", "Interface Size", "Hover Help", "Startup Sound", "Check for Updates When Phazite Opens", "Render Ahead" })
    {
        INFO (title);
        CHECK (panel->findRow (title) != nullptr);
    }

    // Each switch's row is its command's: its name and description, as the command palette shows them, by which the search
    // finds it.
    for (const auto* id : { "transport.overdub", "transport.quantizeRecordings", "transport.countIn", "view.hoverHelp", "help.guide",
                            "view.scrollContinuously", "view.listenerNotes", "project.autoSave", "version.bounceEach",
#if JUCE_LINUX || JUCE_BSD
                            "options.systemTitleBars",
#endif
                            "version.showAutomatic", "options.startupSound", "options.updateCheck", "options.renderAhead" })
    {
        INFO (id);
        const auto* command = screen.registry.find (id);
        REQUIRE (command != nullptr);
        auto* row = panel->findRow (command->name);
        REQUIRE (row != nullptr);
        CHECK (row->isSwitch());
        CHECK (row->getDescriptionText() == command->description);

        for (const auto& words : { command->name, command->description })
        {
            panel->search (words);
            CHECK (panel->getShownRows().contains (row));
        }
    }

    panel->search ({});

    // The computer keyboard's switch runs its command, and shows what the command ticks, with words of its own: the keys of
    // the layout in use.
    auto& keys = *panel->findRow ("Computer Keyboard");
    auto* keysSwitch = dynamic_cast<juce::Button*> (keys.getControl());
    REQUIRE (keysSwitch != nullptr);
    CHECK (keys.getDescriptionText().startsWith ("Plays the selected track's instrument from the typing keyboard: "));
    const auto keyboardOn = ticked ("input.computerKeyboard");
    CHECK (keysSwitch->getToggleState() == keyboardOn);
    keysSwitch->setToggleState (! keyboardOn, juce::sendNotificationSync);
    dispatchPendingMessages();
    CHECK (ticked ("input.computerKeyboard") == ! keyboardOn);
    CHECK (keys.isModified() == (! keyboardOn != phazite::Settings::computerKeyboard.defaultValue));
    REQUIRE (screen.registry.invoke ("input.computerKeyboard"));
    dispatchPendingMessages();
    CHECK (keysSwitch->getToggleState() == keyboardOn);
    keysSwitch->setToggleState (! keyboardOn, juce::sendNotificationSync);
    CHECK (phazite::test::runMenuItem (keys.getMenu(), { "Reset Setting" }));
    dispatchPendingMessages();
    CHECK (ticked ("input.computerKeyboard") == phazite::Settings::computerKeyboard.defaultValue);
    CHECK (keysSwitch->getToggleState() == phazite::Settings::computerKeyboard.defaultValue);

    // The layout in use, which tells no one as it is switched, is read from the system a few times a second while the
    // settings show, not at every tick.
    auto& ticker = *juce::SharedResourcePointer<phazite::ui::DisplayTicker>();
    const auto layoutsBefore = panel->getLooks().layouts;

    for (int i = 0; i < phazite::ui::DisplayTicker::ticksPerSecond; ++i)
        ticker.tickOnce(); // the timer's ticks, which serve each display at its rate

    const auto layoutLooks = panel->getLooks().layouts - layoutsBefore;
    CHECK (layoutLooks >= 1);
    CHECK (layoutLooks <= 5);

    // The theme: picked here, the command runs; run from its menu, the row shows it.
    auto* theme = dynamic_cast<juce::ComboBox*> (panel->findRow ("Mode")->getControl());
    REQUIRE (theme != nullptr);
    CHECK (theme->getText() == "Dark");
    theme->setText ("Light", juce::sendNotificationSync);
    dispatchPendingMessages();
    CHECK (screen.lookAndFeel.getTheme() == phazite::ui::ThemeName::porcelainLight);
    CHECK (ticked ("options.theme.light"));
    CHECK (panel->findRow ("Mode")->isModified());
    REQUIRE (screen.registry.invoke ("options.theme.dark"));
    dispatchPendingMessages();
    CHECK (theme->getText() == "Dark");
    CHECK_FALSE (panel->findRow ("Mode")->isModified());

    // The look: picked here, its command runs. In high contrast the row is greyed and says why, and shows the look kept, as
    // the Manage menu ticks it: a greyed control keeps its value, which comes back with another mode.
    auto& lookRow = *panel->findRow ("Look");
    auto* look = dynamic_cast<juce::ComboBox*> (lookRow.getControl());
    REQUIRE (look != nullptr);
    CHECK (look->getText() == "Porcelain");
    const auto lookDescription = lookRow.getDescriptionText();
    look->setText ("Slate", juce::sendNotificationSync);
    dispatchPendingMessages();
    CHECK (screen.lookAndFeel.getTheme() == phazite::ui::ThemeName::slateDark);
    CHECK (ticked ("options.look.slate"));
    CHECK (lookRow.isModified());
    REQUIRE (screen.registry.invoke ("options.theme.highcontrast"));
    dispatchPendingMessages();
    CHECK_FALSE (lookRow.isEnabled());
    CHECK_FALSE (look->isEnabled());
    CHECK (look->getText() == "Slate");
    CHECK (ticked ("options.look.slate"));
    CHECK (lookRow.getDescriptionText() != lookDescription);
    CHECK (lookRow.getDescriptionText().startsWith ("High contrast always draws the Classic way"));
    REQUIRE (screen.registry.invoke ("options.theme.dark"));
    REQUIRE (screen.registry.invoke ("options.look.porcelain"));
    dispatchPendingMessages();
    CHECK (lookRow.isEnabled());
    CHECK (look->getText() == "Porcelain");
    CHECK (lookRow.getDescriptionText() == lookDescription);
    CHECK_FALSE (lookRow.isModified());

    // Hover Help, switched off in the Help menu: off here, modified, and Reset Setting turns it on again.
    auto& hover = *panel->findRow ("Hover Help");
    auto* hoverSwitch = dynamic_cast<juce::Button*> (hover.getControl());
    REQUIRE (hoverSwitch != nullptr);
    CHECK (hoverSwitch->getToggleState());
    REQUIRE (screen.registry.invoke ("view.hoverHelp"));
    dispatchPendingMessages();
    CHECK_FALSE (hoverSwitch->getToggleState());
    CHECK (hover.isModified());
    CHECK (phazite::test::runMenuItem (hover.getMenu(), { "Reset Setting" }));
    CHECK (ticked ("view.hoverHelp"));
    CHECK (hoverSwitch->getToggleState());

    // The interface's size, picked here and set back from the View menu.
    auto* size = dynamic_cast<juce::ComboBox*> (panel->findRow ("Interface Size")->getControl());
    REQUIRE (size != nullptr);
    size->setText ("125%", juce::sendNotificationSync);
    dispatchPendingMessages();
    CHECK (juce::Desktop::getInstance().getGlobalScaleFactor() == doctest::Approx (1.25f));
    REQUIRE (screen.registry.invoke ("view.interfaceNormal"));
    dispatchPendingMessages();
    CHECK (juce::Desktop::getInstance().getGlobalScaleFactor() == doctest::Approx (1.0f));
    CHECK (size->getText() == "100%");

#if ! JUCE_MAC
    // Alt+F4 quits as closing the window does: with unsaved changes, the question first, over the card (Cancel keeps both).
    screen.addNotes();
    const auto asked = screen.askedToSave;
    size->grabKeyboardFocus();
    CHECK (peer->handleKeyPress (juce::KeyPress (juce::KeyPress::F4Key, juce::ModifierKeys::altModifier, 0)));
    dispatchPendingMessages();
    CHECK (screen.askedToSave == asked + 1);
    CHECK_FALSE (screen.quitting);
    REQUIRE (shell.getModal() == card);
    peer->handleKeyUpOrDown (false);
#endif

    // Escape from the list closes them; their command opens them again, new.
    size->grabKeyboardFocus();
    peer->handleKeyPress (juce::KeyPress (juce::KeyPress::escapeKey));
    dispatchPendingMessages();
    CHECK (shell.getModal() == nullptr);
    REQUIRE (screen.registry.invoke ("options.settings"));
    dispatchPendingMessages();
    REQUIRE (shell.getModal() != nullptr);
    CHECK (dynamic_cast<phazite::ui::SettingsPanel*> (&shell.getModal()->getContent()) != nullptr);
    shell.closeModal();
}

TEST_CASE ("Render Ahead, the Audio settings' switch, is on at first and sets the engine as the app's services follow it, off once "
           "they go")
{
    auto& engine = phazite::test::getEngineContext();
    {
        MainScreen screen;
        screen.services.followRenderAhead(); // as the app's do once they open the audio device
        CHECK (engine.isRenderingAhead());
        REQUIRE (screen.registry.invoke ("options.audioSettings"));
        dispatchPendingMessages();
        REQUIRE (screen.window->getShell().getModal() != nullptr);
        auto* panel = dynamic_cast<phazite::ui::SettingsPanel*> (&screen.window->getShell().getModal()->getContent());
        REQUIRE (panel != nullptr);
        auto* row = panel->findRow ("Render Ahead");
        REQUIRE (row != nullptr);
        CHECK (row->group == phazite::ui::SettingsPanel::audio);
        CHECK (row->getDescriptionText().contains ("turn it off on stage"));
        auto* button = dynamic_cast<juce::Button*> (row->getControl());
        REQUIRE (button != nullptr);
        CHECK (button->getToggleState());
        CHECK_FALSE (row->isModified());

        // Switched off by its tick box: the setting, and the engine with it; Reset Setting puts both back.
        button->setToggleState (false, juce::sendNotificationSync);
        dispatchPendingMessages();
        CHECK_FALSE (screen.services.settings.get (phazite::Settings::renderAhead));
        CHECK_FALSE (screen.registry.find ("options.renderAhead")->isTicked());
        CHECK_FALSE (engine.isRenderingAhead());
        CHECK (row->isModified());
        CHECK (phazite::test::runMenuItem (row->getMenu(), { "Reset Setting" }));
        dispatchPendingMessages();
        CHECK (screen.services.settings.get (phazite::Settings::renderAhead));
        CHECK (engine.isRenderingAhead());
        CHECK (button->getToggleState());
    }

    CHECK_FALSE (engine.isRenderingAhead()); // the services gone, as the tests' engine is every test's
}

TEST_CASE ("A value typed into a plug-in's control holds the main window, from a control in it or in a panel in a window of its own")
{
    // What the controls ask of the window they are in (ui/components/WindowServices.h): the main window's one hold for work,
    // which a control in a panel moved to a window of its own finds too. A control in no such window holds nothing.
    MainScreen screen;
    auto& context = screen.session.getContext();
    auto& shell = screen.window->getShell();
    using Panel = phazite::ui::Panel;

    const auto holds = [&context] (const juce::Component& control)
    {
        const auto& holdFor = phazite::ui::findWindowServices (control).holdForTypedValue;

        if (holdFor == nullptr)
            return false;

        const auto hold = holdFor ("Waiting for the plug-in to read the value. Press Esc to stop waiting.", {});
        const auto held = context.isHoldingForWork();
        return held;
    };

    CHECK (holds (shell.getPanel (Panel::inspector)));
    CHECK_FALSE (context.isHoldingForWork()); // let go of with its token

    shell.setDetached (Panel::inspector, true);
    REQUIRE (shell.isDetached (Panel::inspector));
    CHECK (holds (shell.getPanel (Panel::inspector)));
    CHECK_FALSE (context.isHoldingForWork());
    shell.setDetached (Panel::inspector, false);

    juce::Component alone;
    CHECK_FALSE (holds (alone));
}

TEST_CASE ("A scan for plug-ins looks in the catalogue's plug-ins' folder too, put back if the user took it away")
{
    phazite::test::TemporaryFolder temp;
    juce::PropertiesFile settingsFile (temp.folder.getChildFile ("Phazite.settings"), {});
    juce::AudioPluginFormat* vst3 = nullptr;

    for (auto* format : phazite::getPluginHost (phazite::test::getEngineContext()).getFormats().getFormats())
        if (format->getName() == "VST3")
            vst3 = format;

    REQUIRE (vst3 != nullptr);
    const auto folder = temp.folder.getChildFile ("Plug-ins");
    const auto countOf = [&] (const juce::File& wanted)
    {
        const auto path = juce::PluginListComponent::getLastSearchPath (settingsFile, *vst3);
        auto count = 0;

        for (int i = 0; i < path.getNumPaths(); ++i)
            count += path.getRawString (i) == wanted.getFullPathName() ? 1 : 0;

        return count;
    };

    // As the list first scans: the format's own folders, and this one.
    phazite::keepScanFolder (settingsFile, *vst3, folder);
    CHECK (countOf (folder) == 1);
    CHECK (juce::PluginListComponent::getLastSearchPath (settingsFile, *vst3).getNumPaths()
           == vst3->getDefaultLocationsToSearch().getNumPaths() + 1);

    // The user took it away and added another: it is back, once, and theirs stays.
    const auto theirs = temp.folder.getChildFile ("Theirs");
    juce::PluginListComponent::setLastSearchPath (settingsFile, *vst3, juce::FileSearchPath (theirs.getFullPathName()));
    phazite::keepScanFolder (settingsFile, *vst3, folder);
    phazite::keepScanFolder (settingsFile, *vst3, folder);
    CHECK (countOf (folder) == 1);
    CHECK (countOf (theirs) == 1);
}

TEST_CASE ("Every command a lesson's step runs is one the app registers, so that no step shows a command's ID")
{
    // A step's "{run:<id>}" becomes how to run that command; one the app doesn't have shows the mark itself.
    MainScreen screen;
    auto marks = 0;

    for (const auto& lesson : phazite::ui::Lessons::getAll())
    {
        for (const auto& step : lesson.steps)
        {
            const juce::String said (step.text);

            for (auto from = said.indexOf ("{run:"); from >= 0; from = said.indexOf (from + 1, "{run:"))
            {
                const auto id = said.substring (from + 5, said.indexOf (from, "}"));
                INFO (juce::String (lesson.id).toStdString() << ": " << id.toStdString());
                CHECK (screen.registry.find (id) != nullptr);
                ++marks;
            }
        }
    }

    CHECK (marks > 0);
}
