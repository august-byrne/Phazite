// SPDX-License-Identifier: AGPL-3.0-or-later
#include "MainWindow.h"
#include "SideWindow.h"
#include "player/engine/StartupSound.h"
#include "player/engine/internal/AudioIO.h"
#include "player/engine/internal/EngineContext.h"
#include "player/plugins/internal/PluginHost.h"
#include "player/project/SharedSong.h"
#include "player/project/internal/Export.h"
#include "player/project/internal/SharedSong.h"
#include "services/SoundGenerator.h"
#include "song/arrangement/AudioClipModel.h"
#include "song/arrangement/Outlines.h"
#include "song/arrangement/SongSelection.h"
#include "song/arrangement/internal/AudioWork.h"
#include "song/arrangement/internal/Tracks.h"
#include "song/base/WholeFile.h"
#include "song/engine/AppInfo.h"
#include "song/project/ExampleSongs.h"
#include "song/project/internal/ProjectContext.h"
#include "song/transport/internal/Tempo.h"
#include "song/versions/VersionsModel.h"
#include "ui/components/DialogKeys.h"
#include "ui/components/ParameterText.h"
#include "ui/components/WindowFrame.h"
#include "ui/input/AppInFront.h"
#include "ui/input/CommandUI.h"
#include "ui/input/KeymapStore.h"
#include "ui/shell/AboutPanel.h"
#include "ui/shell/AudioToMidiPanel.h"
#include "ui/shell/CleanUpPanel.h"
#include "ui/shell/CrashReportPanel.h"
#include "ui/shell/ExportPanel.h"
#include "ui/shell/GenreGuidePanel.h"
#include "ui/shell/ModelPanel.h"
#include "ui/shell/ProgressPanel.h"
#include "ui/shell/ProgressionsPanel.h"
#include "ui/shell/SharedSongsPanel.h"
#include "ui/shell/SoundGeneratorPanel.h"
#include "ui/shell/UpdatePanel.h"
#include "ui/shell/UsagePanels.h"
#include "ui/theme/Icons.h"
#include "ui/theme/Materials.h"

#include <PhaziteText/app.h>
#include <PhaziteText/song-commands.h>
#include <PhaziteText/ui-components.h>
#include <PhaziteText/ui-input.h>
#include <PhaziteText/ui-shell.h>
#include <juce_audio_utils/juce_audio_utils.h> // PluginListComponent

#include <array>
#include <utility>

namespace phazite
{
namespace words = ::phazite::text::app;
namespace buttons = ::phazite::text::ui::components::buttons;
namespace categories = ::phazite::text::song::commands::categories;
namespace submenus = ::phazite::text::ui::input::submenus;

namespace
{
    // Interface sizes, on top of the operating system's display scaling (ui/shell/SettingsPanel.h, whose Interface Size picks one).
    using ui::interfaceScales;
    constexpr int firstRecentItemID = 100;

    // Each mode by the word the settings keep it by (Settings::theme), and the word they keep while the mode follows the
    // system's (MainWindow::followSystemTheme()); each look by its word (Settings::look).
    constexpr std::pair<ui::ThemeMode, const char*> themeWords[] { { ui::ThemeMode::dark, "dark" },
                                                                   { ui::ThemeMode::light, "light" },
                                                                   { ui::ThemeMode::highContrast, "highContrast" } };
    constexpr const char* systemThemeName = "system";
    constexpr std::pair<ui::Look, const char*> lookWords[] { { ui::Look::classic, "classic" },
                                                             { ui::Look::porcelain, "porcelain" },
                                                             { ui::Look::slate, "slate" } };

    // What a share link calls the version of the song it plays, unless the user says otherwise: the name given to the version the
    // song is now, with nothing changed since, or none. The one a project begins with has none, as Phazite saved and named that
    // ("First version"); nor has a version open to look at: an export goes back to Now first.
    juce::String getNameOfVersion (const ProjectContext& context)
    {
        const auto base = getBaseVersion (context);
        const auto isGiven = base.has_value() && base->hasOwnName && ! base->parents.isEmpty();
        return isGiven && ! mayHaveChangesSinceLastVersion (context) ? base->name : juce::String();
    }

    constexpr bool areThemeWordsTaken()
    {
        for (const auto& entry : themeWords)
            if (! Settings::theme.allows (entry.second))
                return false;

        for (const auto& entry : lookWords)
            if (! Settings::look.allows (entry.second))
                return false;

        return Settings::theme.allows (systemThemeName);
    }

    static_assert (areThemeWordsTaken(), "each mode's and look's word is one Settings::theme or Settings::look takes");

    template <typename Value, size_t size>
    juce::String toWord (const std::pair<Value, const char*> (&words)[size], Value value, const char* fallback)
    {
        for (const auto& entry : words)
            if (entry.first == value)
                return entry.second;

        return fallback;
    }

    template <typename Value, size_t size>
    Value fromWord (const std::pair<Value, const char*> (&words)[size], const juce::String& word)
    {
        for (const auto& entry : words)
            if (word == entry.second)
                return entry.first;

        return words[0].first;
    }

    // The plug-ins scanning found, in the plug-in list's window (JUCE's), which keeps the folders it scans in Phazite's
    // settings file (none for services with their settings in memory); the services keep the list there (AppServices.h).
    // A scan under way stops as the window closes.
    class PluginList final : public juce::PluginListComponent,
                             private juce::Timer
    {
    public:
        PluginList (PluginHost& h, juce::PropertiesFile* settingsFile)
            : juce::PluginListComponent (h.getFormats(), h.getKnownPlugins(),
                                         Settings::getFolder().getChildFile ("PluginScanDeadMansPedal"), settingsFile,
                                         true), // allow plug-ins that load asynchronously (AUv3)
              host (h)
        {
            setTitle (words::mainWindow::windows::plugins);
            host.takeScanProblems(); // those of a scan before this window
            startTimerHz (problemChecksPerSecond);
        }

        // Before JUCE's list waits for its scanning thread to finish: for up to a minute, and then its thread pool ends a
        // thread that hasn't stopped within half a second by force. JUCE workaround W1 (docs/juce-workarounds.md).
        ~PluginList() override
        {
            if (isScanning())
                host.cancelScan();
        }

    private:
        static constexpr int problemChecksPerSecond = 4;
        PluginHost& host;
        juce::StringArray problems; // the scan's, shown as it ends

        // What the scan left out of the files it scanned (a shell file's list cut short), said as JUCE's own window says
        // which files failed, once the scan has ended, rather than left out silently (the review of known bug 181).
        void timerCallback() override
        {
            problems.addArray (host.takeScanProblems());

            if (problems.isEmpty() || isScanning())
                return;

            juce::AlertWindow::showAsync (juce::MessageBoxOptions()
                                              .withIconType (juce::MessageBoxIconType::WarningIcon)
                                              .withTitle (words::mainWindow::scan::title)
                                              .withMessage (juce::String (words::mainWindow::scan::leftOut) + "\n\n"
                                                            + std::exchange (problems, {}).joinIntoString ("\n"))
                                              .withButton (buttons::ok, 0)
                                              .withAssociatedComponent (this),
                                          nullptr);
        }

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PluginList)
    };
} // namespace

MainWindow::MainWindow (ui::CommandBridge& bridge, ProjectSession& s, ui::LookAndFeel& lf, AppServices& appServices,
                        Surroundings surroundingsToUse)
    : juce::DocumentWindow (appName, lf.getPalette().surface, juce::DocumentWindow::allButtons, surroundingsToUse.addToDesktop),
      surroundings (std::move (surroundingsToUse)),
      commands (bridge),
      session (s),
      lookAndFeel (lf),
      services (appServices),
      computerKeyboard ([&audio = getAudioIO (appServices.engineContext)] (const juce::MidiMessage& m) { audio.playLive (m); },
                        ui::getSystemLayout(), &inputGate),
      shortcutKeys (bridge, ui::getSystemLayout(), &inputGate),
      pluginKeys (shortcutKeys, computerKeyboard),
      // Plug-in windows' menus save and load presets, and keep their key switches in the settings; play and stop, and the
      // computer keyboard, work over plug-in windows too; a drum sampler's pads in its own window swap their sounds from the
      // browser.
      pluginWindowServices { s.getContext(), appServices.library, appServices.settings, pluginKeys,
                             [this] (DeviceID device, int pad) { shell->startSwap (device, pad); } },
      // A value typed into a plug-in's control holds the window while the plug-in reads it: the project's hold for work, the
      // window's one hold (InputHold.h).
      windowServices { [&context = s.getContext()] (const juce::String& title, ProjectContext::Cancel cancel)
                       { return context.holdForWork (title, std::move (cancel)); } }
{
    // Phazite's own title bar on Windows and Linux (ui/shell/TitleBar.h), in the bar the system would draw: the content fills the
    // window, and findControlAtPoint() says which of its parts are the caption and the buttons. macOS keeps the system's, as
    // Linux does where the settings ask for it (docs/design.md, section 4). setResizable(), below, makes the window again with
    // getDesktopWindowStyleFlags().
    lookAndFeel.setTitleBarsDrawn (! services.settings.get (Settings::systemTitleBars));

    if (lookAndFeel.drawsTitleBars())
    {
        setTitleBarButtonsRequired (0, false);
        setTitleBarHeight (0);
    }

    setUsingNativeTitleBar (! lookAndFeel.drawsTitleBars());
    setInterfaceScale ((float) services.settings.get (Settings::interfaceScale));

    auto content = std::make_unique<ui::AppShell> (services.engineContext, commands, shortcutKeys, computerKeyboard, inputGate,
                                                   s.getContext(), services.settings, services.soundPacks, services.pluginInstalls,
                                                   services.library, *services.previewer, services.chatSetup, &clipWaveforms);
    shell = content.get();
    shell->getAssistantChat().whyNoCalls = [&s]
    { return s.isClosingOrQuitting() ? juce::String (::phazite::text::app::assistant::closing) : juce::String(); };
    setContentOwned (content.release(), false);

    if (services.sharing.hasServer())
        shell->setListenerNotes (&services.listenerNotes);

    if (services.usageNumbers.canAsk())
        usageWatch = std::make_unique<ui::UsageWatch> (
            services.usageNumbers, commands.getRegistry(), [this] (const juce::Component& component) { return findPart (component); },
            [this] { return shortcutKeys.isRepeating(); });

    // That Phazite crashed is one of those numbers, of the day it did, which only the run after it hears.
    if (const auto when = services.crashReports.getLastCrash())
        services.usageNumbers.countCrash (*when);

    setResizable (true, false);
    setResizeLimits (800, 500, 16384, 16384);
    restorePlace();
    restoredPlace = getBounds();

    // Menus, tooltips and the pickers open inside this window, on frosted glass, unless the system reduces transparency
    // (ui/theme/Popups.h); and what moves by itself shows where it ends at once where the system shows less motion.
    ui::setPopupsInside (*this);
    lookAndFeel.setTransparencyReduced (ui::isTransparencyReducedBySystem());
    lookAndFeel.setMotionReduced (ui::isMotionReducedBySystem());

    look = fromWord (lookWords, services.settings.get (Settings::look));

    if (const auto theme = services.settings.get (Settings::theme); theme == systemThemeName)
        followSystemTheme();
    else
        setTheme (fromWord (themeWords, theme));

    juce::Desktop::getInstance().addDarkModeSettingListener (this);
    setHoverHelp (services.settings.get (Settings::hoverHelp));

    computerKeyboard.setEnabled (services.settings.get (Settings::computerKeyboard));
    computerKeyboard.onChange = [this]
    {
        services.settings.set (Settings::computerKeyboard, computerKeyboard.isEnabled());
        menuItemsChanged();
    };

    // The menus, in the title bar, or on macOS in the menu bar at the top of the screen.
#if JUCE_MAC
    juce::MenuBarModel::setMacMainMenu (this);
#else
    shell->getTitleBar().setMenus (this);
#endif
    setApplicationCommandManagerToWatch (&commands.getCommandManager());

    if (! isUsingNativeTitleBar())
        shell->getTitleBar().setWindowActions (getWindowActions());

    // Shortcuts work anywhere in the window, and the computer keyboard gets its letters before they do.
    computerKeyboard.leaveKeysOf (&commands); // the key that turns it off stays that command's
    windowKeys = std::make_unique<ui::WindowKeys> (*this, shortcutKeys, computerKeyboard);
    commands.getCommandManager().getKeyMappings()->addChangeListener (this);

    // The devices' windows open over this one, for the project open.
    deviceWindows = std::make_unique<DeviceWindows> (s.getContext(), this, &pluginWindowServices);

    // The work that reads much of an audio file (an import, Normalize, Quantize Audio) shows its progress here after a second.
    getAudioWork (s.getContext()).setHost (this);
    // And the window takes no input while it reads, but the keys of what the gate lets run then: the transport's and the few
    // others that change nothing.
    s.getInputHold().setWindow (
        shell, &inputGate,
        [this] (const juce::KeyPress& key)
        {
            // Escape before a progress window shows is the work's Cancel, as it is once it shows (ProjectSession.h).
            if (key == juce::KeyPress::escapeKey && session.cancelHeldWork())
                return true;

            return shortcutKeys.keyPressed (key, nullptr);
        },
        [this] (bool isKeyDown) { shortcutKeys.keyStateChanged (isKeyDown, nullptr); });
    shell->getTextFieldRelease().setHold (&InputHold::isHold); // under which a press takes the keys from no field
    s.getContext().setInputHolder (&s.getInputHold());         // which the audio files' work and the versions' holds take

    session.dialogParent = this;
    session.setAutoSave (services.settings.get (Settings::autoSave)); // File > Auto Save, as the settings keep it
    session.onAutoSaveChanged = [this] (bool on) { services.settings.set (Settings::autoSave, on); };
    session.onExport = [this] { showExport(); };
    session.onCleanUpAudio = [this] { showCleanUp(); };
    session.onProjectLeaving = [this] { stopSoundGenerator(); };
    session.onProjectClosing = [this]
    {
        delete exportWindow.getComponent();       // its export holds the song
        delete progressWindow.getComponent();     // its freeze, bounce or wait too
        progressWaiting.clear();                  // and those waiting their turn
        delete progressionsWindow.getComponent(); // it plays and changes that project's chords
        delete cleanUpWindow.getComponent();      // it lists that project's files
        delete audioToMidiWindow.getComponent();  // it is about one of that project's clips
        deviceWindows->closeAll();                // storing what their plug-ins changed into the song
        services.songLinks.setProjectFile ({});   // once no window sends its song anywhere

        stopSoundGenerator(); // its window stays, with its sounds
    };
    session.onProjectChanged = [this]
    {
        // The views follow the project context by themselves.
        updateTitle();
        menuItemsChanged(); // the recent projects
        const auto* project = session.getProject();
        services.songLinks.setProjectFile (project != nullptr ? project->getFile() : juce::File());
    };

    // What the session tells without asking anything, news or a problem, in a card over the window's corner rather than a
    // dialog that stops everything (the owner's UX audit, 2026-11-12).
    session.onNotice = [this] (const juce::String& title, const juce::String& message) { tell (title, message, false); };
    session.onError = [this] (const juce::String& title, const juce::String& message) { tell (title, message, true); };

    audioToMidi =
        std::make_unique<AudioToMidi> (s.getContext(), services.models, services.modelRunner,
                                       [this] (const juce::String& title, const juce::String& message) { tell (title, message, true); });

    // A newer release found marks the settings' icon, and names the update command after it.
    services.updates.addChangeListener (this);
    showUpdateState();

    services.crashReports.onSent = [this] (const SharingServer::Outcome& outcome) { tellOfCrashReport (outcome); };

    updateTitle();
    startTimerHz (1); // the title shows unsaved changes

    // Maximized as it was closed, before it shows: it opens so, on the screen its place is on.
    maximizeWhenOnDesktop = services.settings.get (Settings::windowMaximized);
    maximizeIfWaiting();
    placeRestored = true;
    setVisible (true);
}

MainWindow::~MainWindow()
{
    keepPlace(); // as it closes, maximized or not
    stopTimer();
    usageWatch = nullptr; // before what it looks through
    juce::Desktop::getInstance().removeDarkModeSettingListener (this);
    services.updates.removeChangeListener (this);
    services.crashReports.onSent = nullptr;
    audioToMidi = nullptr; // what it listens to stops, and its hold of the window goes
    session.onProjectLeaving = nullptr;
    session.onProjectClosing = nullptr;
    session.onProjectChanged = nullptr;
    session.onNotice = nullptr;
    session.onError = nullptr;
    session.onExport = nullptr;
    session.onCleanUpAudio = nullptr;
    session.dialogParent = nullptr;
    getAudioWork (session.getContext()).setHost (nullptr);
    session.getContext().setInputHolder (nullptr);
    session.getInputHold().setWindow (nullptr, nullptr, nullptr);
    progressWaiting.clear();

    // Close the dialogs: they point into the engine context and the commands, which are destroyed after this window, and
    // an export, a freeze or a bounce into the project's song. And the devices' windows, which use the keys and services
    // that go next. An export that stops as Phazite quits isn't told.
    if (auto* window = exportWindow.getComponent())
        if (auto* panel = dynamic_cast<ui::ExportPanel*> (window->getContentComponent()))
            panel->onClosedWhileExporting = nullptr;

    dropCrashQuestion();
    delete crashWindow.getComponent();
    delete exportWindow.getComponent();
    delete progressWindow.getComponent();
    delete progressionsWindow.getComponent();
    delete cleanUpWindow.getComponent();
    delete pluginListWindow.getComponent();
    delete welcomeWindow.getComponent();
    delete aboutWindow.getComponent();
    delete updatesWindow.getComponent();     // it listens to the update check, the services'
    delete modelWindow.getComponent();       // and it to a model, the services' too
    delete sharedSongsWindow.getComponent(); // and this one to the sharing
    delete sentUsageWindow.getComponent();
    delete audioToMidiWindow.getComponent();
    soundGenerator = nullptr; // putting back what it tries in the song
    genreGuide = nullptr;
    deviceWindows = nullptr;

    session.letGoOfProgressHost(); // the work holding the window cancelled, and no wait's window ended on this after
    commands.getCommandManager().getKeyMappings()->removeChangeListener (this);
    windowKeys = nullptr;
    computerKeyboard.onChange = nullptr;
#if JUCE_MAC
    juce::MenuBarModel::setMacMainMenu (nullptr);
#endif
    shell->getTitleBar().setMenus (nullptr);
    shell->getTitleBar().setWindowActions (std::nullopt);
    clearContentComponent();
}

void MainWindow::closeButtonPressed()
{
    requestQuit();
}

void MainWindow::requestQuit()
{
    if (surroundings.quit != nullptr)
        surroundings.quit();
    else
        juce::JUCEApplication::getInstance()->systemRequestedQuit(); // asks to save unsaved changes first
}

juce::DialogWindow* MainWindow::launch (juce::Component* content, const juce::String& title)
{
    return launch (content, title, DialogShape {});
}

juce::DialogWindow* MainWindow::launch (juce::Component* content, const juce::String& title, DialogShape shape)
{
    juce::DialogWindow::LaunchOptions options;
    options.dialogTitle = title;
    options.dialogBackgroundColour = lookAndFeel.getPalette().surface;
    options.escapeKeyTriggersCloseButton = shape.escapeCloses;
    options.resizable = shape.resizable;
    options.componentToCentreAround = this;
    options.associatedComponent = this; // which it stays above, and is minimised and moved with
    options.content.setOwned (content);

    auto* dialog = surroundings.launchDialog != nullptr ? surroundings.launchDialog (options) : ui::launchDialog (options);
    ui::giveKeysToContent (*dialog);
    return dialog;
}

void MainWindow::activeWindowStatusChanged()
{
    juce::DocumentWindow::activeWindowStatusChanged();

    // Keys released in another window would never reach this one.
    if (! isActiveWindow() && windowKeys != nullptr)
        windowKeys->releaseKeys();

    if (shell != nullptr)
        shell->getTitleBar().setWindowActive (isActiveWindow());

    lookAgainIfBackInFront();
}

void MainWindow::lookAgainIfBackInFront()
{
    const auto inFront = ui::isAppInFront();

    if (inFront && ! wasInFront)
        lookAgainAtFiles (session.getContext());

    services.listenerNotes.setInFront (inFront);
    wasInFront = inFront;
}

auto MainWindow::findControlAtPoint (juce::Point<float> point) const -> WindowControlKind
{
    using Kind = WindowControlKind;

    // Filling the screen, it neither moves nor resizes.
    if (isFullScreenMode())
        return Kind::client;

    // A band along the top resizes the window, as Windows 11 expects it inside the window, and along the title bar's
    // sides; below the title bar, JUCE gives the content's edges and corners a band of their own. Not while it is maximized.
    if (! isFullScreen())
        if (const auto edge = ui::findTitleBarEdgeAt (point, getWidth(), ui::Shell::titleBarHeight); edge != Kind::client)
            return edge;

    if (ui::isPopUpAt (*this, point))
        return Kind::client;

    // The title bar's empty parts are the caption, which moves the window, and its window buttons are the system's to press on
    // Windows.
    return shell != nullptr ? shell->getWindowControlAt (shell->getLocalPoint (this, point.roundToInt())) : Kind::client;
}

void MainWindow::resized()
{
    juce::DocumentWindow::resized();
    ui::raiseResizingEdges (resizableBorder.get());
    followFullScreen();
    keepPlace();
}

void MainWindow::maximiseButtonPressed()
{
    if (! onLinux.setMaximised (! isFullScreen()))
        juce::DocumentWindow::maximiseButtonPressed();
}

void MainWindow::moved()
{
    juce::DocumentWindow::moved();
    keepPlace();
}

juce::Array<juce::Rectangle<int>> MainWindow::getScreens() const
{
    if (surroundings.screens != nullptr)
        return surroundings.screens();

    juce::Array<juce::Rectangle<int>> screens;

    for (const auto& display : juce::Desktop::getInstance().getDisplays().displays)
        screens.add (display.userBounds.getSmallestIntegerContainer()); // neighbours at a fractional scale meet, not a pixel apart

    return screens;
}

void MainWindow::restorePlace()
{
    const auto screens = getScreens();

    if (const auto place = placeWindow (juce::Rectangle<int>::fromString (services.settings.get (Settings::windowPlace)), screens))
    {
        setBounds (*place);
        return;
    }

    // The main screen (JUCE lists it first), with its default size, fitted to a small one.
    if (! screens.isEmpty())
    {
        if (const auto place =
                placeWindow (juce::Rectangle<int> (defaultWidth, defaultHeight).withCentre (screens.getFirst().getCentre()), screens))
        {
            setBounds (*place);
            return;
        }
    }

    centreWithSize (defaultWidth, defaultHeight);
}

void MainWindow::maximizeIfWaiting()
{
    auto* peer = isOnDesktop() ? getPeer() : nullptr;

    if (! maximizeWhenOnDesktop || peer == nullptr)
        return;

    maximizeWhenOnDesktop = false;

    if (onLinux.setMaximised (true)) // the window manager knows where it goes back to: where it is
        return;

    // As JUCE puts a maximized window on the desktop again: maximized, then where it goes back to.
    const auto restored = getBounds();
    setFullScreen (true);
    peer->setNonFullScreenBounds (restored);
}

void MainWindow::parentHierarchyChanged()
{
    juce::DocumentWindow::parentHierarchyChanged();
    maximizeIfWaiting(); // put on the desktop by whoever made it (Surroundings::addToDesktop)
}

void MainWindow::keepPlace()
{
    // Not while it is made, minimized, or fills the screen (View > Full Screen, which isn't kept).
    if (! placeRestored || isMinimised() || isFullScreenMode())
        return;

    if (isFullScreen())
    {
        // Where it goes back to, on the screen it is maximized on: moved to another screen while maximized, it opens
        // maximized there next time.
        services.settings.set (Settings::windowMaximized, true);
        services.settings.set (Settings::windowPlace, keepRestoredOnScreen (restoredPlace, getBounds(), getScreens()).toString());
        return;
    }

    restoredPlace = getBounds();
    services.settings.set (Settings::windowMaximized, false);
    services.settings.set (Settings::windowPlace, restoredPlace.toString());
}

std::optional<juce::Rectangle<int>> placeWindow (juce::Rectangle<int> saved, const juce::Array<juce::Rectangle<int>>& screens)
{
    if (saved.isEmpty())
        return std::nullopt;

    // The screen that holds most of it, and what of it they all hold (neighbours may share a pixel, rounded up from a
    // fractional scale).
    const juce::Rectangle<int>* best = nullptr;
    juce::int64 bestArea = 0;
    juce::RectangleList<int> onScreens;

    for (const auto& screen : screens)
    {
        const auto shared = screen.getIntersection (saved);
        const auto area = (juce::int64) shared.getWidth() * shared.getHeight();
        onScreens.add (shared);

        if (area > bestArea && shared.getWidth() >= windowShownAtLeast && shared.getHeight() >= windowShownAtLeast)
        {
            best = &screen;
            bestArea = area;
        }
    }

    if (best == nullptr)
        return std::nullopt;

    // All on the screens: where it was.
    if (onScreens.containsRectangle (saved))
        return saved;

    // Partly off them: no larger than that screen, and on it.
    return saved.withSize (juce::jmin (saved.getWidth(), best->getWidth()), juce::jmin (saved.getHeight(), best->getHeight()))
        .constrainedWithin (*best);
}

juce::Rectangle<int> keepRestoredOnScreen (juce::Rectangle<int> restored, juce::Rectangle<int> shown,
                                           const juce::Array<juce::Rectangle<int>>& screens)
{
    const auto findScreen = [&screens] (juce::Point<int> point) -> const juce::Rectangle<int>*
    {
        for (const auto& screen : screens)
            if (screen.contains (point))
                return &screen;

        return nullptr;
    };

    const auto* target = findScreen (shown.getCentre());

    if (target == nullptr || target->contains (restored.getCentre()))
        return restored;

    const auto* own = findScreen (restored.getCentre());
    const auto size =
        restored.withSize (juce::jmin (restored.getWidth(), target->getWidth()), juce::jmin (restored.getHeight(), target->getHeight()));
    const auto moved = own != nullptr ? size + (target->getPosition() - own->getPosition()) : size.withCentre (target->getCentre());
    return moved.constrainedWithin (*target);
}

int MainWindow::getDesktopWindowStyleFlags() const
{
    // The window has these buttons where Phazite draws them too, and the system needs to know it: Windows for their clicks and its
    // snap layouts, and LinuxWindow.h for a double click on the title bar.
    return juce::DocumentWindow::getDesktopWindowStyleFlags() | juce::ComponentPeer::windowHasMinimiseButton
           | juce::ComponentPeer::windowHasMaximiseButton | juce::ComponentPeer::windowHasCloseButton;
}

ui::TitleBar::WindowActions MainWindow::getWindowActions()
{
    return { .minimise = [this] { minimiseButtonPressed(); },
             .toggleMaximised = [this] { maximiseButtonPressed(); },
             .close = [this] { closeButtonPressed(); },
             .isMaximised = [this] { return isFullScreen(); } };
}

bool MainWindow::keyPressed (const juce::KeyPress& key)
{
    if (windowKeys != nullptr && windowKeys->keyPressedAfterListeners (key))
        return true;

    return juce::DocumentWindow::keyPressed (key);
}

void MainWindow::addCommands()
{
    auto& registry = commands.getRegistry();
    shell->addCommands (registry);

    registry.add ({ .id = "app.quit",
                    .name = words::commands::app::quit::name,
                    .category = categories::app,
                    .description = words::commands::app::quit::description,
                    .synonyms = phazite::splitSynonyms (words::commands::app::quit::synonyms),
                    .perform = [this] { requestQuit(); } });

    registry.add ({ .id = "options.settings",
                    .name = words::commands::options::settings::name,
                    .category = categories::options,
                    .description = words::commands::options::settings::description,
                    .synonyms = phazite::splitSynonyms (words::commands::options::settings::synonyms),
                    .perform = [this] { showSettings (std::nullopt); } });

    registry.add ({ .id = "options.audioSettings",
                    .name = words::commands::options::audioSettings::name,
                    .category = categories::options,
                    .description = words::commands::options::audioSettings::description,
                    .synonyms = phazite::splitSynonyms (words::commands::options::audioSettings::synonyms),
                    .perform = [this] { showSettings (ui::SettingsPanel::audio); } });

    registry.add ({ .id = "options.midiSettings",
                    .name = words::commands::options::midiSettings::name,
                    .category = categories::options,
                    .description = words::commands::options::midiSettings::description,
                    .synonyms = phazite::splitSynonyms (words::commands::options::midiSettings::synonyms),
                    .perform = [this] { showSettings (ui::SettingsPanel::midi); } });

    registry.add ({ .id = "options.assistantSettings",
                    .name = words::commands::options::assistantSettings::name,
                    .category = categories::options,
                    .description = words::commands::options::assistantSettings::description,
                    .synonyms = phazite::splitSynonyms (words::commands::options::assistantSettings::synonyms),
                    .perform = [this] { showSettings (ui::SettingsPanel::assistant); } });

    // The songs shared by links, once there is a server to share them by.
    if (services.sharing.hasServer())
        registry.add ({ .id = "project.sharedSongs",
                        .name = words::commands::project::sharedSongs::name,
                        .category = categories::project,
                        .description = words::commands::project::sharedSongs::description,
                        .synonyms = phazite::splitSynonyms (words::commands::project::sharedSongs::synonyms),
                        .perform = [this] { showSharedSongs(); } });

    registry.add ({ .id = "chords.progressions",
                    .name = words::commands::chords::progressions::name,
                    .category = categories::chords,
                    .description = words::commands::chords::progressions::description,
                    .synonyms = phazite::splitSynonyms (words::commands::chords::progressions::synonyms),
                    .perform = [this] { showProgressions(); },
                    .isEnabled = [this] { return session.getContext().hasProject(); } });

    registry.add ({ .id = "section.genreGuide",
                    .name = words::commands::section::genreGuide::name,
                    .category = categories::section,
                    .description = words::commands::section::genreGuide::description,
                    .synonyms = phazite::splitSynonyms (words::commands::section::genreGuide::synonyms),
                    .perform = [this] { showGenreGuide(); } });

    addSoundGeneratorCommands (registry, services.soundGenerator, session.getContext()); // sound.generate

    registry.add ({ .id = "sound.generator",
                    .name = words::commands::sound::generator::name,
                    .category = categories::browser,
                    .description = words::commands::sound::generator::description,
                    .synonyms = phazite::splitSynonyms (words::commands::sound::generator::synonyms),
                    .perform = [this] { showSoundGenerator(); },
                    .isEnabled = [this] { return session.getContext().hasProject(); } });

    registry.add ({ .id = "input.computerKeyboard",
                    .name = words::commands::input::computerKeyboard::name,
                    .category = categories::input,
                    .description = words::commands::input::computerKeyboard::description,
                    .synonyms = phazite::splitSynonyms (words::commands::input::computerKeyboard::synonyms),
                    .perform = [this] { computerKeyboard.setEnabled (! computerKeyboard.isEnabled()); },
                    .isTicked = [this] { return computerKeyboard.isEnabled(); } });

    registry.add ({ .id = "options.scanPlugins",
                    .name = words::commands::options::scanPlugins::name,
                    .category = categories::options,
                    .description = words::commands::options::scanPlugins::description,
                    .synonyms = phazite::splitSynonyms (words::commands::options::scanPlugins::synonyms),
                    .perform = [this] { showPluginList(); } });

    registry.add ({ .id = "options.keyboardShortcuts",
                    .name = words::commands::options::keyboardShortcuts::name,
                    .category = categories::options,
                    .description = words::commands::options::keyboardShortcuts::description,
                    .synonyms = phazite::splitSynonyms (words::commands::options::keyboardShortcuts::synonyms),
                    .perform = [this] { showSettings (ui::SettingsPanel::shortcuts); } });

    for (const auto& keymap : ui::Keymap::getBuiltIn())
    {
        const auto name = keymap.name;
        registry.add ({ .id = "options.keymap." + name.removeCharacters (" ").toLowerCase(),
                        .name = words::commands::options::keymap::name (name),
                        .category = categories::options,
                        .description = keymap.description,
                        .synonyms = phazite::splitSynonyms (words::commands::options::keymap::synonyms),
                        .perform = [this, name] { setKeymap (name); },
                        .isTicked = [this, name] { return commands.getKeymap().name == name; } });
    }

    // The looks, before the modes, as the settings and the Manage menu show them: what the window is made of, then how light.
    struct LookChoice
    {
        ui::Look value;
        const char* id;
        text::Text name;
        text::Text description;
    };

    for (const auto& choice : { LookChoice { ui::Look::classic, "options.look.classic", words::commands::options::look::classic::name,
                                             words::commands::options::look::classic::description },
                                LookChoice { ui::Look::porcelain, "options.look.porcelain", words::commands::options::look::porcelain::name,
                                             words::commands::options::look::porcelain::description },
                                LookChoice { ui::Look::slate, "options.look.slate", words::commands::options::look::slate::name,
                                             words::commands::options::look::slate::description } })
    {
        const auto chosen = choice.value;
        registry.add ({ .id = choice.id,
                        .name = choice.name,
                        .category = categories::options,
                        .description = choice.description,
                        .synonyms = phazite::splitSynonyms (words::commands::options::look::synonyms),
                        .perform = [this, chosen] { setLook (chosen); },
                        .isEnabled = [this] { return canChooseLookNow(); },
                        .isTicked = [this, chosen] { return isLookChosen (chosen); } });
    }

    struct ThemeChoice
    {
        ui::ThemeMode value;
        const char* id;
        text::Text name;
        text::Text description;
    };

    for (const auto& choice :
         { ThemeChoice { ui::ThemeMode::dark, "options.theme.dark", words::commands::options::theme::dark::name,
                         words::commands::options::theme::dark::description },
           ThemeChoice { ui::ThemeMode::light, "options.theme.light", words::commands::options::theme::light::name,
                         words::commands::options::theme::light::description },
           ThemeChoice { ui::ThemeMode::highContrast, "options.theme.highcontrast", words::commands::options::theme::highContrast::name,
                         words::commands::options::theme::highContrast::description } })
    {
        const auto chosen = choice.value;
        registry.add ({ .id = choice.id,
                        .name = choice.name,
                        .category = categories::options,
                        .description = choice.description,
                        .synonyms = phazite::splitSynonyms (words::commands::options::theme::synonyms),
                        .perform = [this, chosen] { setTheme (chosen); },
                        .isTicked = [this, chosen] { return isModeChosen (chosen); } });
    }

    registry.add ({ .id = "options.theme.followsystem",
                    .name = words::commands::options::theme::followSystem::name,
                    .category = categories::options,
                    .description = words::commands::options::theme::followSystem::description,
                    .synonyms = phazite::splitSynonyms (words::commands::options::theme::followSystem::synonyms),
                    .perform = [this] { followSystemTheme(); },
                    .isTicked = [this] { return followsSystemTheme; } });

    registry.add ({ .id = "options.startupSound",
                    .name = words::commands::options::startupSound::name,
                    .category = categories::options,
                    .description = words::commands::options::startupSound::description,
                    .synonyms = phazite::splitSynonyms (words::commands::options::startupSound::synonyms),
                    .perform = [this] { setStartupSound (! services.settings.get (Settings::startupSound)); },
                    .isTicked = [this] { return services.settings.get (Settings::startupSound); } });

    // Where there is a choice: Windows' own can't hold the menus, and Phazite draws none on macOS.
#if JUCE_LINUX || JUCE_BSD
    registry.add ({ .id = "options.systemTitleBars",
                    .name = words::commands::options::systemTitleBars::name,
                    .category = categories::options,
                    .description = words::commands::options::systemTitleBars::description,
                    .synonyms = phazite::splitSynonyms (words::commands::options::systemTitleBars::synonyms),
                    .perform = [this] { setSystemTitleBars (! services.settings.get (Settings::systemTitleBars)); },
                    .isTicked = [this] { return services.settings.get (Settings::systemTitleBars); } });
#endif

    registry.add ({ .id = "options.renderAhead",
                    .name = words::commands::options::renderAhead::name,
                    .category = categories::options,
                    .description = words::commands::options::renderAhead::description,
                    .synonyms = phazite::splitSynonyms (words::commands::options::renderAhead::synonyms),
                    .perform = [this] { setRenderAhead (! services.settings.get (Settings::renderAhead)); },
                    .isTicked = [this] { return services.settings.get (Settings::renderAhead); } });

    registry.add ({ .id = "view.interfaceLarger",
                    .name = words::commands::view::interfaceLarger::name,
                    .category = categories::view,
                    .description = words::commands::view::interfaceLarger::description,
                    .synonyms = phazite::splitSynonyms (words::commands::view::interfaceLarger::synonyms),
                    .perform = [this] { stepInterfaceScale (1); },
                    .isEnabled = [] { return juce::Desktop::getInstance().getGlobalScaleFactor() < interfaceScales.back() - 0.01f; } });

    registry.add ({ .id = "view.interfaceSmaller",
                    .name = words::commands::view::interfaceSmaller::name,
                    .category = categories::view,
                    .description = words::commands::view::interfaceSmaller::description,
                    .synonyms = phazite::splitSynonyms (words::commands::view::interfaceSmaller::synonyms),
                    .perform = [this] { stepInterfaceScale (-1); },
                    .isEnabled = [] { return juce::Desktop::getInstance().getGlobalScaleFactor() > interfaceScales.front() + 0.01f; } });

    registry.add ({ .id = "view.interfaceNormal",
                    .name = words::commands::view::interfaceNormal::name,
                    .category = categories::view,
                    .description = words::commands::view::interfaceNormal::description,
                    .synonyms = phazite::splitSynonyms (words::commands::view::interfaceNormal::synonyms),
                    .perform = [this] { setInterfaceScale (1.0f); } });

    registry.add ({ .id = "view.fullScreen",
                    .name = words::commands::view::fullScreen::name,
                    .category = categories::view,
                    .description = words::commands::view::fullScreen::description,
                    .synonyms = phazite::splitSynonyms (words::commands::view::fullScreen::synonyms),
                    .perform = [this] { setFullScreenMode (! isFullScreenMode()); },
                    .isTicked = [this] { return isFullScreenMode(); } });

    registry.add ({ .id = "view.hoverHelp",
                    .name = words::commands::view::hoverHelp::name,
                    .category = categories::view,
                    .description = words::commands::view::hoverHelp::description,
                    .synonyms = phazite::splitSynonyms (words::commands::view::hoverHelp::synonyms),
                    .perform = [this] { setHoverHelp (tipsInside == nullptr); },
                    .isTicked = [this] { return tipsInside != nullptr; } });

    registry.add ({ .id = "help.welcome",
                    .name = words::commands::help::welcome::name,
                    .category = categories::help,
                    .description = words::commands::help::welcome::description,
                    .synonyms = phazite::splitSynonyms (words::commands::help::welcome::synonyms),
                    .perform = [this] { showWelcome (ui::WelcomePanel::comingFrom); } });

    registry.add ({ .id = "help.phaziteSounds",
                    .name = words::commands::help::phaziteSounds::name,
                    .category = categories::help,
                    .description = words::commands::help::phaziteSounds::description,
                    .synonyms = phazite::splitSynonyms (words::commands::help::phaziteSounds::synonyms),
                    .perform = [this] { showWelcome (ui::WelcomePanel::sounds); } });

    // Updates, asked of Phazite's releases on GitHub only when the user asks, or turned on (services/Updates.h).
    registry.add ({ .id = "help.checkForUpdates",
                    .name = words::commands::help::checkForUpdates::name,
                    .category = categories::help,
                    .description = words::commands::help::checkForUpdates::description,
                    .synonyms = phazite::splitSynonyms (words::commands::help::checkForUpdates::synonyms),
                    .perform = [this] { showUpdates(); },
                    .currentName = [this] { return ui::getUpdateCommandName (services.updates); } });

    registry.add ({ .id = "options.updateCheck",
                    .name = words::commands::options::updateCheck::name,
                    .category = categories::options,
                    .description = words::commands::options::updateCheck::description,
                    .synonyms = phazite::splitSynonyms (words::commands::options::updateCheck::synonyms),
                    .perform = [this] { services.updates.setChecksAtStart (! services.updates.checksAtStart()); },
                    .isTicked = [this] { return services.updates.checksAtStart(); } });

    // Phazite's usage numbers (services/UsageNumbers.h), off until the user agrees, where there is a server to send them to.
    if (services.usageNumbers.canAsk())
    {
        registry.add ({ .id = "options.usageNumbers",
                        .name = words::commands::options::usageNumbers::name,
                        .category = categories::options,
                        .description = words::commands::options::usageNumbers::description,
                        .synonyms = phazite::splitSynonyms (words::commands::options::usageNumbers::synonyms),
                        .perform = [this] { services.usageNumbers.answer (! services.usageNumbers.isOn()); },
                        .isTicked = [this] { return services.usageNumbers.isOn(); } });

        registry.add ({ .id = "options.sentUsageNumbers",
                        .name = words::commands::options::sentUsageNumbers::name,
                        .category = categories::options,
                        .description = words::commands::options::sentUsageNumbers::description,
                        .synonyms = phazite::splitSynonyms (words::commands::options::sentUsageNumbers::synonyms),
                        .perform = [this] { showSentUsage(); } });
    }

    // AI Control: an AI app the user chooses reaches Phazite's commands through its MCP server on this computer, off until the
    // user turns it on (services/AiControl.h, which follows the setting).
    registry.add ({ .id = "options.aiControl",
                    .name = words::commands::options::aiControl::name,
                    .category = categories::options,
                    .description = words::commands::options::aiControl::description,
                    .synonyms = phazite::splitSynonyms (words::commands::options::aiControl::synonyms),
                    .perform = [this] { services.settings.set (Settings::aiControl, ! services.settings.get (Settings::aiControl)); },
                    .isTicked = [this] { return services.settings.get (Settings::aiControl); } });

    // The notes and the chords in an audio clip, heard by a model on this computer (services/AudioToMidi.h). The model runs in the
    // background and the undo step comes once it is done, so the registry opens none. Not tools an AI is offered yet (AI
    // Control's app or the AI Assistant's model): each may ask for a download first, which only the user can agree to.
    registry.add ({ .id = "clip.convertToMidi",
                    .name = words::commands::clip::convertToMidi::name,
                    .category = categories::clip,
                    .description = words::commands::clip::convertToMidi::description,
                    .synonyms = phazite::splitSynonyms (words::commands::clip::convertToMidi::synonyms),
                    .perform = [this] { showConvertToMidi(); },
                    .isEnabled = [this] { return getClipToListenTo().has_value(); },
                    .changesLater = true });

    registry.add ({ .id = "clip.detectChords",
                    .name = words::commands::clip::detectChords::name,
                    .category = categories::clip,
                    .description = words::commands::clip::detectChords::description,
                    .synonyms = phazite::splitSynonyms (words::commands::clip::detectChords::synonyms),
                    .perform = [this] { detectChords(); },
                    .isEnabled = [this] { return getClipToListenTo().has_value(); },
                    .changesLater = true });

    registry.add ({ .id = "help.about",
                    .name = words::commands::help::about::name,
                    .category = categories::help,
                    .description = words::commands::help::about::description,
                    .synonyms = phazite::splitSynonyms (words::commands::help::about::synonyms),
                    .perform = [this] { showAbout(); } });
}

//==============================================================================
void MainWindow::showSettings (std::optional<ui::SettingsGroup> group)
{
    // In a card over the window, as VS Code's Settings in its modal editor (ui/components/ModalCard.h); asked again while it
    // shows, it goes to the group.
    if (settingsPanel != nullptr)
    {
        if (group.has_value())
            settingsPanel->showGroup (*group);

        return;
    }

    ui::SettingsPanel::Actions actions;
    actions.chooseKeymap = [this] (const juce::String& name) { setKeymap (name); };
    actions.setInterfaceScale = [this] (float scale) { setInterfaceScale (scale); };
    actions.aiControl = aiControl;
    actions.chatSetup = &services.chatSetup;
    actions.models = &services.models;
    actions.showModel = [this] (const juce::String& modelID) { showModel (modelID); };
    auto panel = std::make_unique<ui::SettingsPanel> (services.engineContext, commands, computerKeyboard, session.getContext(),
                                                      services.settings, std::move (actions));
    auto& shown = *panel;
    settingsPanel = panel.get();
    shell->showModal (std::move (panel), words::commands::options::settings::name, ui::Icon::settings);
    shown.showGroup (group.value_or (ui::SettingsPanel::audio));
}

void MainWindow::showWelcome (ui::WelcomePanel::Page page)
{
    if (welcomeWindow != nullptr)
    {
        if (welcomePanel != nullptr)
            welcomePanel->showPage (page);

        welcomeWindow->toFront (true);
        return;
    }

    auto* usageNumbers = services.usageNumbers.canAsk() ? &services.usageNumbers : nullptr; // with none, no page asks
    auto* panel = new ui::WelcomePanel (
        services.soundPacks, services.engineContext.getAudioDeviceManager(), commands.getKeymap().name,
        [this] (const juce::String& name) { setKeymap (name); },
        [safeThis = juce::Component::SafePointer<MainWindow> (this)] (const juce::String& commandID)
        {
            if (safeThis != nullptr)
                safeThis->commands.invoke (commandID);
        },
        [this] (const juce::String& commandID) { return ui::getCommandName (commands, commandID); },
        [this] { return services.engineContext.getAudioOutput().isBluetooth; }, usageNumbers);
    // More sound packs...: the window goes, and the catalogue's page shows the sound packs in this one.
    panel->getSoundPackPage().onMoreSoundPacks = [safeThis = juce::Component::SafePointer<MainWindow> (this)]
    {
        if (safeThis == nullptr)
            return;

        if (auto* window = safeThis->welcomeWindow.getComponent())
            window->exitModalState (0); // which deletes it

        safeThis->shell->showCatalogue (ui::CataloguePage::Show::soundPacks);
    };
    panel->setSize (600, 588);
    panel->showPage (page);
    welcomePanel = panel;
    welcomeWindow = launch (panel, ::phazite::text::ui::shell::welcome::labels::welcomeToPhazite);
}

void MainWindow::showAbout()
{
    if (aboutWindow != nullptr)
    {
        aboutWindow->toFront (true);
        return;
    }

    auto* panel = new ui::AboutPanel();
    aboutWindow = launch (panel, panel->getTitle());
}

void MainWindow::showSentUsage()
{
    if (sentUsageWindow != nullptr)
    {
        sentUsageWindow->toFront (true);
        return;
    }

    auto* panel = new ui::SentUsagePanel (services.usageNumbers);
    sentUsageWindow = launch (panel, panel->getTitle());
}

std::optional<UsageNumbers::Part> MainWindow::findPart (const juce::Component& component) const
{
    using Part = UsageNumbers::Part;

    if (const auto part = shell->findPart (component); part.has_value())
        return part;

    if (DeviceWindows::isInPluginWindow (component))
        return Part::pluginWindows;

    if (DeviceWindows::isInDeviceWindow (component))
        return Part::devices;

    // A dialog, or the Genre Guide's window; not a menu, which opens inside the window it is of.
    if (const auto* top = component.getTopLevelComponent(); top != this && dynamic_cast<const juce::TopLevelWindow*> (top) != nullptr)
        return Part::windows;

    return std::nullopt;
}

void MainWindow::showUpdates()
{
    // Asked: look again, unless a newer release was found already.
    if (! ui::isUpdateWaiting (services.updates))
        services.updates.check();

    if (updatesWindow != nullptr)
    {
        updatesWindow->toFront (true);
        return;
    }

    auto* panel = new ui::UpdatePanel (services.updates, [this] { installUpdate(); });
    updatesWindow = launch (panel, panel->getTitle());
}

void MainWindow::showModel (const juce::String& modelID, std::function<void()> onInstalled)
{
    auto* model = services.models.find (modelID);
    jassert (model != nullptr);

    if (model == nullptr)
        return;

    delete modelWindow.getComponent(); // another model's
    auto* panel = new ui::ModelPanel (*model);

    // Once it is there, its window goes, and what asked for it goes on.
    if (onInstalled != nullptr)
        panel->onInstalled = [this, goOn = std::move (onInstalled)]
        {
            if (auto* window = modelWindow.getComponent())
                window->exitModalState (0); // which deletes it

            goOn();
        };

    modelWindow = launch (panel, panel->getTitle());
}

std::optional<ClipID> MainWindow::getClipToListenTo() const
{
    const auto& context = session.getContext();
    const auto clips = context.getSongSelection().getClips();
    return clips.size() == 1 && getAudioClip (context, clips.front()).has_value() ? std::optional<ClipID> (clips.front()) : std::nullopt;
}

void MainWindow::showConvertToMidi()
{
    const auto clip = getClipToListenTo();

    if (! clip.has_value())
        return;

    delete audioToMidiWindow.getComponent(); // another clip's
    auto* panel =
        new ui::AudioToMidiPanel (getAudioClip (session.getContext(), *clip)->clip.name, getAudioToMidiOptions (services.settings),
                                  [this, id = *clip] (const AudioToMidiOptions& options)
                                  {
                                      keepAudioToMidiOptions (services.settings, options);
                                      listenTo (id, AudioToMidi::Wanted::midiClip, options.toFinding());
                                  });
    audioToMidiWindow = launch (panel, panel->getTitle());
}

void MainWindow::detectChords()
{
    // As the model hears notes by itself, without the bends, which chords have no use for.
    if (const auto clip = getClipToListenTo())
        listenTo (*clip, AudioToMidi::Wanted::chords, { .bends = false });
}

void MainWindow::listenTo (ClipID clip, AudioToMidi::Wanted wanted, const NoteFinding& finding)
{
    if (audioToMidi->isModelInstalled())
        audioToMidi->start (clip, wanted, finding);
    else
        showModel (basicPitchModel,
                   [this, clip, wanted, finding, project = session.getContext().getProjectNumber()]
                   {
                       // Another project's clip of the same ID isn't the one asked about.
                       if (session.getContext().getProjectNumber() == project)
                           audioToMidi->start (clip, wanted, finding);
                   });
}

void MainWindow::installUpdate()
{
    // As quitting does: the project's changes saved first, if the user wants. Then the installer, which waits for Phazite to
    // close before it installs, and opens it again (packaging/windows/Phazite.iss); then Phazite quits.
    session.closeThen (
        [safeThis = juce::Component::SafePointer<MainWindow> (this)] (bool closed)
        {
            if (safeThis == nullptr || ! closed)
                return;

            if (const auto started = safeThis->services.updates.startInstaller(); started.failed())
            {
                safeThis->tell (words::mainWindow::notices::couldntInstallUpdate, started.getErrorMessage(), true);
                return;
            }

            juce::JUCEApplication::quit();
        });
}

void MainWindow::showUpdateState()
{
    shell->getActivityBar().showUpdateBadge (ui::isUpdateWaiting (services.updates));

    // The menus and the command search name the update found, once it is found (not at every step of its download).
    if (const auto name = ui::getUpdateCommandName (services.updates); name != shownUpdateName)
    {
        shownUpdateName = name;
        commands.getCommandManager().commandStatusChanged();
    }
}

void MainWindow::showExport()
{
    if (exportWindow != nullptr)
    {
        exportWindow->toFront (true);
        return;
    }

    auto* project = session.getProject();

    if (project == nullptr)
        return;

    // The song goes into the project's Renders folder (or, while it is untitled, Documents/Phazite/Exports), named after
    // the project, unless the user chooses another file; its stems into a folder next to it.
    auto& song = project->getSong();
    const auto defaultFile = getFileIn (session.getExportFolder(), project->getFile().getFileNameWithoutExtension() + ".wav");
    juce::StringArray stemNames;

    for (const auto channel : getStemChannels (song))
        stemNames.add (getTrackName (song, channel));

    const auto range = getExportRange (song);
    const auto seconds = toSeconds (song, range.getEnd()) - toSeconds (song, range.getStart());

    // Or as a share link, where there is a sharing server.
    std::optional<ui::ExportPanel::Share> share;

    if (services.sharing.hasServer())
    {
        share.emplace (ui::ExportPanel::Share { .sharing = services.sharing,
                                                .title = project->getFile().getFileNameWithoutExtension(),
                                                .version = getNameOfVersion (session.getContext()),
                                                .describe = [&song] { return describeForLink (song); },
                                                .listName = ui::getCommandName (commands, "project.sharedSongs"),
                                                .links = services.songLinks.getLinks(),
                                                .onShared =
                                                    [this] (const SharedLink& link, const SharedSong& sent)
                                                {
                                                    services.songLinks.addMix (link, sent.stems);
                                                    sharedVersions.sent (link);
                                                },
                                                .takeVersion = [this] (const juce::String& mix, std::function<void (bool go)> then)
                                                { sharedVersions.take (mix, std::move (then)); },
                                                .keepsVersion = sharedVersions.canTake() });
    }

    auto* panel = new ui::ExportPanel (
        services.settings, defaultFile, seconds, stemNames,
        [&song] (const ExportSettings& settings, const juce::File& file, std::function<void (const ExportReport&)> onFinished)
        { return startExport (song, file, settings, std::move (onFinished)); }, std::move (share));
    panel->setSize (560, 660);

    // Its window closed while it exports (its close button: Escape asks first): the export stops, which a notice says, as the
    // window that would have said so has gone.
    panel->onClosedWhileExporting = [this] (ui::ExportPanel::Stopped stopped)
    {
        namespace said = words::mainWindow::notices;
        using Stopped = ui::ExportPanel::Stopped;
        tell (stopped == Stopped::files ? said::exportCancelled : said::sharingCancelled,
              stopped == Stopped::files  ? said::exportCancelledWhy
              : stopped == Stopped::song ? said::sharingCancelledWhy
                                         : said::mixCancelledWhy,
              false);
    };

    exportWindow = launch (panel, ::phazite::text::ui::shell::exportPanel::titles::exportText);
}

void MainWindow::showSharedSongs()
{
    if (sharedSongsWindow != nullptr)
    {
        sharedSongsWindow->toFront (true);
        return;
    }

    namespace menuWords = ::phazite::text::ui::input;
    auto* panel = new ui::SharedSongsPanel (services.sharing,
                                            menuWords::menuPath (menuWords::menus::file, ui::getCommandName (commands, "project.export")));
    sharedSongsWindow = launch (panel, panel->getTitle());
}

void MainWindow::showCleanUp()
{
    if (cleanUpWindow != nullptr)
    {
        cleanUpWindow->toFront (true);
        return;
    }

    auto* panel = new ui::CleanUpPanel (session.getContext());
    cleanUpWindow = launch (panel, panel->getTitle());
}

void MainWindow::closeCleanUp()
{
    if (auto* window = cleanUpWindow.getComponent())
        window->exitModalState (0); // which deletes it
}

void MainWindow::runProgress (std::unique_ptr<ProgressItem> item)
{
    // One at a time (the window is modal): another waits its turn, never replacing the one that shows, whose work would go
    // on unseen or, cancelled by its going, be lost (an import's copy, say).
    if (item == nullptr)
        return;

    if (progressWindow != nullptr)
    {
        progressWaiting.push_back (std::move (item));
        return;
    }

    auto* panel = new ui::ProgressPanel (std::move (item));
    panel->onCancelled = [safeThis = juce::Component::SafePointer<MainWindow> (this)]
    {
        juce::MessageManager::callAsync (
            [safeThis]
            {
                if (safeThis != nullptr)
                    safeThis->showNextProgress();
            });
    };
    panel->onHeldKey = [this] (const juce::KeyPress& key) { return shortcutKeys.keyPressed (key, nullptr); };
    panel->onHeldKeyState = [this] (bool isKeyDown) { shortcutKeys.keyStateChanged (isKeyDown, nullptr); };
    progressWindow = launch (panel, panel->getTitle(), { .escapeCloses = false }); // Cancel stops it, on purpose
}

void MainWindow::showNextProgress()
{
    if (progressWindow != nullptr || progressWaiting.empty())
        return;

    auto next = std::move (progressWaiting.front());
    progressWaiting.pop_front();
    runProgress (std::move (next));
}

void MainWindow::progressFinished (const ProgressItem* item, const juce::String& title, const juce::Result& result)
{
    // What it says, taken first: the title and the result may be the item's, which goes with its window.
    const auto shownTitle = title;
    const auto failed = result.failed();
    const auto error = result.getErrorMessage();

    // One waiting its turn ends where it waits; the one that shows, whose window goes, and the next shows; one that never
    // started (none) has nothing here to go.
    const auto waiting = std::find_if (progressWaiting.begin(), progressWaiting.end(),
                                       [item] (const std::unique_ptr<ProgressItem>& r) { return r.get() == item; });
    auto* shown = progressWindow != nullptr ? dynamic_cast<ui::ProgressPanel*> (progressWindow->getContentComponent()) : nullptr;

    if (waiting != progressWaiting.end())
    {
        auto ended = std::move (*waiting); // which is calling back: it lets go of itself last
        progressWaiting.erase (waiting);
        ended = nullptr;
    }
    else if (shown != nullptr && shown->shows (item))
    {
        delete progressWindow.getComponent(); // and the item, which is calling back: it lets go of itself last
        juce::MessageManager::callAsync (
            [safeThis = juce::Component::SafePointer<MainWindow> (this)]
            {
                if (safeThis != nullptr)
                    safeThis->showNextProgress();
            });
    }

    if (failed)
        tell (shownTitle, error, true);
}

void MainWindow::progressWrote (const juce::String& title, const juce::File& file)
{
    // Where it went, and the folder shown on asking.
    tell (title, words::mainWindow::notices::wrote (file.getFileName(), file.getParentDirectory().getFullPathName()), false,
          words::mainWindow::notices::showInFolder, [file] { file.revealToUser(); });
}

void MainWindow::tell (const juce::String& title, const juce::String& message, bool isProblem, const juce::String& actionName,
                       std::function<void()> action)
{
    if (shell != nullptr)
    {
        shell->getNotices().show (
            { .title = title, .text = message, .isProblem = isProblem, .actionName = actionName, .action = std::move (action) });
        return;
    }

    auto options = juce::MessageBoxOptions()
                       .withIconType (isProblem ? juce::MessageBoxIconType::WarningIcon : juce::MessageBoxIconType::InfoIcon)
                       .withTitle (title)
                       .withMessage (message)
                       .withAssociatedComponent (this);

    if (actionName.isNotEmpty())
        options = options.withButton (actionName, 1);

    juce::AlertWindow::showAsync (options.withButton (buttons::ok, 0),
                                  [then = std::move (action)] (int button)
                                  {
                                      if (button == 1 && then != nullptr)
                                          then();
                                  });
}

void MainWindow::showProgressions()
{
    if (progressionsWindow != nullptr)
    {
        progressionsWindow->toFront (true);
        return;
    }

    if (! session.getContext().hasProject())
        return;

    auto* panel = new ui::ProgressionsPanel (session.getContext(), *services.previewer);
    panel->setSize (640, 560);
    progressionsWindow = launch (panel, words::commands::chords::progressions::name, { .resizable = true });
}

void MainWindow::showProgressions (const juce::String& genre, const Progression& selected)
{
    showProgressions();

    if (progressionsWindow != nullptr)
    {
        if (auto* panel = dynamic_cast<ui::ProgressionsPanel*> (progressionsWindow->getContentComponent()))
        {
            panel->setFilter ({}, genre);
            panel->select (&selected);
        }
    }
}

SideWindowSurroundings MainWindow::getSideWindowSurroundings()
{
    return { .mainWindow = *this, .screens = getScreens(), .keys = pluginKeys, .createPeer = surroundings.createPeer };
}

void MainWindow::showGenreGuide()
{
    if (genreGuide == nullptr)
    {
        genreGuide = std::make_unique<SideWindow<ui::GenreGuidePanel>> (
            words::commands::section::genreGuide::name, getSideWindowSurroundings(), session.getContext(), *services.previewer);
        auto& panel = genreGuide->getPanel();
        panel.onUseSections = [this] (const Outline& outline) { commands.invoke (getOutlineCommandID (outline.id)); };
        panel.onUseProgression = [this] (const Progression& progression, const juce::String& genre)
        { showProgressions (genre, progression); };
    }

    genreGuide->show();
}

void MainWindow::stopSoundGenerator()
{
    if (soundGenerator != nullptr)
        soundGenerator->getPanel().stop();
}

void MainWindow::showSoundGenerator()
{
    if (soundGenerator == nullptr)
        soundGenerator = std::make_unique<SideWindow<ui::SoundGeneratorPanel>> (
            words::commands::sound::generator::name, getSideWindowSurroundings(), session.getContext(), services.soundGenerator,
            services.settings, *services.previewer);

    soundGenerator->show();
}

void MainWindow::showWelcomeOnFirstRun()
{
    if (services.settings.get (Settings::welcomeShown))
    {
        askForUsageNumbers();
        return;
    }

    services.settings.set (Settings::welcomeShown, true);

    // Once the window is on the screen.
    juce::MessageManager::callAsync (
        [safeThis = juce::Component::SafePointer<MainWindow> (this)]
        {
            if (safeThis != nullptr)
                safeThis->showWelcome (ui::WelcomePanel::comingFrom);
        });
}

void MainWindow::askForUsageNumbers()
{
    auto& numbers = services.usageNumbers;

    if (! numbers.canAsk() || numbers.wasAsked())
        return;

    // Once, and until it is closed: a question that goes by itself would never be answered.
    numbers.setAsked();
    namespace says = words::mainWindow::notices::askUsage;
    shell->getNotices().show ({ .title = says::title,
                                .text = says::message,
                                .actionName = says::choose,
                                .action = [this] { showWelcome (ui::WelcomePanel::usage); },
                                .lasts = [&numbers] { return ! numbers.wasAnswered(); } });
}

void MainWindow::askAboutCrash()
{
    const auto report = services.crashReports.getReport();

    if (report.isEmpty() || crashWindow != nullptr || ! session.getState().isIdle()
        || juce::Component::getCurrentlyModalComponent() != nullptr || juce::Component::isMouseButtonDownAnywhere())
        return;

    // It takes the keyboard: not from another program, nor out of a text field in the middle of a word.
    const auto isInFront = surroundings.isInFront != nullptr ? surroundings.isInFront() : ui::isAppInFront();

    if (! isInFront || ui::ComputerKeyboard::isTyping())
        return;

    // A key that was meant for something else mustn't answer it: a no deletes the report.
    auto* panel = new ui::CrashReportPanel (report);
    panel->onAnswer = [this] (bool send) { services.crashReports.answer (send); };
    crashWindow = launch (panel, panel->getTitle(), { .escapeCloses = false });
}

void MainWindow::dropCrashQuestion()
{
    if (auto* window = crashWindow.getComponent())
    {
        if (auto* panel = dynamic_cast<ui::CrashReportPanel*> (window->getContentComponent()))
            panel->onAnswer = nullptr;

        window->exitModalState (0); // which deletes it
    }
}

void MainWindow::tellOfCrashReport (const SharingServer::Outcome& outcome)
{
    namespace says = words::mainWindow::notices::crashReport;

    switch (outcome.kind)
    {
        case SharingServer::Outcome::Kind::done:
            tell (says::sent, says::thanks, false);
            break;

        // Kept, both: the server may be one from before it took any.
        case SharingServer::Outcome::Kind::later:
        case SharingServer::Outcome::Kind::gone:
            tell (says::waits, says::waitsWhy, false);
            break;

        case SharingServer::Outcome::Kind::refused:
            tell (says::refused, says::refusedWhy, false);
            break;
    }
}

void MainWindow::showPluginList()
{
    if (pluginListWindow != nullptr)
    {
        pluginListWindow->toFront (true);
        return;
    }

    auto& host = getPluginHost (services.engineContext);
    auto* list = new PluginList (host, services.settingsFile.get());

    // One scanning thread (JUCE's default here): the scanner has one helper, which scans a file at a time.
    list->setNumberOfThreadsForScanning (1);
    list->setSize (800, 600);
    pluginListWindow = launch (list, words::mainWindow::windows::plugins, { .resizable = true });

    // Start a VST3 scan, as the list's "Options... > Scan for new or updated VST3 plug-ins" would, in the folders it keeps
    // and the catalogue's plug-ins' folder.
    for (auto* format : host.getFormats().getFormats())
    {
        if (format->getName() == "VST3")
        {
            if (services.settingsFile != nullptr)
                keepScanFolder (*services.settingsFile, *format, services.pluginInstalls.getFolder());

            list->scanFor (*format);
        }
    }
}

void keepScanFolder (juce::PropertiesFile& settingsFile, juce::AudioPluginFormat& format, const juce::File& folder)
{
    auto path = juce::PluginListComponent::getLastSearchPath (settingsFile, format);

    if (path.addIfNotAlreadyThere (folder))
        juce::PluginListComponent::setLastSearchPath (settingsFile, format, path);
}

void MainWindow::changeListenerCallback (juce::ChangeBroadcaster* source)
{
    if (source == &services.updates)
    {
        showUpdateState();
        return;
    }

    // Keys changed, in the shortcuts editor or with another keymap: keep them, and update the
    // tooltips and hints that show them.
    ui::saveKeySettings (commands, services.settings);
    shell->refreshShortcutTexts();
}

void MainWindow::setTheme (ui::ThemeMode newMode)
{
    followsSystemTheme = false;
    mode = newMode;
    applyTheme();
    services.settings.set (Settings::theme, toWord (themeWords, mode, Settings::theme.defaultValue));
    menuItemsChanged();
}

void MainWindow::setLook (ui::Look newLook)
{
    look = newLook;
    applyTheme();
    services.settings.set (Settings::look, toWord (lookWords, look, Settings::look.defaultValue));
    menuItemsChanged();
}

// A greyed control keeps its value, which comes back when what greys it goes: in high contrast the look chosen stays ticked,
// greyed, as the settings' Look row shows it.
bool MainWindow::isLookChosen (ui::Look chosen) const
{
    return look == chosen;
}

bool MainWindow::canChooseLookNow() const
{
    return ui::canChooseLook (mode);
}

bool MainWindow::isModeChosen (ui::ThemeMode chosen) const
{
    return ! followsSystemTheme && mode == chosen;
}

void MainWindow::followSystemTheme()
{
    followsSystemTheme = true;
    mode = juce::Desktop::getInstance().isDarkModeActive() ? ui::ThemeMode::dark : ui::ThemeMode::light;
    applyTheme();
    services.settings.set (Settings::theme, juce::String (systemThemeName));
    menuItemsChanged();
}

void MainWindow::darkModeSettingChanged()
{
    if (followsSystemTheme)
    {
        mode = juce::Desktop::getInstance().isDarkModeActive() ? ui::ThemeMode::dark : ui::ThemeMode::light;
        applyTheme();
    }
}

void MainWindow::applyTheme()
{
    const auto oldSurface = lookAndFeel.getPalette().surface;
    lookAndFeel.setTheme (ui::getThemeFor (look, mode));
    const auto surface = lookAndFeel.getPalette().surface;
    setBackgroundColour (
        ui::getFrameColour (ui::getLook (lookAndFeel.getTheme()), lookAndFeel.getPalette())); // the window's frame, as the shell paints it

    // This window (even before it is on the screen), and every other one: panels in their own windows, dialogs, whose
    // backgrounds were the old theme's surface as they opened, and tooltips.
    ui::refreshTheme (*this);
    auto& desktop = juce::Desktop::getInstance();

    for (int i = 0; i < desktop.getNumComponents(); ++i)
    {
        if (auto* window = desktop.getComponent (i); window != nullptr && window != this)
        {
            if (auto* dialog = dynamic_cast<juce::ResizableWindow*> (window);
                dialog != nullptr && dialog->getBackgroundColour() == oldSurface)
                dialog->setBackgroundColour (surface);

            ui::refreshTheme (*window);
        }
    }

    repaint();
}

void MainWindow::setHoverHelp (bool on)
{
    tipsInside = on ? std::make_unique<ui::Tooltips> (*this, true) : nullptr;
    tipsElsewhere = on ? std::make_unique<ui::Tooltips> (*this, false) : nullptr;

    services.settings.set (Settings::hoverHelp, on);
    menuItemsChanged();
}

void MainWindow::setInterfaceScale (float scale)
{
    scale = juce::jlimit (interfaceScales.front(), interfaceScales.back(), scale);
    juce::Desktop::getInstance().setGlobalScaleFactor (scale);
    services.settings.set (Settings::interfaceScale, scale);
}

void MainWindow::stepInterfaceScale (int direction)
{
    const auto current = juce::Desktop::getInstance().getGlobalScaleFactor();

    if (direction > 0)
    {
        for (const auto scale : interfaceScales)
            if (scale > current + 0.01f)
                return setInterfaceScale (scale);
    }
    else
    {
        for (auto it = interfaceScales.rbegin(); it != interfaceScales.rend(); ++it)
            if (*it < current - 0.01f)
                return setInterfaceScale (*it);
    }
}

void MainWindow::setKeymap (const juce::String& name)
{
    ui::switchKeymap (commands, name, services.settings);

    shell->refreshShortcutTexts();
    menuItemsChanged();
}

bool MainWindow::isFullScreenMode() const
{
    return juce::Desktop::getInstance().getKioskModeComponent() == this || onLinux.isFillingScreen();
}

void MainWindow::setFullScreenMode (bool on)
{
    // Over the whole screen, the taskbar too, or back where it was.
    if (! onLinux.setFillingScreen (on))
        juce::Desktop::getInstance().setKioskModeComponent (on ? this : nullptr, false);

    followFullScreen();
}

void MainWindow::followFullScreen()
{
    if (shell == nullptr)
        return;

    if (const auto fills = isFullScreenMode(); fills != std::exchange (fillsScreen, fills))
    {
        // The title bar stays, its menus and search with it, but not the window's buttons.
        if (! isUsingNativeTitleBar())
            shell->getTitleBar().setWindowActions (fills ? std::nullopt : std::optional (getWindowActions()));

        // Nor the logo, as VS Code hides its own there (none on macOS: ui/shell/TitleBar.h).
#if ! JUCE_MAC
        shell->getTitleBar().setLogoShown (! fills);
#endif
    }

    if (isUsingNativeTitleBar())
        return;

    // With Phazite's title bar the band along a restored window's sides that resizes it is inside the window: the panels keep
    // out of it, so that their scroll bars there can be dragged.
    const auto resizes = ! fillsScreen && ! isFullScreen();
    shell->setEdgeInset (resizes ? ui::Shell::edgeInset : 0);

    if (resizableBorder != nullptr)
        resizableBorder->setVisible (resizes);
}

void MainWindow::setRenderAhead (bool on)
{
    services.settings.set (Settings::renderAhead, on); // which the services set on the engine (AppServices::followRenderAhead())
}

void MainWindow::setSystemTitleBars (bool on)
{
    namespace says = words::mainWindow::notices::titleBars;
    services.settings.set (Settings::systemTitleBars, on);

    // Said while the windows open now wear the other, and so no longer than until it is set back.
    const auto isWaiting = [this] { return services.settings.get (Settings::systemTitleBars) == lookAndFeel.drawsTitleBars(); };
    auto& notices = shell->getNotices();

    if (isWaiting())
        notices.show ({ .title = says::title, .text = says::message, .lasts = isWaiting });
    else
        notices.closeThoseEnded();
}

void MainWindow::setStartupSound (bool on)
{
    services.settings.set (Settings::startupSound, on);

    // Turned on, it plays, so that what it turns on is heard.
    if (on)
        playStartupSound (*services.previewer);
}

void MainWindow::updateTitle()
{
    // The taskbar's name for the window; and in the title bar and the status bar, the project's name and whether it is saved.
    juce::String title (appName), name;
    auto unsaved = false;
    std::optional<juce::Time> lastAutosave;

    if (auto* project = session.getProject())
    {
        name = project->getFile().getFileNameWithoutExtension();
        unsaved = project->hasUnsavedChanges();
        lastAutosave = project->getLastAutosave();
        title = unsaved ? juce::String (words::mainWindow::title::unsaved (name)) : juce::String (words::mainWindow::title::saved (name));
    }

    if (getName() != title)
        setName (title);

    if (shell != nullptr)
        shell->showProject (name, unsaved, session.getProject() != nullptr && session.isUntitled(), lastAutosave,
                            session.hasAutosaveFailed());
}

//==============================================================================
juce::StringArray getMainMenuNames()
{
    // As in FL Studio, Live and Bitwig: no Track, Song or Transport menu. Their commands are in Add, Edit and
    // View, as well as on the top bar, the keys, the right-click menus and the command palette. And, as in VS Code, no
    // Options menu: the settings are in the menu of the gear at the activity bar's foot (ui/shell/ActivityBar.h).
    namespace menus = ::phazite::text::ui::input::menus;
    return juce::StringArray { juce::String (menus::file), juce::String (menus::edit), juce::String (menus::add),
                               juce::String (menus::view), juce::String (menus::help) };
}

juce::StringArray MainWindow::getMenuBarNames()
{
    return getMainMenuNames();
}

juce::PopupMenu MainWindow::getMenuForIndex (int menuIndex, const juce::String&)
{
    juce::PopupMenu menu;
    auto& commandManager = commands.getCommandManager();

    const auto addOne = [this, &commandManager] (juce::PopupMenu& m, const juce::String& id)
    {
        const auto commandID = commands.getCommandID (id);
        jassert (commandID != 0); // a command the menu names that the app doesn't have: renamed, or gone

        if (commandID != 0)
            m.addCommandItem (&commandManager, commandID);
    };

    const auto add = [addOne] (juce::PopupMenu& m, std::initializer_list<const char*> ids)
    {
        for (const auto* id : ids)
            addOne (m, id);
    };

    switch (menuIndex)
    {
        case 0: // File
        {
            add (menu, { "project.new", "project.open", "project.importDawProject" });

            juce::PopupMenu recentMenu;
            const auto recent = session.getRecentProjects();

            for (int i = 0; i < recent.size(); ++i)
                recentMenu.addItem (firstRecentItemID + i, recent[i].getFileNameWithoutExtension());

            menu.addSubMenu (submenus::openRecent, recentMenu, ! recent.isEmpty());
            menu.addSeparator();
            add (menu, { "project.save", "project.saveAs", "project.autoSave", "version.save" });
            menu.addSeparator();
            add (menu, { "mix.check", "project.export", "version.exportDawProject" });

            // The songs shared by links, and what listeners wrote about the one that is open.
            if (services.sharing.hasServer())
            {
                addOne (menu, "project.sharedSongs");
                juce::PopupMenu notesMenu;
                add (notesMenu, { "transport.previousListenerNote", "transport.nextListenerNote" });
                notesMenu.addSeparator();
                add (notesMenu, { "project.listenerNoteDone", "project.replyToListenerNote", "project.openListenerNoteVersion",
                                  "project.deleteListenerNote" });
                notesMenu.addSeparator();
                add (notesMenu, { "project.lookForListenerNotes", "project.allListenerNotesDone" });
                menu.addSubMenu (::phazite::text::ui::components::listenerNote::title, notesMenu);
            }

            menu.addSeparator();
            add (menu, { "project.cleanUpAudio" });
            menu.addSeparator();
            add (menu, { "app.quit" });
            break;
        }

        case 1: // Edit
        {
            add (menu, { "edit.undo", "edit.redo", "edit.undoOrRedo" });
            menu.addSeparator();
            add (menu, { "edit.cut", "edit.copy", "edit.paste" });
            menu.addSeparator();
            add (menu, { "edit.delete", "edit.duplicate", "edit.duplicateAsAlias", "edit.rename" });
            menu.addSeparator();
            add (menu, { "edit.selectAll", "edit.deselectAll" });
            menu.addSeparator();
            add (menu, { "edit.quantize", "clip.consolidate" });

            // The piano roll's edits, which act on the selected notes.
            juce::PopupMenu notes;
            add (notes, { "note.transposeUp", "note.transposeDown", "note.octaveUp", "note.octaveDown" });
            notes.addSeparator();
            add (notes, { "note.lengthen", "note.shorten", "note.legato", "note.chop" });
            notes.addSeparator();
            add (notes, { "note.quantizeSettings", "note.legatoSettings", "note.chopSettings", "note.transposeSettings" });
            menu.addSubMenu (submenus::notes, notes);

            // The selected tracks' edits, which their right-click menu has too.
            juce::PopupMenu tracks;
            add (tracks, { "track.color", "track.mute", "track.solo" });
            tracks.addSeparator();
            add (tracks, { "track.groupIntoFolder", "track.ungroup" });
            tracks.addSeparator();
            add (tracks, { "track.moveUp", "track.moveDown", "track.selectPrevious", "track.selectNext" });
            menu.addSubMenu (submenus::tracks, tracks);

            menu.addSeparator();
            add (menu, { "edit.insertTime", "edit.removeTime" });
            break;
        }

        case 2: // Add
        {
            add (menu, { "track.add", "track.addFolder" });
            menu.addSeparator();
            add (menu, { "section.add" });

            juce::PopupMenu outlines;

            for (const auto& outline : getBuiltInOutlines())
                addOne (outlines, getOutlineCommandID (outline.id));

            menu.addSubMenu (submenus::songOutline, outlines);
            add (menu, { "section.genreGuide" });

            // The chord lane's progressions, which put chords on it: the playlist shows it once the song has some. And a tempo
            // change where the playhead is, which shows the tempo lane, and a time signature from its bar on, which the rulers
            // show.
            menu.addSeparator();
            add (menu, { "chords.progressions", "transport.addTempoChange", "transport.addTimeSignatureChange" });

            // And new drum sounds, for a track or a pad.
            menu.addSeparator();
            add (menu, { "sound.generator" });
            break;
        }

        case 3: // View
        {
            // The panels, each shown or hidden, and the two views used most; the rest in a submenu each, every command as
            // it was (and in the command palette, on its keys and in the right-click menus).
            add (menu, { "view.toggleLeftPanel", "view.toggleSong", "view.toggleEditor", "view.toggleInspector" });
            add (menu, { "view.browser", "view.project", "view.versions", "view.assistant", "view.mixCheck" });

            // How the panels sit: one filling the window until the others are restored, one in a window of its own, or
            // a layout of them all.
            juce::PopupMenu panelsMenu;
            add (panelsMenu, { "view.maximizePanel" });
            panelsMenu.addSeparator();
            add (panelsMenu, { "view.maximizeLeftPanel", "view.maximizeSong", "view.maximizeEditor", "view.maximizeInspector" });
            panelsMenu.addSeparator();
            add (panelsMenu, { "view.detachLeftPanel", "view.detachInspector", "view.detachEditor" });
            panelsMenu.addSeparator();
            add (panelsMenu, { "view.layoutBeat", "view.layoutMix", "view.layoutFull" });
            menu.addSubMenu (submenus::panels, panelsMenu);
            add (menu, { "view.fullScreen" });
            menu.addSeparator();
            add (menu, { "view.pianoRoll", "view.mixer" });

            if (services.sharing.hasServer())
                addOne (menu, "view.listenerNotes");

            menu.addSeparator();

            juce::PopupMenu zoomMenu;
            add (zoomMenu, { "view.zoomIn", "view.zoomOut", "view.zoomToFit", "view.zoomToSelection", "view.zoomBack" });
            menu.addSubMenu (submenus::zoom, zoomMenu);

            // The playhead, how the view follows it and where playback loops: the song, unless something else is looped
            // on purpose.
            juce::PopupMenu playbackMenu;
            add (playbackMenu, { "transport.goToStart", "transport.goToEnd", "transport.previousSection", "transport.nextSection",
                                 "view.centreOnPlayhead" });
            playbackMenu.addSeparator();
            add (playbackMenu, { "view.followPlayback", "view.scrollContinuously" });
            playbackMenu.addSeparator();
            add (playbackMenu, { "transport.loop", "transport.loopSong", "transport.loopSelection", "section.loop" });
            menu.addSubMenu (submenus::playback, playbackMenu);

            juce::PopupMenu gridMenu;
            add (gridMenu, { "grid.snap" });
            gridMenu.addSeparator();
            add (gridMenu, { "grid.adaptive", "grid.finer", "grid.coarser", "grid.triplets" });
            menu.addSubMenu (submenus::grid, gridMenu);

            // The selected tracks' rows in the playlist.
            juce::PopupMenu tracksMenu;
            add (tracksMenu, { "track.taller", "track.shorter" });
            tracksMenu.addSeparator();
            add (tracksMenu, { "track.collapse", "track.collapseAll", "track.shrinkOthers", "track.pin" });
            menu.addSubMenu (submenus::tracks, tracksMenu);

            juce::PopupMenu sizeMenu;
            add (sizeMenu, { "view.interfaceLarger", "view.interfaceSmaller", "view.interfaceNormal" });
            menu.addSubMenu (submenus::interfaceSize, sizeMenu);
            break;
        }

        case 4: // Help: where to find things
            add (menu, { "view.commandPalette", "options.keyboardShortcuts", "view.hoverHelp", "help.guide" });

            {
                // The lessons, which the hint bar shows step by step (ui/shell/Lessons.h).
                juce::PopupMenu lessonsMenu;

                for (const auto& lesson : ui::Lessons::getAll())
                    addOne (lessonsMenu, "help.lesson." + juce::String (lesson.id)); // not user text: a command's ID

                lessonsMenu.addSeparator();
                addOne (lessonsMenu, "help.stopLesson");
                menu.addSubMenu (submenus::lessons, lessonsMenu);

                // Songs that show what Phazite does, each opening as a new project (song/project/ExampleSongs.h).
                juce::PopupMenu examplesMenu;

                for (const auto& song : getExampleSongs())
                    addOne (examplesMenu, "help.example." + juce::String (song.id)); // not user text: a command's ID

                menu.addSubMenu (submenus::exampleSongs, examplesMenu);
            }

            menu.addSeparator();
            add (menu, { "help.phaziteSounds", "help.welcome" });

            // As in VS Code's Help menu: the updates, then About.
            menu.addSeparator();
            add (menu, { "help.checkForUpdates", "help.about" });
            break;

        default:
            break;
    }

    return menu;
}

void MainWindow::menuItemSelected (int menuItemID, int)
{
    // The Open Recent submenu's items (the palette has "Open Recent Project" for them).
    if (const auto recent = session.getRecentProjects(); juce::isPositiveAndBelow (menuItemID - firstRecentItemID, recent.size()))
        session.openProject (recent[menuItemID - firstRecentItemID]);
}
} // namespace phazite
