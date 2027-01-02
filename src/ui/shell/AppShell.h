// SPDX-License-Identifier: AGPL-3.0-or-later
// The main window's content: the title bar, the transport bar, the activity bar down the left edge and the left panel beside
// it (the browser, what the project holds, the versions, or the AI Assistant), two areas of views one over the other (by
// default the playlist and the mixer over the clip editor and the devices), the inspector and the status bar.
#pragma once

#include "ActivityBar.h"
#include "AssistantView.h"
#include "DeviceNotices.h"
#include "Guide.h"
#include "LessonCard.h"
#include "Lessons.h"
#include "ListenerNoteNotices.h"
#include "Notices.h"
#include "PackCard.h"
#include "PanelLayout.h"
#include "Panels.h"
#include "ShellLayout.h"
#include "StatusBar.h"
#include "TitleBar.h"
#include "TopBar.h"
#include "services/AssistantChat.h"
#include "services/CatalogueInstalls.h"
#include "services/ChatSetup.h"
#include "services/UsageNumbers.h"
#include "song/base/IDs.h"
#include "ui/audioclip/AudioClipEditor.h"
#include "ui/browser/Browser.h"
#include "ui/browser/CataloguePage.h"
#include "ui/components/ModalCard.h"
#include "ui/input/DropScroll.h"
#include "ui/input/KeyDispatcher.h"
#include "ui/input/TextFieldRelease.h"
#include "ui/mixer/DevicesView.h"
#include "ui/mixer/Inspector.h"
#include "ui/mixer/MixCheckView.h"
#include "ui/mixer/MixerView.h"
#include "ui/pianoroll/PianoRoll.h"
#include "ui/playlist/ClipWaveform.h"
#include "ui/playlist/Playlist.h"
#include "ui/project/ProjectView.h"
#include "ui/theme/Icons.h"
#include "ui/versions/BranchPicker.h"
#include "ui/versions/VersionsView.h"

#include <deque>
#include <functional>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

namespace phazite::ui
{
class AppShell : public juce::Component,
                 public juce::DragAndDropContainer, // a view's tab dragged from one area to the other (Panels.h)
                 private juce::FocusChangeListener,
                 private juce::ChangeListener,
                 private ProjectContext::Listener,
                 private SoundPacks::Listener
{
public:
    // The commands, as menus and keys see them, the open project and the services (settings, Phazite Sounds, the catalogue's
    // installs, the library, the previewer and the AI Assistant's model: app/AppServices.h) are the app's, and outlive this.
    // Detached panels' windows take keys as the main window does (ui/input/WindowKeys.h): the computer keyboard first, then
    // the dispatcher's shortcuts. The window's gate on input (ui/input/InputGate.h), the window's too, hears when a card
    // shows here. The views show the project the context has open, and none while it has none; the playlist and the audio
    // clip editor show audio clips' waveforms made by a maker (the window's: ui/playlist/ClipWaveform.h), which outlives
    // this, and none without one.
    AppShell (EngineContext&, CommandBridge&, KeyDispatcher&, ComputerKeyboard&, InputGate&, ProjectContext&, Settings&, SoundPacks&,
              PluginInstalls&, Library&, Previewer&, ChatSetup&, ClipWaveformMaker* = nullptr);
    ~AppShell() override;

    // A panel (not the upper area of views) can move to a window of its own, for example on a second monitor. Closing that
    // window puts the panel back.
    void setDetached (Panel panel, bool detached) { layout.setDetached (panel, detached); }
    bool isDetached (Panel panel) const { return layout.isDetached (panel); }
    juce::Component& getPanel (Panel panel) { return layout.getPanel (panel); } // docked here, or in its own window

    // Which panels show, which fills the window, and their sizes (PanelLayout.h); the settings keep them (ShellLayout.h).
    const PanelLayout& getPanelLayout() const noexcept { return layout.getPanelLayout(); }

    // The bars along the top and the bottom. The window gives the title bar its menus and, where it is the window's own, the
    // window's buttons, and asks it what its frame does where.
    TitleBar& getTitleBar() noexcept { return titleBar; }
    TextFieldRelease& getTextFieldRelease() noexcept { return textFieldRelease; }
    StatusBar& getStatusBar() noexcept { return statusBar; }
    ActivityBar& getActivityBar() noexcept { return activityBar; } // whose settings' icon the window marks for an update
    juce::Component::WindowControlKind getWindowControlAt (juce::Point<int>) const;

    // The open project's name, whether it is saved, when it was last autosaved and whether autosaves keep failing, which the
    // window knows: the title bar and the status bar show them.
    void showProject (const juce::String& name, bool unsavedChanges, bool neverSaved, std::optional<juce::Time> lastAutosave = {},
                      bool autosaveFailed = false);

    // What Phazite tells without asking, news or a problem, in a card over the bottom right corner (Notices.h).
    Notices& getNotices() noexcept { return notices; }

    // What listeners wrote about the open project's song on its share links, which outlives this: shown above the playlist's
    // tracks and in the Project view, with its commands (addCommands(), before which this is called). Without a call, where
    // Phazite has no sharing server, nothing of that is here.
    void setListenerNotes (ListenerNotes*);

    // Which part of Phazite, as its usage numbers count them, a component of this one's is in, docked or in a window of its
    // own; none for what is in none, such as a divider, and what isn't this one's.
    std::optional<UsageNumbers::Part> findPart (const juce::Component&) const;

    // A card over the whole window, the title bar included (ui/components/ModalCard.h: the settings, as VS Code's modal
    // editor), in front of everything else here, which takes the window's clicks and keys until it closes: by its Close,
    // Escape, a press around it, or closeModal(). The keys it lets through run the few commands of the window the gate lets run
    // over it (InputGate.h), and the window's close key (Alt+F4) runs Quit (app.quit), as closing the window does. One at a
    // time: showing another closes the one that shows. One that asks a question is as big as its content (fitsContent).
    ModalCard& showModal (std::unique_ptr<juce::Component> content, const juce::String& title, Icon, bool fitsContent = false);
    ModalCard* getModal() const noexcept { return modal.get(); }
    void closeModal();

    // Shows the catalogue's page with what it lists chosen (Get More Sound Packs... shows the sound packs).
    void showCatalogue (CataloguePage::Show);

    // How far the panels keep from the window's sides: the band there that resizes a restored window with Phazite's title bar,
    // whose scroll bars it would take (app/MainWindow.h). The bars across the top and the bottom reach the sides.
    void setEdgeInset (int);

    // Swap from outside the Devices view (a drum sampler's pads in the device's own window, app/PluginWindow.h): the browser
    // tries its sounds on the pad (Browser::startSwap()), and shows.
    void startSwap (DeviceID, int pad);

    void showCommandPalette();
    void showPluginPicker(); // F8
    void showCatalogue();    // Get More Plug-ins and Sound Packs (ui/browser/CataloguePage.h), in the modal card, all of it

    // The card that offers the sound pack a preset needs (PackCard.h), as the window's offer for every way of picking a
    // preset (ui/input/PresetPick.h), and for a missing instrument's row in the Project view: its download's progress and
    // Cancel there; once the pack is installed, the card closes and whenInstalled puts the preset where it was asked, at the
    // next turn of the message loop, unless the card was closed meanwhile. Presets asked for while the card for their pack
    // shows (three dropped from Explorer at once), or once it is installed while those puts still wait for their turn, join
    // it: one card, and once the pack is in, each put in the order asked, each its own undo step. Presets of another pack
    // asked for meanwhile wait in line with their own puts: that pack's card shows once this one's puts have run or it was
    // cancelled, one pack's card at a time, in the order asked. Another card shown in its place (the settings) drops
    // nothing: the offers and the download or install the card started go on, and the pack's card shows again once that
    // card closes (closeModal()); its Cancel alone drops them. Whether it showed or waits: not for a pack none of the
    // packs is, nor one installed with nothing waiting for it (the preset then goes in as it is, its instrument missing,
    // which its load says). And the card that shows now, for tests; none for none.
    bool offerPack (const juce::String& pack, const juce::String& forName, std::function<void()> whenInstalled);
    PackCard* getPackCard() const;

    // The branch picker (ui/versions/BranchPicker.h), where the command search is, as VS Code opens its pickers; and Bounce
    // Each Version, as the settings keep it, for the song open now too.
    void showBranchPicker (BranchPicker::Mode);
    void toggleBounceEachVersion();
    void toggleShowAutomaticSaves(); // the history's automatic saves shown or not, as the settings keep it

    // Adds the commands for panels, layouts and the palette (the "view." commands, the layout's from ShellLayout), the plug-in
    // picker, the branch picker, and saving presets, which the browser shows, then the views' own.
    void addCommands (CommandRegistry&);

    // Updates tooltips and hints that mention shortcuts, e.g. after the keymap changed.
    void refreshShortcutTexts();

    // The AI Assistant's conversation, whose calls the window refuses while Phazite closes (AssistantChat::whyNoCalls).
    AssistantChat& getAssistantChat() noexcept { return assistantChat; }

    // For tests.
    HintBar& getHintBar() noexcept { return statusBar.getHintBar(); }
    bool showsOpening() const noexcept { return openingLabel.isVisible(); } // for tests
    Guide& getGuide() noexcept { return guide; }
    Lessons& getLessons() noexcept { return lessons; }
    LessonCard& getLessonCard() noexcept { return lessonCard; }
    DeviceNotices& getDeviceNotices() noexcept { return deviceNotices; }

    // How often the tabs were brought up to date as the song changed (the views' tabs and the track named after them), and
    // the track named after them read again alone, since it was made: for the speed gates (tests/PerformanceGateTests.cpp).
    struct TabUpdates
    {
        int tabs = 0, tags = 0;
    };

    TabUpdates getTabUpdates() const noexcept { return tabUpdates; }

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
    Settings& settings;             // keeps the panels' layout
    PluginInstalls& pluginInstalls; // what Get More Plug-ins installs
    Library& library;               // what the browser and the plug-in picker show
    Previewer& previewer;           // the browser's
    ComputerKeyboard& computerKeyboard;
    InputGate& inputGate; // told while a card shows

    TitleBar titleBar;
    TopBar topBar;
    Browser browser;
    ProjectView projectView;
    VersionsView versionsView;
    AssistantChat assistantChat;
    AssistantView assistantView;
    MixCheckView mixCheckView;

    // The left panel: one of its views, as the activity bar picks.
    LeftPanel leftPanel { browser, projectView, versionsView, assistantView, mixCheckView };
    Playlist playlist;
    Inspector inspector;
    PianoRoll pianoRoll;
    AudioClipEditor audioClipEditor;
    MixerView mixer;
    DevicesView devices;                                                      // the selected track's
    ClipEditorView clipEditor { projectContext, pianoRoll, audioClipEditor }; // the selected clip's
    ViewRow upperRow { Panel::song, { playlist, mixer, clipEditor, devices, projectContext } };
    ViewRow lowerRow { Panel::editor, { playlist, mixer, clipEditor, devices, projectContext } };
    StatusBar statusBar;
    ActivityBar activityBar; // down the window's left edge, always there
    Guide guide;             // the hint bar's next step for newcomers
    Lessons lessons;         // Help > Lessons, in the lesson card while one runs
    LessonCard lessonCard { lessons, [this] (const juce::String& target) { return findLessonTarget (target); } };
    DeviceNotices deviceNotices { engineContext.getAudioDeviceManager() }; // audio devices plugged in, over the lesson card
    Notices notices;                                                       // news and problems, over the devices' notices
    ProjectNotices projectNotices { notices, projectContext, commands };   // what the open project tells in them
    std::unique_ptr<ListenerNoteNotices> listenerNoteNotices;              // and what listeners write (setListenerNotes())
    juce::Label openingLabel; // over the centre until a project is open: what the window shows as Phazite starts

    // The editor used last, which the time line's commands (zoom, grid, tools, nudge) act on.
    TimelineEditor* activeEditor = nullptr;

    int edgeInset = 0; // setEdgeInset()

    // Dragged, they size the panels beside them, which keep those sizes (PanelLayout), or close them, dragged far enough;
    // double-clicked, the panel is back at the size it starts at.
    PanelDivider leftDivider, inspectorDivider, editorDivider;
    CentrePanel centre; // the two rows of views, one over the other

    // In the lower panel's top right corner, as in VS Code's panel's: Maximize, a window of its own, and Hide; and the X at
    // the right end of the inspector's title, which hides it.
    PanelButtons editorButtons { commands, Panel::editor }, inspectorButtons { commands, Panel::inspector };

    // A press away from a text field gives the keys back to the window's shortcuts.
    TextFieldRelease textFieldRelease;

    // What is held at an edge of a view that scrolls, to be dropped further on in it, scrolls it.
    juce::SharedResourcePointer<DropScroll> dropScroll;

    // Over the panels, under the lesson's card: their corners and edges, each a card as VS Code's Modern UI's.
    PanelCards cards;

    // Which panels show and where each view is, laid out; the panels' own windows.
    ShellLayout layout { { .shell = *this,
                           .titleBar = titleBar,
                           .activityBar = activityBar,
                           .leftPanel = leftPanel,
                           .inspector = inspector,
                           .centre = centre,
                           .upperRow = upperRow,
                           .lowerRow = lowerRow,
                           .leftDivider = leftDivider,
                           .inspectorDivider = inspectorDivider,
                           .editorDivider = editorDivider,
                           .editorButtons = editorButtons,
                           .inspectorButtons = inspectorButtons,
                           .cards = cards,
                           .playlist = playlist,
                           .mixer = mixer,
                           .clipEditor = clipEditor,
                           .devices = devices,
                           .onEditorFocused = [this] (TimelineEditor* editor) { setActiveEditor (editor); },
                           .keepOverlaysInFront = [this] { keepOverlaysInFront(); },
                           .viewApplies = [this] (View view) { return viewApplies (view); } },
                         commands,
                         settings,
                         shortcutKeys,
                         computerKeyboard };

    void setScrollingContinuously (bool); // in every editor that follows playback, kept in the settings

    ListenerNotes* listenerNotes = nullptr;                        // setListenerNotes()
    void setListenerNotesShown (bool);                             // in the settings, which this follows:
    void followListenerNotesSetting();                             // whether the playlist shows them, and Phazite looks for more by itself
    void showLookResult (const juce::String& problem, int numNew); // of a look for new ones that the user asked for, as a notice

    // The editor the time line's commands act on: the one used last, while it shows; or one that shows, the playlist first.
    TimelineEditor* getTimelineEditorInUse();

    // The audio output in the status bar, and "No audio output" in its hint bar while none plays, which a click on it takes
    // to the audio settings (docs/archive/performance-audit.md, R3): the device failed to open, or went (unplugged, or Bluetooth
    // that disconnected).
    void updateAudioAlert();
    void changeListenerCallback (juce::ChangeBroadcaster*) override { updateAudioAlert(); } // the audio devices changed

    // The views' tabs follow what is selected: the clip editor's shows only while the selection could have clips (the model's
    // clipEditorApplies()). The selection tells of each change; the song's changes only where the lower panel's track
    // (MixerModel.h: getShownChannel()), or whether the clip editor applies to it, is another than the tabs followed last.
    bool viewApplies (View) const;
    std::pair<std::optional<TrackID>, bool> getTabsToFollow() const;
    void updateTabsShown();
    std::pair<std::optional<TrackID>, bool> tabsFollowed {};
    TabUpdates tabUpdates;

    struct SelectionListener : public juce::ChangeListener
    {
        std::function<void()> onChange;
        void changeListenerCallback (juce::ChangeBroadcaster*) override { onChange(); }
    };

    SelectionListener selectionListener;

    void keepOverlaysInFront(); // the cards over the panels, the lesson's ring and card over them, the notices over all
    void placeNotices();        // the lesson card in the bottom right corner, the notices of devices plugged in over it
    void setActiveEditor (TimelineEditor*);
    // From the browser or the plug-in picker, onto the selected track (Browser::onPlace).
    PresetPick placeItem (const LibraryItem&, std::function<void()> whenPutLater);
    juce::String getDefaultHint() const;                 // the guide's next step, or how to search for commands
    void globalFocusChanged (juce::Component*) override; // makes the editor that has the focus the active one
    void projectChanged() override;                      // stops a preview, which may be in time with the project
    void songChanged (const SongChanges&) override;      // the track the lower panel names may be renamed, recoloured or gone

    SoundPacks& soundPacks;

    // The packs after Phazite Sounds (the Grand Piano's and the catalogue's, those added later too): once one is installed
    // or goes, the browser lists its place and the library its files, and the open project's samplers that name its
    // instruments read them again. Asked of the disk only as a pack's state changes, not at each message of its progress.
    SelectionListener packsListener;
    std::vector<SoundPack::State> packStates;
    void packsChanged();
    void soundPackAdded (SoundPack&) override;

    // The packs' offers, in the order asked, one for each pack: the first's card shows (packOfferShown: its number, 0 while
    // none shows, each offer's own, so that one closed meanwhile is never taken for the next), and each holds what it puts
    // once its pack is in, in the order asked. Another card shown over the first's hides it until that card closes, the
    // offers and the work its card started kept (ownWork: the number of the download or install its card started last,
    // SoundPack::getWorkNumber(), which a card shown again stops with Cancel only while that one goes on).
    struct PackOffer
    {
        SoundPack* pack = nullptr;
        juce::String forName {};
        std::vector<std::function<void()>> puts {};
        int number = 0;
        int ownWork = 0;
    };

    std::deque<PackOffer> packOffers;
    int packOfferShown = 0, packOffersMade = 0;
    void showPackCard();             // the first offer's
    void packInstalled (int offer);  // its card goes, its puts run, the next card shows
    void resumePackOffers();         // with no card showing: the puts of packs in, then the first waiting's card
    void closeModal (bool replaced); // replaced: by another card, which keeps the offers waiting for its close
    void dropModal();                // the card goes, the offers as they are

    std::unique_ptr<ModalCard> modal; // showModal(): last, so that it goes first
};
} // namespace phazite::ui
