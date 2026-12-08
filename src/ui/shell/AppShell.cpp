// SPDX-License-Identifier: AGPL-3.0-or-later
#include "AppShell.h"
#include "CommandPalette.h"
#include "model/arrangement/AudioClipModel.h"
#include "model/base/Numbers.h"
#include "model/devices/SamplerInstrumentModel.h"
#include "model/mixer/MixerModel.h"
#include "model/presets/PresetModel.h"
#include "model/versions/VersionsModel.h"
#include "ui/browser/CataloguePage.h"
#include "ui/browser/PluginPicker.h"
#include "ui/input/CommandUI.h"
#include "ui/theme/LookAndFeel.h"

namespace phazite::ui
{
namespace
{
    // A component with that ID that shows, depth first, inside within.
    juce::Component* findShowingChild (juce::Component& within, const juce::String& id)
    {
        for (auto* child : within.getChildren())
        {
            if (child->getComponentID() == id && child->isShowing())
                return child;

            if (auto* found = findShowingChild (*child, id))
                return found;
        }

        return nullptr;
    }

    // The same by a path ("playlist/track.add"), each part inside the one before it.
    juce::Component* findShowingWithID (juce::Component& within, const juce::String& path)
    {
        auto* found = &within;

        for (const auto& id : juce::StringArray::fromTokens (path, "/", {}))
            if (found = findShowingChild (*found, id); found == nullptr)
                return nullptr;

        return found;
    }
} // namespace

//==============================================================================
AppShell::AppShell (EngineContext& engine, CommandBridge& bridge, KeyDispatcher& keys, ComputerKeyboard& keyboard, InputGate& gate,
                    ProjectContext& context, Settings& s, SoundPack& pack, PluginInstalls& installs, Library& l, Previewer& p,
                    ClipWaveformMaker* maker)
    : engineContext (engine),
      commands (bridge),
      shortcutKeys (keys),
      projectContext (context),
      settings (s),
      pluginInstalls (installs),
      library (l),
      previewer (p),
      computerKeyboard (keyboard),
      inputGate (gate),
      titleBar (bridge),
      topBar (bridge, keyboard, context),
      browser (library, previewer, pack, s, context),
      projectView (bridge, context),
      versionsView (bridge, context, s),
      playlist (bridge, context, maker),
      inspector (bridge, context),
      pianoRoll (bridge, context),
      audioClipEditor (bridge, context, maker),
      mixer (bridge, context),
      devices (bridge, context),
      statusBar (engine, bridge, context),
      activityBar (bridge, context),
      guide (bridge, s, keyboard),
      lessons (bridge, context, s)
{
    setOpaque (true); // it fills itself, so what is behind it needn't repaint with it
    setTitle ("Phazite");

    // The guide's steps that no command does. The first note's step is saved after the notes played with it have gone out:
    // marking it writes the settings file.
    computerKeyboard.onNotePlayed = [this]
    {
        if (! guide.isDone (Guide::Step::playNotes))
            juce::MessageManager::callAsync (
                [shell = juce::Component::SafePointer<AppShell> (this)]
                {
                    if (shell != nullptr)
                        shell->guide.markDone (Guide::Step::playNotes);
                });
    };
    browser.onUsed = [this] (const LibraryItem&) { guide.markDone (Guide::Step::addSound); };
    getHintBar().setDefaultHint ([this] { return getDefaultHint(); });

    // The lesson that runs, in its card over the window's corner, with a ring around the control its step is about.
    lessons.onChange = [this]
    {
        lessonCard.update();
        keepOverlaysInFront();
    };

    // A step done while a view shows: here, or in a panel's own window.
    lessons.isShown = [this] (const juce::String& target)
    {
        if (findLessonTarget (target) != nullptr)
            return true;

        for (auto* window : layout.getPanelWindows())
            if (window != nullptr && findShowingWithID (*window, target) != nullptr)
                return true;

        return false;
    };

    // Double-clicking a clip opens it in its editor, a MIDI clip in the piano roll and an audio clip in the audio clip
    // editor, which then has the keys.
    playlist.onOpenClip = [this] (ClipID clip)
    {
        clipEditor.openClip (clip);
        layout.revealView (View::clipEditor);
        auto& editor = clipEditor.getEditor();
        editor.grabKeyboardFocus();
        setActiveEditor (&editor);
    };

    // A plain click on a track's header shows its devices, and one on a clip its editor, where the lower panel shows
    // already; and the tabs follow what the selection names.
    playlist.onTrackPicked = [this] { layout.followClick (View::devices, View::playlist); };
    playlist.onClipPicked = [this] { layout.followClick (View::clipEditor, View::playlist); };
    selectionListener.onChange = [this] { layout.updateTabsShown(); };
    projectContext.getSongSelection().addChangeListener (&selectionListener);

    clipEditor.onEditorChanged = [this]
    {
        for (auto* area : layout.getAreas())
            area->refreshTabs();
    };

    // Enter or a double-click in the browser, and the plug-in picker.
    browser.onPlace = [this] (const LibraryItem& item) { return placeItem (item); };
    playlist.onBrowserSoundPlaced = [this] (const juce::File& file) { browser.notePlaced (file); }; // once its clip is in
    browser.onShowSoundPack = [this] { commands.invoke ("help.phaziteSounds"); };
    browser.onGetMorePlugins = [this] { commands.invoke ("browser.getMore"); };
    devices.onShowPresets = [this] (DeviceID device, const juce::String& name, juce::Component& target)
    { browser.showDevicePresetMenu (device, name, target); };

    // Swap: a drum pad's Swap, or a device's in its Presets menu, tries the browser's sounds or presets in place; the browser
    // shows, with the keys.
    devices.onSwap = [this] (DeviceID device, int pad) { browser.startSwap (device, pad); };
    browser.onSwapStarted = [this] { layout.revealBrowser(); };

    for (auto* c : std::initializer_list<juce::Component*> { &titleBar, &topBar, &activityBar, &leftPanel, &leftDivider, &centre,
                                                             &inspectorDivider, &inspector, &inspectorButtons, &statusBar })
        addAndMakeVisible (c);

    for (auto* c : std::initializer_list<juce::Component*> { &upperRow, &editorDivider, &lowerRow, &editorButtons })
        centre.addAndMakeVisible (c);

    // Clicking in an editor makes it the one the time line's commands act on; so does the keyboard focus
    // moving into it.
    playlist.onUsed = [this] { setActiveEditor (&playlist); };
    pianoRoll.onUsed = [this] { setActiveEditor (&pianoRoll); };
    audioClipEditor.onUsed = [this] { setActiveEditor (&audioClipEditor); };
    setActiveEditor (&playlist);
    juce::Desktop::getInstance().addFocusChangeListener (this);
    projectContext.addListener (this);
    engineContext.addChangeListener (this);
    updateAudioAlert();

    // Until a project is open, as Phazite starts: the window shows at once, painted, while the project loads (docs/
    // performance-audit.md, R4).
    openingLabel.setText ("Opening...", juce::dontSendNotification);
    openingLabel.setJustificationType (juce::Justification::centred);
    openingLabel.setFont (juce::FontOptions (TextSize::heading));
    setThemeColour (openingLabel, juce::Label::backgroundColourId, &Palette::surface);
    setThemeColour (openingLabel, juce::Label::textColourId, &Palette::textMuted);
    addChildComponent (openingLabel);
    openingLabel.setVisible (! projectContext.hasProject());

    // Over the panels, their cards' corners and edges; over everything while a lesson runs: the ring around a step's
    // control, which clicks pass through, and the card.
    addAndMakeVisible (cards);
    addChildComponent (lessonCard.getRing());
    addChildComponent (lessonCard);

    // Over them all, the notices of audio devices plugged in, which offer to switch to them; and over those, what Phazite tells
    // without asking: a song exported, what went wrong.
    addChildComponent (deviceNotices);
    addChildComponent (notices);

    for (auto* column : std::initializer_list<std::function<void()>*> { &deviceNotices.onChange, &notices.onChange })
    {
        *column = [this]
        {
            placeNotices();
            keepOverlaysInFront();
        };
    }

    // How the editors follow playback, as it was left; the panels as they were left, or every panel, and the views where
    // they were left.
    playlist.setScrollingContinuously (settings.get (Settings::scrollContinuously));
    playlist.setHeaderWidth (roundToNearestInt (settings.get (Settings::playlistHeaderWidth)));
    playlist.onHeaderWidthChanged = [this] (int width) { settings.set (Settings::playlistHeaderWidth, (double) width); };
    pianoRoll.setScrollingContinuously (settings.get (Settings::scrollContinuously));
    pianoRoll.setVelocityLane (roundToNearestInt (settings.get (Settings::pianoRollVelocityHeight)),
                               settings.get (Settings::pianoRollVelocityFolded));
    pianoRoll.onVelocityLaneChanged = [this] (int height, bool folded)
    {
        settings.set (Settings::pianoRollVelocityHeight, (double) height);
        settings.set (Settings::pianoRollVelocityFolded, folded);
    };
    layout.restoreSaved();
}

AppShell::~AppShell()
{
    beingDeleted = true;

    if (modal != nullptr)
        inputGate.setCardShowing (false); // the card goes with this

    engineContext.removeChangeListener (this);
    projectContext.getSongSelection().removeChangeListener (&selectionListener);
    projectContext.removeListener (this);
    computerKeyboard.onNotePlayed = nullptr; // the keyboard is the main window's, and outlives this
    juce::Desktop::getInstance().removeFocusChangeListener (this);
}

void AppShell::globalFocusChanged (juce::Component* focused)
{
    // The panel in use, which "Maximize the Panel in Use" fills the window with.
    layout.focusMoved (focused);

    // Focus that moves elsewhere (to the mixer, say) leaves the last editor active.
    for (auto* c = focused; c != nullptr; c = c->getParentComponent())
    {
        if (auto* editor = dynamic_cast<TimelineEditor*> (c))
        {
            setActiveEditor (editor);
            return;
        }
    }
}

void AppShell::setActiveEditor (TimelineEditor* editor)
{
    activeEditor = editor;

    for (auto* each : std::initializer_list<TimelineEditor*> { &playlist, &pianoRoll, &audioClipEditor })
        each->setActive (each == editor);

    // Its tab shows it (a line in the accent colour along its foot).
    for (auto* area : layout.getAreas())
        area->markEditorInUse();
}

bool AppShell::viewApplies (View view) const
{
    return view != View::clipEditor || clipEditorApplies (projectContext);
}

void AppShell::projectChanged()
{
    layout.updateTabsShown(); // another project's selection
    openingLabel.setVisible (! projectContext.hasProject());
    previewer.stop(); // which may be in time with the project that closes

    // A menu's choices name the items of the project that was open, and the new one's can have the same IDs.
    juce::PopupMenu::dismissAllActiveMenus();
}

void AppShell::startSwap (DeviceID device, int pad)
{
    browser.startSwap (device, pad);
}

void AppShell::showCommandPalette()
{
    CommandPalette::show (commands, titleBar.getSearchBox());
}

void AppShell::showBranchPicker (BranchPicker::Mode mode)
{
    // A merge's lines show in the Versions view.
    if (mode == BranchPicker::Mode::merge)
        layout.revealLeftView (LeftView::versions);

    BranchPicker::show (commands, projectContext, titleBar.getSearchBox(), mode);
}

void AppShell::toggleBounceEachVersion()
{
    const auto bounces = ! settings.get (Settings::versionBounce);
    settings.set (Settings::versionBounce, bounces);
    setBounceWithVersion (projectContext, bounces);
}

void AppShell::toggleShowAutomaticSaves()
{
    settings.set (Settings::versionShowAutomatic, ! settings.get (Settings::versionShowAutomatic));
    versionsView.showAutomaticSavesChanged();
}

void AppShell::showPluginPicker()
{
    PluginPicker::show (library, titleBar.getSearchBox(),
                        [safeThis = juce::Component::SafePointer<AppShell> (this)] (const LibraryItem& item)
                        {
                            if (safeThis != nullptr)
                                safeThis->browser.place (item);
                        });
}

bool AppShell::placeItem (const LibraryItem& item)
{
    if (! projectContext.hasProject())
        return false;

    // A device goes onto the selected track (or a new one: phazite::addDeviceTo()), and so does a preset (a track's makes
    // a new track after it: loadPreset()); a sound goes at the play start.
    const auto tracks = projectContext.getSongSelection().getTracks();
    const auto track = tracks.empty() ? TrackID() : tracks.front();

    if (item.device.has_value())
        return addDeviceTo (projectContext, track, *item.device);

    if (item.kind == LibraryItem::Kind::preset)
        return loadPreset (projectContext, item.file, track);

    // An SFZ instrument on a new track of its own, below the tracks, as the browser's other instruments go where no track
    // is selected (model/devices/SamplerInstrumentModel.h: addInstrumentTrack()).
    if (item.kind == LibraryItem::Kind::instrumentFile)
        return addInstrumentTrack (projectContext, item.file, {}).isValid();

    return playlist.placeFile (item.file);
}

void AppShell::setScrollingContinuously (bool on)
{
    settings.set (Settings::scrollContinuously, on);
    playlist.setScrollingContinuously (on);
    pianoRoll.setScrollingContinuously (on); // while it follows playback (View > Follow Playback)
}

TimelineEditor* AppShell::getTimelineEditorInUse()
{
    // The editor used last, while it shows; or one that shows, the playlist first.
    if (activeEditor != nullptr && activeEditor->isActive() && activeEditor->isShowing())
        return activeEditor;

    if (! playlist.isShowing() && clipEditor.getEditor().isShowing())
        return &clipEditor.getEditor();

    return &playlist;
}

//==============================================================================
void AppShell::paint (juce::Graphics& g)
{
    // The window's frame, as VS Code's Modern UI's shell: behind the bars, and between the panels' cards (PanelCards).
    g.fillAll (getPalette (*this).surface);
}

void AppShell::keepOverlaysInFront()
{
    cards.toFront (false);
    lessonCard.getRing().toFront (false);
    lessonCard.toFront (false);
    deviceNotices.toFront (false);
    notices.toFront (false);

    if (modal != nullptr)
        modal->keepInFront(); // its backdrop too
}

ModalCard& AppShell::showModal (std::unique_ptr<juce::Component> content, const juce::String& title, Icon icon)
{
    closeModal();

    // The keys held now go up under the card, which takes their releases: the notes they play end, the tools spring back.
    computerKeyboard.releaseAll();
    shortcutKeys.releaseHeldKeys();

#if JUCE_WINDOWS
    const auto titleBarHeight = Shell::titleBarHeight; // Phazite's own title bar, which the card dims and keeps clear of
#else
    const auto titleBarHeight = 0; // the system draws it, above this
#endif

    modal = std::make_unique<ModalCard> (
        std::move (content),
        ModalCard::Options { .title = title,
                             .icon = icon,
                             .titleBarHeight = titleBarHeight,
                             .passKey = [this] (const juce::KeyPress& key) { return shortcutKeys.keyPressed (key, nullptr); },
                             .keysChanged = [this] (bool isKeyDown) { shortcutKeys.keyStateChanged (isKeyDown, nullptr); },
                             .onClose = [this] { closeModal(); },
                             .closeWindow = [this] { commands.invoke ("app.quit"); } }); // as closing the window
    // The keys it lets through run what runs over it.
    inputGate.setCardShowing (true);
    addAndMakeVisible (*modal); // it covers this, its backdrop behind it, as this is resized
    keepOverlaysInFront();
    modal->open();
    return *modal;
}

void AppShell::showCatalogue()
{
    // Asked again while it shows, it stays as it is.
    if (modal != nullptr && dynamic_cast<CataloguePage*> (&modal->getContent()) != nullptr)
        return;

    auto page = std::make_unique<CataloguePage> (pluginInstalls);
    const auto title = page->getTitle();
    showModal (std::move (page), title, Icon::download);
}

void AppShell::closeModal()
{
    if (modal == nullptr)
        return;

    // Called from the card's own Close, Escape or press: it goes as this returns.
    const auto closing = std::move (modal);
    closing->finish();
    removeChildComponent (closing.get());
    inputGate.setCardShowing (false);
}

void AppShell::placeNotices()
{
    // In the bottom right corner, over the panels and above the status bar, each as tall as its text: the lesson card at the
    // bottom, where it stays, and the notices over it, one over another (NoticeCard.h); the lesson's ring over the whole
    // window.
    lessonCard.getRing().setBounds (getLocalBounds());
    const auto width = NoticeCard::getWidthIn (getWidth() - 2 * edgeInset);
    const auto left = getWidth() - edgeInset - width;
    auto bottom = statusBar.getY();

    if (lessonCard.isVisible())
    {
        const auto height = lessonCard.getHeightFor (width);
        lessonCard.setBounds (left, bottom - height, width, height);
        bottom = lessonCard.getY() + 2 * NoticeCard::getMargin() - NoticeTint::gap;
    }

    const auto devicesHeight = deviceNotices.getHeightFor (width);
    deviceNotices.setBounds (left, bottom - devicesHeight, width, devicesHeight);

    if (devicesHeight > 0)
        bottom = deviceNotices.getY() + 2 * NoticeCard::getMargin() - NoticeTint::gap;

    const auto noticesHeight = notices.getHeightFor (width);
    notices.setBounds (left, bottom - noticesHeight, width, noticesHeight);
}

void AppShell::updateAudioAlert()
{
    const auto output = engineContext.getAudioOutput();
    statusBar.showAudioOutput (output);

    if (output.isOpen)
        getHintBar().setAlert ({}, nullptr);
    else
        getHintBar().setAlert ("No audio output: nothing can be heard. Click here to choose one in the audio settings.",
                               [this] { commands.invoke ("options.audioSettings"); });
}

void AppShell::showProject (const juce::String& name, bool unsavedChanges, bool neverSaved, std::optional<juce::Time> lastAutosave,
                            bool autosaveFailed)
{
    titleBar.setProjectName (name, unsavedChanges);
    statusBar.showSaveState (name.isEmpty()   ? StatusBar::SaveState::none
                             : neverSaved     ? StatusBar::SaveState::neverSaved
                             : unsavedChanges ? StatusBar::SaveState::unsaved
                                              : StatusBar::SaveState::saved,
                             lastAutosave, autosaveFailed);
}

void AppShell::setEdgeInset (int inset)
{
    if (inset == edgeInset)
        return;

    edgeInset = inset;
    resized();
    layout.layOutCentre();
}

juce::Component::WindowControlKind AppShell::getWindowControlAt (juce::Point<int> point) const
{
    // Under a modal card, the title bar is the card's backdrop, which a press closes: neither the caption nor its buttons.
    if (modal != nullptr)
        return juce::Component::WindowControlKind::client;

    return titleBar.getControlAt (point - titleBar.getPosition());
}

void AppShell::resized()
{
    auto area = getLocalBounds();
    titleBar.setBounds (area.removeFromTop (Shell::titleBarHeight));
    topBar.setBounds (area.removeFromTop (Shell::transportBarHeight));
    statusBar.setBounds (area.removeFromBottom (Shell::statusBarHeight));

    // The panels' cards, so far apart and from the window's sides, or the band along a restored window's sides that resizes
    // it, if that is wider.
    const auto sideMargin = juce::jmax (edgeInset, Shell::cardGap);
    area = area.withTrimmedTop (Shell::cardGap).withTrimmedBottom (Shell::cardGap).reduced (sideMargin, 0);

    // The activity bar down the left edge, whatever shows beside it; the left panel right beside it, in the same card; then
    // the panels as the layout has them.
    activityBar.setBounds (area.removeFromLeft (Shell::activityBarWidth));
    openingLabel.setBounds (area);
    layout.layOut (area);
    placeNotices();
}

std::unique_ptr<juce::ComponentTraverser> AppShell::createKeyboardFocusTraverser()
{
    struct Traverser : public juce::KeyboardFocusTraverser
    {
        explicit Traverser (AppShell& s)
            : shell (s)
        {
        }

        juce::Component* getDefaultComponent (juce::Component* parent) override
        {
            // (Not while the shell's parts are being deleted: a part deleted with the keys asks for this too.)
            if (parent == &shell && ! shell.beingDeleted)
                for (auto* view : std::initializer_list<juce::Component*> { shell.getTimelineEditorInUse(), &shell.playlist, &shell.mixer,
                                                                            &shell.clipEditor.getEditor(), &shell.devices })
                    if (view != nullptr && view->isShowing() && view->getWantsKeyboardFocus())
                        return view;

            return juce::KeyboardFocusTraverser::getDefaultComponent (parent);
        }

        AppShell& shell;
    };

    return std::make_unique<Traverser> (*this);
}

juce::Component* AppShell::findLessonTarget (const juce::String& target)
{
    return findShowingWithID (*this, target);
}

//==============================================================================
void AppShell::addCommands (CommandRegistry& registry)
{
    const auto add = [&registry] (const char* id, const char* name, const char* description, juce::StringArray synonyms,
                                  std::function<void()> perform, std::function<bool()> isEnabled = {})
    {
        registry.add ({ .id = id,
                        .name = name,
                        .category = "View",
                        .description = description,
                        .synonyms = std::move (synonyms),
                        .perform = std::move (perform),
                        .isEnabled = std::move (isEnabled) });
    };

    add ("view.commandPalette", "Search Commands", "Finds and runs any command by name.", { "palette", "find", "run" },
         [this] { showCommandPalette(); });

    add (
        "view.menus", "Open the Menus", "Opens the File menu in the title bar, for the arrow keys to move through the menus.",
        { "menu bar", "file menu", "alt" }, [this] { titleBar.showMenus(); }, [this] { return titleBar.hasMenus(); });

    add ("view.searchBrowser", "Search the Browser", "Shows the browser and puts the cursor in its search field.",
         { "find", "sounds", "samples", "plugins" },
         [this]
         {
             layout.revealBrowser();
             browser.focusSearch();
         });

    layout.addLeftViewCommands (registry);

    // The versions' quick inputs, as the Versions view's branch button, its menus and the status bar's branch open them, and
    // Bounce Each Version, as Save Version's menu shows it.
    registry.add (
        { .id = "version.pickBranch",
          .name = "Switch Branch...",
          .category = "Versions",
          .description = "Lists the project's branches to switch to, or creates a new one from the song as it is, named as you type.",
          .synonyms = { "branch", "checkout", "git checkout", "switch", "idea", "new branch" },
          .perform = [this] { showBranchPicker (BranchPicker::Mode::pick); },
          .isEnabled = [this] { return getCurrentBranch (projectContext).has_value(); } });

    registry.add ({ .id = "version.renameBranch",
                    .name = "Rename Branch...",
                    .category = "Versions",
                    .description = "Names the branch the song is on anew.",
                    .synonyms = { "branch", "name", "rename", "title" },
                    .perform = [this] { showBranchPicker (BranchPicker::Mode::rename); },
                    .isEnabled = [this] { return canRenameBranch (projectContext); } });

    registry.add ({ .id = "version.mergeBranch",
                    .name = "Merge Branch...",
                    .category = "Versions",
                    .description = "Lists the other branches, to merge one into the branch the song is on: what it changed shows in "
                                   "the Versions view first, to take into the song whole, as one undo step.",
                    .synonyms = { "merge", "combine", "join", "pull", "git merge", "branch" },
                    .perform = [this] { showBranchPicker (BranchPicker::Mode::merge); },
                    .isEnabled = [this] { return canMergeAnyBranch (projectContext); } });

    registry.add ({ .id = "version.deleteBranch",
                    .name = "Delete Branch...",
                    .category = "Versions",
                    .description = "Lists the other branches, to delete one, asking first when versions no other branch has, or "
                                   "changes left on it, would go with it.",
                    .synonyms = { "remove", "branch", "git branch -d", "clean up", "discard branch" },
                    .perform = [this] { showBranchPicker (BranchPicker::Mode::remove); },
                    .isEnabled = [this] { return canDeleteAnyBranch (projectContext); } });

    registry.add ({ .id = "version.recover",
                    .name = "Recover Lost Versions...",
                    .category = "Versions",
                    .description = "Lists the versions that left every branch in the last 30 days (undone, or on a branch "
                                   "deleted, with the changes left on it), and those Verify History found, to bring one back "
                                   "as a branch.",
                    .synonyms = { "lost", "dangling", "orphaned", "reflog", "find commits", "lost commits", "undelete", "restore branch" },
                    .perform = [this] { showBranchPicker (BranchPicker::Mode::recover); },
                    .isEnabled = [this] { return canRecoverLostVersions (projectContext); } });

    registry.add ({ .id = "version.editMessage",
                    .name = "Rename Version...",
                    .category = "Versions",
                    .description = "Names the version selected in the history anew, and its note: its first line the name, the "
                                   "lines after it the note. The version itself stays as it is.",
                    .synonyms = { "edit commit message", "rename commit", "reword", "amend", "name", "note", "label", "tag" },
                    .perform = [this] { showBranchPicker (BranchPicker::Mode::message); },
                    .isEnabled = [this] { return canEditSelectedMessage (projectContext); } });

    registry.add ({ .id = "version.bounceEach",
                    .name = "Bounce Each Version",
                    .category = "Versions",
                    .description = "Bounces the song to audio as each version is saved, so that it can be played later against the "
                                   "song.",
                    .synonyms = { "bounce", "render", "audio", "with a bounce", "mixdown" },
                    .perform = [this] { toggleBounceEachVersion(); },
                    .isTicked = [this] { return settings.get (Settings::versionBounce); } });

    registry.add ({ .id = "version.showAutomatic",
                    .name = "Show Automatic Saves",
                    .category = "Versions",
                    .description = "Lists the automatic saves in the history, between the versions: the song as it was at times "
                                   "while it had changes, kept without asking. Off, the history lists the versions alone.",
                    .synonyms = { "local history", "autosave", "auto save", "snapshots", "named versions only", "filter", "hide" },
                    .perform = [this] { toggleShowAutomaticSaves(); },
                    .isTicked = [this] { return settings.get (Settings::versionShowAutomatic); } });

    registry.add ({ .id = "device.add",
                    .name = "Add Instrument or Effect",
                    .category = "Device",
                    .description = "Finds an instrument or effect by name and adds it to the selected track, as FL Studio's plug-in "
                                   "picker does.",
                    .synonyms = { "plug-in picker", "plugin", "vst", "synth", "insert", "fx" },
                    .perform = [this] { showPluginPicker(); },
                    .isEnabled = [this] { return projectContext.hasProject(); } });

    // The catalogue's free plug-ins, as the browser's row under Instruments and Effects opens it. Not among the commands a
    // key runs while the mouse is down or over a card (ui/input/InputGate.cpp): it shows a card, which would take the mouse
    // from a drag, or take the place of the card that shows.
    registry.add ({ .id = "browser.getMore",
                    .name = "Get More Plug-ins...",
                    .category = "Browser",
                    .description = "Lists free plug-ins under open licences to install from their makers' releases on GitHub, each "
                                   "checked byte for byte, and removes or updates those installed.",
                    .synonyms = { "download plug-ins", "install plug-ins", "free plugins", "vst", "vst3", "catalogue", "catalog",
                                  "more instruments", "more effects", "synths" },
                    .perform = [this] { showCatalogue(); } });

    browser.addCommands (registry); // saving presets, which the browser shows
    layout.addPanelCommands (registry, projectContext);

    registry.add ({ .id = "view.scrollContinuously",
                    .name = "Scroll Continuously",
                    .category = "View",
                    .description = "While the song plays, keeps the playhead in the middle and scrolls the song under it, rather "
                                   "than turning the page at the edge.",
                    .synonyms = { "smooth scrolling", "stationary playhead", "centered playhead", "scroll in play", "follow" },
                    .perform = [this] { setScrollingContinuously (! settings.get (Settings::scrollContinuously)); },
                    .isTicked = [this] { return settings.get (Settings::scrollContinuously); } });

    layout.addPlaceCommands (registry);
    addTimelineCommands (registry, [this] { return getTimelineEditorInUse(); });
    playlist.addCommands (registry);

    // The note commands use the piano roll's grid, and Legato the gap its Legato... was given last.
    addNoteCommands (
        registry, projectContext, [this] { return pianoRoll.getGridStepInBeats(); }, [this] { return pianoRoll.getLegatoGapBeats(); });
    pianoRoll.addCommands (registry);
    guide.addCommands (registry);
    lessons.addCommands (registry);
    refreshShortcutTexts();
}

void AppShell::refreshShortcutTexts()
{
    titleBar.refreshTooltips();
    topBar.refreshTooltips();
    statusBar.refreshTooltips();
    activityBar.refreshTooltips();
    projectView.refreshTooltips();
    versionsView.refreshTooltips();
    for (auto* area : layout.getAreas())
        area->refreshTooltips (commands);

    editorButtons.refreshTooltips();
    inspectorButtons.refreshTooltips();
    playlist.refreshShortcutTexts();
    pianoRoll.refreshShortcutTexts();
    audioClipEditor.refreshShortcutTexts();
}

juce::String AppShell::getDefaultHint() const
{
    if (auto next = guide.getHint(); next.isNotEmpty() && ! lessons.isRunning()) // the lesson card says what to do then
        return next;

    const auto paletteKey = getKeyText (commands, "view.commandPalette");
    return paletteKey.isEmpty() ? juce::String ("Search for any command with \"Search commands\" at the top.")
                                : "Press " + paletteKey + " to search for any command.";
}
} // namespace phazite::ui
