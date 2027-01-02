// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "AppServices.h"
#include "PluginWindow.h"
#include "ProjectSession.h"
#include "services/AudioToMidi.h"
#include "services/SharedVersions.h"
#include "song/base/Progress.h"
#include "ui/components/LinuxWindow.h"
#include "ui/components/WindowServices.h"
#include "ui/input/ComputerKeyboard.h"
#include "ui/input/PluginKeys.h"
#include "ui/input/WindowKeys.h"
#include "ui/playlist/ClipWaveform.h"
#include "ui/shell/AppShell.h"
#include "ui/shell/SettingsPanel.h"
#include "ui/shell/UsageWatch.h"
#include "ui/shell/Welcome.h"
#include "ui/theme/LookAndFeel.h"
#include "ui/theme/Popups.h"

#include <deque>
#include <optional>

namespace phazite::ui
{
class GenreGuidePanel;
class SoundGeneratorPanel;
} // namespace phazite::ui

namespace phazite
{
class AiControl;
struct Progression;
struct SideWindowSurroundings;

template <typename Panel>
class SideWindow;

// Phazite's one window: the AppShell, whose title bar shows this window's menus. It also owns the dialogs, the devices'
// windows, and the computer keyboard, which plays notes while this window has the keyboard focus. Renders (a freeze, a
// bounce) and waits show in a progress window over it (ProgressHost).
// How the main window meets the system: by default as the app runs, on the screen and in JUCE's application. The tests
// (tests/MainWindowTests.cpp) build it with neither: they put it on the desktop themselves, as a window on no screen, open
// its dialogs the same way, and say what quitting does.
struct MainWindowSurroundings
{
    bool addToDesktop = true; // false: whoever made it adds it, once it is made
    std::function<juce::DialogWindow*(juce::DialogWindow::LaunchOptions&)> launchDialog {}; // null: ui::launchDialog()
    std::function<void()> quit {}; // null: the application's systemRequestedQuit(), which asks to save first (Main.cpp)
    std::function<juce::Array<juce::Rectangle<int>>()> screens {}; // the screens' areas for windows; null: the desktop's
    std::function<bool()> isInFront {}; // the user is at Phazite, for a question that comes by itself; null: the system says
    // What makes the peer of a window that stands beside it (SideWindow.h); null: the system's.
    std::function<juce::ComponentPeer*(juce::Component&, const juce::DesktopWindowOptions&)> createPeer {};
};

class MainWindow : public juce::DocumentWindow,
                   public ProgressHost,
                   private juce::MenuBarModel,
                   private juce::ChangeListener,
                   private juce::DarkModeSettingListener,
                   private juce::Timer,
                   public ui::WindowServicesOwner // what the controls in it ask of the window (ui/components/WindowServices.h)
{
public:
    // How the window meets the system (MainWindowSurroundings, above: outside the class, as a default argument can't be
    // made of a class's own struct with default member initializers while the class is still being defined).
    using Surroundings = MainWindowSurroundings;

    MainWindow (ui::CommandBridge&, ProjectSession&, ui::LookAndFeel&, AppServices&, Surroundings = {});
    ~MainWindow() override;

    // A render or a wait, in a progress window with Cancel, one at a time; and what came of it, an error if it failed.
    void runProgress (std::unique_ptr<ProgressItem>) override;
    void progressFinished (const ProgressItem*, const juce::String& title, const juce::Result&) override;
    void progressWrote (const juce::String& title, const juce::File&) override;
    bool isShowingProgress() const override { return progressWindow != nullptr || ! progressWaiting.empty(); }

    ui::AppShell& getShell() noexcept { return *shell; }

    // The window's commands ("options.", "input.", "help." and the shell's "view." commands), with Check for Updates... and
    // About Phazite.
    void addCommands();

    // The welcome window, the first time Phazite opens; and later, once, a notice for who wasn't asked in it whether Phazite may
    // send its usage numbers.
    void showWelcomeOnFirstRun();

    // Asks whether the report of the last run's crash is sent, if that crashed (services/CrashReports.h): once the project is
    // open, while the user is at Phazite, and over nothing else that asks, works or is typed into, so this window tries once a
    // second until it has asked.
    void askAboutCrash();

    // Closes that question without an answer, for a quit that is asked for meanwhile: it holds none back, and is asked again,
    // by the next run, or by this one if that goes on.
    void dropCrashQuestion();

    // Clean Up's window, if it is open, closed: by a quit that has stopped the deletion it asked for, which goes on with no
    // question of its own left to answer.
    void closeCleanUp();

    // Which part of Phazite a component is in, for those numbers (ui/shell/UsageWatch.h): of this window, of a device's, or
    // of a dialog; none for a menu or what is between the panels.
    std::optional<UsageNumbers::Part> findPart (const juce::Component&) const;

    // AI Control, which the app makes once the commands are added (Main.cpp), for the settings' rows that show how it stands;
    // none before then, and once it is gone.
    void setAiControl (AiControl* control) noexcept { aiControl = control; }

    void closeButtonPressed() override;
    void activeWindowStatusChanged() override;
    bool keyPressed (const juce::KeyPress&) override;

    // Phazite's own title bar, on Windows and Linux (ui/shell/TitleBar.h): the content fills the window, edges and all, the bar's
    // empty parts move it, and the system hears that it has the buttons the bar draws.
    WindowControlKind findControlAtPoint (juce::Point<float>) const override;
    int getDesktopWindowStyleFlags() const override;
    void maximiseButtonPressed() override;  // by the window manager on Linux
    void resized() override;                // the panels keep out of the band along a restored window's sides; and keepPlace()
    void moved() override;                  // keepPlace()
    void parentHierarchyChanged() override; // put on the desktop: maximized if it was closed so
    juce::BorderSize<int> getBorderThickness() const override { return {}; }

    // Its size restored from the first start's maximized window, centred on the main screen.
    static constexpr int defaultWidth = 1280, defaultHeight = 800;

private:
    const Surroundings surroundings;
    ui::CommandBridge& commands;
    ProjectSession& session;
    ui::LookAndFeel& lookAndFeel;
    AppServices& services;
    ui::InputGate inputGate; // what holds the input now, which every key path asks (ui/input/InputGate.h)
    ui::ComputerKeyboard computerKeyboard;
    ui::KeyDispatcher shortcutKeys;               // runs commands from keys, in this window and over plug-in windows
    std::unique_ptr<ui::WindowKeys> windowKeys;   // the window's shortcuts and the computer keyboard, in the order they get keys
    ui::PluginKeys pluginKeys;                    // play, stop and the computer keyboard over plug-in windows
    PluginWindowServices pluginWindowServices;    // what the devices' windows work with
    ui::WindowServices windowServices;            // what the controls in this window, and in its panels' own windows, ask of it
    std::unique_ptr<DeviceWindows> deviceWindows; // the open project's devices' windows, which use the keys above

    // The windows that stand beside this one (SideWindow.h), each once it was shown: it stays, hidden, as it was left, and it
    // uses the keys above too.
    std::unique_ptr<SideWindow<ui::GenreGuidePanel>> genreGuide;
    std::unique_ptr<SideWindow<ui::SoundGeneratorPanel>> soundGenerator;
    SideWindowSurroundings getSideWindowSurroundings();

    ui::ClipWaveforms clipWaveforms;   // the audio clips' waveforms in the shell's views, and their files' levels
    ui::AppShell* shell = nullptr;     // owned by the window as its content
    ui::LinuxWindow onLinux { *this }; // what Windows does by itself, with the title bar and the taskbar

    // Which version of the song each mix is that goes to a share link, for what its listeners write about it.
    SharedVersions sharedVersions { session.getContext(), services.songLinks };

    const ui::WindowServices& getWindowServices() const override { return windowServices; }

    // Hover help: tips inside this window, on frosted glass, and those of the other windows (ui::Tooltips); null when it is
    // turned off.
    std::unique_ptr<ui::Tooltips> tipsInside, tipsElsewhere;
    juce::Component::SafePointer<juce::DialogWindow> pluginListWindow, welcomeWindow, exportWindow, progressionsWindow, progressWindow,
        cleanUpWindow, aboutWindow, updatesWindow, sharedSongsWindow, sentUsageWindow, crashWindow, modelWindow, audioToMidiWindow;
    juce::Component::SafePointer<ui::SettingsPanel> settingsPanel; // in the shell's modal card while the settings show
    juce::Component::SafePointer<ui::WelcomePanel> welcomePanel;
    AiControl* aiControl = nullptr; // the app's (setAiControl())

    // What of Phazite is used, for its usage numbers, once the user agreed; none where there is no server to send them to.
    std::unique_ptr<ui::UsageWatch> usageWatch;
    void askForUsageNumbers();                                        // the notice
    void tellOfCrashReport (const SharingServer::Outcome& ofSending); // the same

    // Convert to MIDI and Detect Chords (services/AudioToMidi.h), which its progress window and its hold of the input tie to
    // this window: gone before either is let go of.
    std::unique_ptr<AudioToMidi> audioToMidi;

    // Renders and waits waiting for the one that shows to end (one at a time).
    std::deque<std::unique_ptr<ProgressItem>> progressWaiting;
    void showNextProgress();

    // A dialog, modal, over this window, in the app's look, with a title bar as this window's (ui/components/WindowFrame.h): its
    // content (which it owns from here on), its title, and where it differs from most dialogs, how it closes and resizes
    // (without a shape, as most: Escape closes it, and its size is its content's).
    struct DialogShape
    {
        bool escapeCloses = true; // false: only its own buttons close it
        bool resizable = false;
    };

    juce::DialogWindow* launch (juce::Component* content, const juce::String& title);
    juce::DialogWindow* launch (juce::Component* content, const juce::String& title, DialogShape);
    void requestQuit(); // as the close button and Quit do

    // Where the window opens: where the settings say it was closed, maximized if it was, if that is on a screen that still
    // exists (placeWindow()); otherwise its default size, centred on the main screen, fitted to it. And the place kept in the
    // settings as it moves or changes size, or is maximized (not while it is minimized or fills the screen).
    void restorePlace();
    void keepPlace();
    bool placeRestored = false;         // keepPlace() keeps nothing until then
    juce::Rectangle<int> restoredPlace; // where it was last while not maximized: where it goes back to
    bool maximizeWhenOnDesktop = false; // closed maximized: maximized once it is on the desktop
    void maximizeIfWaiting();
    juce::Array<juce::Rectangle<int>> getScreens() const;

    void showSettings (std::optional<ui::SettingsGroup> group); // the list scrolled to a group (ui::SettingsPanel::audio...), or as it was
    void showPluginList();                                      // the plug-ins scanning found, with a scan for VST3s
    void showWelcome (ui::WelcomePanel::Page);
    void showExport();       // for the open project's song
    void showSharedSongs();  // the songs shared by links, whatever project is open
    void showCleanUp();      // Clean Up Unused Audio..., for the open project
    void showProgressions(); // the chord progressions, for the open project's chord lane
    void showProgressions (const juce::String& genre, const Progression& selected); // at one of a genre's
    void showGenreGuide();     // how a genre's songs are usually built (ui/shell/GenreGuidePanel.h), beside the song
    void showSoundGenerator(); // drum sounds, a set at a time (ui/shell/SoundGeneratorPanel.h), beside the song
    void stopSoundGenerator(); // what it plays, and what it tries in the song, which goes back
    void showAbout();          // Phazite's version, license and notices (ui/shell/AboutPanel.h)
    void showSentUsage();      // the usage numbers sent last, word for word

    // The Updates window (ui/shell/UpdatePanel.h), which looks for a newer release unless one was found already; Install and
    // Restart in it saves the project if the user wants, starts the installer, and quits.
    void showUpdates();

    // A model's window (ui/shell/ModelPanel.h), by its ID in the app's ModelStore: from the settings' Models group, and from a
    // feature whose model isn't downloaded yet, which says what to go on with once it is.
    void showModel (const juce::String& modelID, std::function<void()> onInstalled = {});

    // For the one audio clip selected: Convert to MIDI's window (ui/shell/AudioToMidiPanel.h), then the conversion; and Detect
    // Chords, which asks nothing. Either shows the model's window first where the model isn't there.
    std::optional<ClipID> getClipToListenTo() const;
    void showConvertToMidi();
    void detectChords();
    void listenTo (ClipID, AudioToMidi::Wanted, const NoteFinding&);
    void installUpdate();
    void showUpdateState(); // the settings' icon's badge and the update command's name, as the update check is now
    juce::String shownUpdateName;
    // The mode (Settings::theme: dark, light or high contrast) and the look (Settings::look), which together say the theme the
    // window is drawn in (ui::getThemeFor()): high contrast is Classic's whatever the look.
    void setTheme (ui::ThemeMode);
    void setLook (ui::Look);
    bool isLookChosen (ui::Look) const;      // the look kept (ticked, greyed, in high contrast too)
    bool canChooseLookNow() const;           // not in high contrast, which is Classic's alone
    bool isModeChosen (ui::ThemeMode) const; // the mode chosen, while the window doesn't follow the system's
    ui::ThemeMode mode = ui::ThemeMode::dark;
    ui::Look look = ui::Look::porcelain; // until the settings' (Settings::look) is read, the app's default

    // Mode: Follow System: dark or light as the operating system is set, changing with it, as Ableton Live 12's Follow System,
    // VS Code's and Figma's do (the owner's UX audit, 2026-11-12); the settings keep it as "system".
    void followSystemTheme();
    bool followsSystemTheme = false;
    void applyTheme(); // the look in the mode, in every window
    void darkModeSettingChanged() override;
    void setHoverHelp (bool);
    void setInterfaceScale (float);
    void stepInterfaceScale (int direction); // to the next larger (1) or smaller (-1) size
    bool isFullScreenMode() const;           // the window fills the screen ("view.fullScreen")
    void setFullScreenMode (bool);
    void followFullScreen();     // shows the window as it is now: filling the screen, by that command or the window manager, or not
    bool fillsScreen = false;    // as followFullScreen() showed it last
    void setStartupSound (bool); // whether Phazite plays its sound once it has opened ("options.startupSound")

    // Whether Phazite's windows wear the system's title bar on Linux ("options.systemTitleBars"), from its next start on, so that
    // the windows open now keep matching.
    void setSystemTitleBars (bool);
    void setRenderAhead (bool); // whether the engine plays the tracks nobody plays ahead ("options.renderAhead")
    void setKeymap (const juce::String& name);
    void updateTitle();

    // Tells something without asking anything: news, or a problem, with a button for what to do next if there is one, in a
    // notice card over the window's corner (ui/shell/Notices.h); in a dialog while the window has no content yet.
    void tell (const juce::String& title, const juce::String& message, bool isProblem, const juce::String& actionName = {},
               std::function<void()> action = {});
    ui::TitleBar::WindowActions getWindowActions(); // what the title bar's own window buttons do

    // Phazite back in front from another program (ui::isAppInFront(), as the browser asks it): the open
    // song's sound files looked at again, so that one written again in its place meanwhile plays as it is now
    // (song/project/internal/ProjectContext.h: lookAgainAtFiles()). Asked as this window becomes active, and at each tick,
    // which catches a return through another of Phazite's windows.
    bool wasInFront = true;
    void lookAgainIfBackInFront();

    void timerCallback() override
    {
        updateTitle();
        showNextProgress(); // one waiting its turn, if the window before went without saying so
        lookAgainIfBackInFront();
        askAboutCrash();
    }
    void changeListenerCallback (juce::ChangeBroadcaster*) override; // the keys changed, or the update check

    juce::StringArray getMenuBarNames() override;
    juce::PopupMenu getMenuForIndex (int menuIndex, const juce::String& menuName) override;
    void menuItemSelected (int menuItemID, int topLevelMenuIndex) override;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MainWindow)
};

// The window's menus, as its title bar names them (MainWindow's, and the README's picture's: tests/ReadmePicture.cpp).
juce::StringArray getMainMenuNames();

// Where a window that was at saved opens, given the screens' areas for windows (each display's, without its task bar): as it
// was, if it lies on them (across two side by side, too); fitted to the screen that holds most of it (no larger, and moved
// onto it) if part of it is off them; and nowhere (the caller's default) if too little of it is on any screen to take it by
// its title bar (windowShownAtLeast pixels each way), as when the screen it was on is gone, or if saved is empty.
std::optional<juce::Rectangle<int>> placeWindow (juce::Rectangle<int> saved, const juce::Array<juce::Rectangle<int>>& screens);
inline constexpr int windowShownAtLeast = 64;

// Where a window maximized at shown goes back to, kept on the screen that holds shown's middle, so that it opens maximized
// there again: restored as it is if its middle is on that screen too; otherwise moved onto it, as far from its corner as
// it was from its own screen's (centred on it if no screen held it), and no larger. Restored as it is if no screen holds
// shown's middle.
juce::Rectangle<int> keepRestoredOnScreen (juce::Rectangle<int> restored, juce::Rectangle<int> shown,
                                           const juce::Array<juce::Rectangle<int>>& screens);

// The folders a scan of that format looks in, as JUCE's plug-in list keeps them in the settings, with that folder among them
// (the catalogue's plug-ins': CatalogueInstalls.h), put back each time the list scans, should the user have taken it away.
void keepScanFolder (juce::PropertiesFile&, juce::AudioPluginFormat&, const juce::File& folder);
} // namespace phazite
