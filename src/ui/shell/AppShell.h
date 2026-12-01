// SPDX-License-Identifier: AGPL-3.0-or-later
// The main window's content: the title bar, the transport bar, the activity bar down the left edge and the left panel beside
// it (the browser, what the project holds, or the versions), two areas of views one over the other (by default the playlist
// and the mixer over the clip editor and the devices), the inspector and the status bar.
#pragma once

#include "ActivityBar.h"
#include "DeviceNotices.h"
#include "Guide.h"
#include "LessonCard.h"
#include "Lessons.h"
#include "Notices.h"
#include "PanelLayout.h"
#include "Panels.h"
#include "StatusBar.h"
#include "TitleBar.h"
#include "TopBar.h"
#include "ui/audioclip/AudioClipEditor.h"
#include "ui/browser/Browser.h"
#include "ui/components/ModalCard.h"
#include "ui/input/KeyDispatcher.h"
#include "ui/input/TextFieldRelease.h"
#include "ui/mixer/DevicesView.h"
#include "ui/mixer/Inspector.h"
#include "ui/mixer/MixerView.h"
#include "ui/pianoroll/PianoRoll.h"
#include "ui/playlist/ClipWaveform.h"
#include "ui/playlist/Playlist.h"
#include "ui/project/ProjectView.h"
#include "ui/theme/Icons.h"
#include "ui/versions/BranchPicker.h"
#include "ui/versions/VersionsView.h"

namespace phazite::ui
{
class AppShell : public juce::Component,
                 public juce::DragAndDropContainer, // a view's tab dragged from one area to the other (Panels.h)
                 private juce::FocusChangeListener,
                 private juce::ChangeListener,
                 private ProjectContext::Listener
{
public:
    // The commands, as menus and keys see them, the open project and the services (settings, Phazite Sounds, the library
    // and the previewer: app/AppServices.h) are the app's, and outlive this. Detached panels' windows take keys as the main
    // window does (ui/input/WindowKeys.h): the computer keyboard first, then the dispatcher's shortcuts. The window's gate on
    // input (ui/input/InputGate.h), the window's too, hears when a card shows here. The views show the project the context
    // has open, and none while it has none; the playlist and the audio clip editor show audio clips' waveforms made by a
    // maker (the window's: ui/playlist/ClipWaveform.h), which outlives this, and none without one.
    AppShell (EngineContext&, CommandBridge&, KeyDispatcher&, ComputerKeyboard&, InputGate&, ProjectContext&, Settings&, SoundPack&,
              Library&, Previewer&, ClipWaveformMaker* = nullptr);
    ~AppShell() override;

    // A panel (not the upper area of views) can move to a window of its own, for example on a second monitor. Closing that
    // window puts the panel back.
    void setDetached (Panel, bool);
    bool isDetached (Panel) const;
    juce::Component& getPanel (Panel); // docked here, or in its own window

    // Which panels show, which fills the window, and their sizes (PanelLayout.h); the settings keep them.
    const PanelLayout& getPanelLayout() const noexcept { return panels; }

    // The bars along the top and the bottom. The window gives the title bar its menus and its own buttons (Windows), and
    // asks it what its frame does where.
    TitleBar& getTitleBar() noexcept { return titleBar; }
    StatusBar& getStatusBar() noexcept { return statusBar; }
    ActivityBar& getActivityBar() noexcept { return activityBar; } // whose settings' icon the window marks for an update
    juce::Component::WindowControlKind getWindowControlAt (juce::Point<int>) const;

    // The open project's name, whether it is saved, when it was last autosaved and whether autosaves keep failing, which the
    // window knows: the title bar and the status bar show them.
    void showProject (const juce::String& name, bool unsavedChanges, bool neverSaved, std::optional<juce::Time> lastAutosave = {},
                      bool autosaveFailed = false);

    // What Phazite tells without asking, news or a problem, in a card over the bottom right corner (Notices.h).
    Notices& getNotices() noexcept { return notices; }

    // A card over the whole window, the title bar included (ui/components/ModalCard.h: the settings, as VS Code's modal
    // editor), in front of everything else here, which takes the window's clicks and keys until it closes: by its Close,
    // Escape, a press around it, or closeModal(). The keys it lets through run the few commands of the window the gate lets run
    // over it (InputGate.h), and the window's close key (Alt+F4) runs Quit (app.quit), as closing the window does. One at a
    // time: showing another closes the one that shows.
    ModalCard& showModal (std::unique_ptr<juce::Component> content, const juce::String& title, Icon);
    ModalCard* getModal() const noexcept { return modal.get(); }
    void closeModal();

    // How far the panels keep from the window's sides: the band there that resizes a restored window on Windows, whose
    // scroll bars it would take (app/MainWindow.h). The bars across the top and the bottom reach the sides.
    void setEdgeInset (int);

    // Swap from outside the Devices view (a drum sampler's pads in the device's own window, app/PluginWindow.h): the browser
    // tries its sounds on the pad (Browser::startSwap()), and shows.
    void startSwap (DeviceID, int pad);

    // Layouts arrange the panels; they don't hide features.
    enum class Layout
    {
        beat, // playlist and piano roll, browser open
        mix,  // a large mixer, inspector open
        full  // everything
    };

    void setLayout (Layout);
    void showCommandPalette();
    void showPluginPicker(); // F8

    // The branch picker (ui/versions/BranchPicker.h), where the command search is, as VS Code opens its pickers; and Bounce
    // Each Version, as the settings keep it, for the song open now too.
    void showBranchPicker (BranchPicker::Mode);
    void toggleBounceEachVersion();
    void toggleShowAutomaticSaves(); // the history's automatic saves shown or not, as the settings keep it

    // Adds the commands for panels, layouts and the palette (the "view." commands), the plug-in picker, the branch picker,
    // and saving presets, which the browser shows.
    void addCommands (CommandRegistry&);

    // Updates tooltips and hints that mention shortcuts, e.g. after the keymap changed.
    void refreshShortcutTexts();

    // For tests.
    HintBar& getHintBar() noexcept { return statusBar.getHintBar(); }
    bool showsOpening() const noexcept { return openingLabel.isVisible(); } // for tests
    Guide& getGuide() noexcept { return guide; }
    Lessons& getLessons() noexcept { return lessons; }
    LessonCard& getLessonCard() noexcept { return lessonCard; }
    DeviceNotices& getDeviceNotices() noexcept { return deviceNotices; }

    // The control a lesson's step names (Lessons::Step::target), if it shows: a component with that ID, the first found depth
    // first, or one inside another ("playlist/track.add").
    juce::Component* findLessonTarget (const juce::String& target);

    void paint (juce::Graphics&) override;
    void resized() override;

    // Where the keys go when what had them hides (a panel hidden with the keys in it): to the editor in use, or another view
    // that shows, as VS Code gives its editor the keys when its side bar hides; never to the first button of the title bar,
    // which would show its focus ring.
    std::unique_ptr<juce::ComponentTraverser> createKeyboardFocusTraverser() override;

private:
    // Its parts going, one by one (it outlives them all): the keys go nowhere in particular meanwhile.
    bool beingDeleted = false;

    EngineContext& engineContext;
    CommandBridge& commands;
    KeyDispatcher& shortcutKeys; // for the windows of detached panels
    ProjectContext& projectContext;
    Settings& settings;   // keeps the panels' layout
    Library& library;     // what the browser and the plug-in picker show
    Previewer& previewer; // the browser's
    ComputerKeyboard& computerKeyboard;
    InputGate& inputGate; // told while a card shows

    TitleBar titleBar;
    TopBar topBar;
    Browser browser;
    ProjectView projectView;
    VersionsView versionsView;

    // The left panel: the browser, the project's view or the versions, as the activity bar picks (PanelLayout::leftView). What
    // moves to a window of its own when the panel is detached, with whichever view it shows.
    struct LeftPanel : public juce::Component
    {
        LeftPanel (juce::Component& browserToShow, juce::Component& projectToShow, juce::Component& versionsToShow);
        void show (LeftView);
        void resized() override;

        juce::Component &browserView, &projectView, &versionsView;
    };

    LeftPanel leftPanel { browser, projectView, versionsView };
    Playlist playlist;
    Inspector inspector;
    PianoRoll pianoRoll;
    AudioClipEditor audioClipEditor;
    MixerView mixer;
    DevicesView devices;                                                      // the selected track's
    ClipEditorView clipEditor { projectContext, pianoRoll, audioClipEditor }; // the selected clip's
    ViewPlaces viewPlaces;                                                    // which views each area holds; the settings keep it
    ViewRow upperRow { Panel::song, { playlist, mixer, clipEditor, devices } };
    ViewRow lowerRow { Panel::editor, { playlist, mixer, clipEditor, devices } };
    StatusBar statusBar;
    ActivityBar activityBar; // down the window's left edge, always there
    Guide guide;             // the hint bar's next step for newcomers
    Lessons lessons;         // Help > Lessons, in the lesson card while one runs
    LessonCard lessonCard { lessons, [this] (const juce::String& target) { return findLessonTarget (target); } };
    DeviceNotices deviceNotices { engineContext.getAudioDeviceManager() }; // audio devices plugged in, over the lesson card
    Notices notices;                                                       // news and problems, over the devices' notices
    juce::Label openingLabel; // over the centre until a project is open: what the window shows as Phazite starts

    // The editor used last, which the time line's commands (zoom, grid, tools, nudge) act on.
    TimelineEditor* activeEditor = nullptr;

    PanelLayout panels;
    Panel panelInUse = Panel::song; // the one the keyboard focus was in last, which "Maximize the Panel in Use" maximizes
    int edgeInset = 0;              // setEdgeInset()

    // Holds the two areas of views, one over the other, and the divider between them, and lays them out when resized.
    struct Centre : public juce::Component
    {
        std::function<void()> onResize;
        void resized() override
        {
            if (onResize != nullptr)
                onResize();
        }
    };

    // Dragged, they size the panels beside them, which keep those sizes (PanelLayout), or close them, dragged far enough;
    // double-clicked, the panel is back at the size it starts at.
    PanelDivider leftDivider { "Left panel's edge", true }, inspectorDivider { "Inspector's edge", true },
        editorDivider { "Editor's edge", false };
    Centre centre;
    std::optional<Panel> dividerDragged; // the panel beside the divider being dragged, which stays while its panel is closed
    int sizeAtDragStart = 0;             // of that panel
    PanelLayout panelsAtDragStart;       // their sizes then, which a panel closed by the drag keeps for when it opens

    // In the lower panel's top right corner, as in VS Code's panel's: Maximize, a window of its own, and Hide; and the X at
    // the right end of the inspector's title, which hides it.
    PanelButtons editorButtons { commands, Panel::editor }, inspectorButtons { commands, Panel::inspector };

    // A press away from a text field gives the keys back to the window's shortcuts.
    TextFieldRelease textFieldRelease;

    // Over the panels, under the lesson's card: their corners and edges, each a card as VS Code's Modern UI's.
    PanelCards cards;

    struct PanelWindow;
    std::unique_ptr<PanelWindow> leftWindow, inspectorWindow, editorWindow; // null while docked

    void updateLayout(); // after the panels changed: lays them out, and keeps the layout in the settings
    void layOutCentre(); // the song's views over the editor dock
    void startDividerDrag (Panel);
    void dragDivider (Panel, int distance);
    void endDividerDrag();
    void resetPanelSize (Panel); // to the size it starts at: a double-click on its divider
    void togglePanel (Panel);
    void toggleMaximized (Panel);
    void maximizePanelInUse();            // or restores the panels
    void toggleMixer();                   // the mixer, or the playlist again if it shows beside it ("view.mixer")
    void showPlaylist();                  // the playlist, in place of the view beside it ("view.playlist")
    void setScrollingContinuously (bool); // in every editor that follows playback, kept in the settings

    // The editor the time line's commands act on: the one used last, while it shows; or one that shows, the playlist first.
    TimelineEditor* getTimelineEditorInUse();

    // The audio output in the status bar, and "No audio output" in its hint bar while none plays, which a click on it takes
    // to the audio settings (docs/archive/performance-audit.md, R3): the device failed to open, or went (unplugged, or Bluetooth
    // that disconnected).
    void updateAudioAlert();
    void changeListenerCallback (juce::ChangeBroadcaster*) override { updateAudioAlert(); } // the audio devices changed

    ViewArea& getAreaOf (ViewTab);              // the area that holds it
    bool takesRoom (Panel) const;               // PanelLayout::takesRoom(), and for the two areas, holding a view
    void showView (ViewTab);                    // in its area; in the lower panel, or the panel hidden if it shows it, as FL Studio's F7
    void revealView (ViewTab);                  // in its area, even if it shows already
    void focusView (ViewTab);                   // the keyboard to it, where it shows: what a command that shows a view does
    void moveView (View, ViewPlace, int index); // into that area (ViewPlaces::move()), where it shows
    void placeViewBeside (View, Panel row, bool left); // in an area of its own beside a row's (ViewPlaces::placeBeside())
    void revealMoved (View);                           // where it went
    void bringViewsBack (Panel row);                   // to a row without views, as it is shown: its own, as they start
    std::array<ViewArea*, 4> getAreas();               // the upper row's two, then the lower one's
    void resetViewPlaces();                            // every view back where it starts
    void placeViews();                                 // in the areas, as viewPlaces says
    void showSelectedDevice();                         // in the Devices view (the "device.show" command)
    void showLeftView (LeftView);                      // or hides the left panel if it shows it: an activity bar icon's click
    void revealLeftView (LeftView);                    // shows it, never hiding it: where a command's result shows
    void revealBrowser(); // the browser, in the left panel or its window, shown whatever showed there: never hidden
    void placePanelButtons();
    void updateCards();         // where the panels' cards are, after they moved
    void keepOverlaysInFront(); // the cards over the panels, the lesson's ring and card over them, the notices over all
    void placeNotices();        // the lesson card in the bottom right corner, the notices of devices plugged in over it
    void setActiveEditor (TimelineEditor*);
    bool placeItem (const LibraryItem&);                 // from the browser or the plug-in picker, onto the selected track
    juce::String getDefaultHint() const;                 // the guide's next step, or how to search for commands
    void globalFocusChanged (juce::Component*) override; // makes the editor that has the focus the active one
    void projectChanged() override;                      // stops a preview, which may be in time with the project
    void versionsChanged() override;                     // what the versions tell (an edit that started a branch), as a notice
    void midiLearnChanged() override;                    // a parameter learning, as a notice with its Cancel, and what was linked

    std::unique_ptr<PanelWindow>& getWindow (Panel); // a detachable panel's (not the song's views)

    std::unique_ptr<ModalCard> modal; // showModal(): last, so that it goes first
};
} // namespace phazite::ui
