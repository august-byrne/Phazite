// SPDX-License-Identifier: AGPL-3.0-or-later
#include "AppShell.h"
#include "CommandPalette.h"
#include "model/arrangement/AudioClipModel.h"
#include "model/base/Numbers.h"
#include "model/devices/SamplerInstrumentModel.h"
#include "model/mixer/MixerModel.h"
#include "model/presets/PresetModel.h"
#include "model/project/ProjectContents.h"
#include "model/versions/VersionsModel.h"
#include "player/devices/InstrumentLoads.h"
#include "ui/browser/CataloguePage.h"
#include "ui/browser/PluginPicker.h"
#include "ui/input/CommandUI.h"
#include "ui/input/LibraryDrag.h"
#include "ui/input/PresetPick.h"
#include "ui/theme/LookAndFeel.h"
#include "ui/theme/Materials.h"

#include <PhaziteText/model-commands.h>
#include <PhaziteText/ui-shell.h>

namespace phazite::ui
{
namespace words = ::phazite::text::ui::shell;
namespace categories = ::phazite::text::model::commands::categories;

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
                    ProjectContext& context, Settings& s, SoundPacks& packs, PluginInstalls& installs, Library& l, Previewer& p,
                    ChatSetup& chatSetup, ClipWaveformMaker* maker)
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
      browser (library, previewer, packs.getPhaziteSounds(), s, context),
      projectView (bridge, context),
      versionsView (bridge, context, s),
      assistantChat (chatSetup, bridge.getRegistry(), context),
      assistantView (bridge, assistantChat, chatSetup, context),
      mixCheckView (bridge, context, s),
      playlist (bridge, context, maker),
      inspector (bridge, context),
      pianoRoll (bridge, context),
      audioClipEditor (bridge, context, maker),
      mixer (bridge, context),
      devices (bridge, context),
      statusBar (engine, bridge, context),
      activityBar (bridge, context),
      guide (bridge, s, keyboard),
      lessons (bridge, context, s),
      leftDivider (words::appShell::dividers::left, true),
      inspectorDivider (words::appShell::dividers::inspector, true),
      editorDivider (words::appShell::dividers::editor, false),
      soundPacks (packs)
{
    setOpaque (true); // it fills itself, so what is behind it needn't repaint with it
    setTitle (words::appShell::titles::phazite);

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

    // A check of the mix, whoever started it (the File menu, a key, an AI), shows where its results will be.
    mixCheckView.onCheckStarted = [this] { layout.revealLeftView (LeftView::mixCheck); };
    mixCheckView.onShown = [this]
    {
        layout.revealView (View::playlist);
        playlist.centreOnPlayhead(); // which Show Me put at the problem's start
    };

    // A preset whose sound pack isn't here, picked any way, offers the pack in a card (ui/input/PresetPick.h).
    setPackOffer ([this] (const juce::String& pack, const juce::String& forName, std::function<void()> whenInstalled)
                  { return offerPack (pack, forName, std::move (whenInstalled)); },
                  [this] (const juce::String& pack)
                  {
                      const auto* known = soundPacks.find (pack);
                      return known != nullptr && ! known->isInstalled();
                  },
                  [this]
                  {
                      juce::StringArray waiting;

                      for (const auto& offer : packOffers)
                          waiting.add (offer.pack->getRelease().name);

                      return waiting;
                  });

    // The other packs, as each is installed or goes: the browser lists its folder and the library indexes it, and the open
    // project's samplers that name its instruments read them.
    browser.setPacks (&soundPacks); // a preset whose pack isn't installed shows a mark
    packsListener.onChange = [this] { packsChanged(); };

    for (int i = 1; i < soundPacks.size(); ++i)
    {
        packStates.push_back (soundPacks[i].getState());
        soundPacks[i].addChangeListener (&packsListener);
    }

    soundPacks.addListener (this); // the packs added later, as the catalogue's list grows

    // A pack the open project's samplers play isn't removed (model/project/ProjectContents.h: usesPack()).
    soundPacks.setInUse ([this] (const juce::String& pack) { return usesPack (projectContext, pack); });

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
    selectionListener.onChange = [this] { updateTabsShown(); };
    projectContext.getSongSelection().addChangeListener (&selectionListener);

    clipEditor.onEditorChanged = [this]
    {
        for (auto* area : layout.getAreas())
            area->refreshTabs();
    };

    // Enter or a double-click in the browser, and the plug-in picker.
    browser.onPlace = [this] (const LibraryItem& item, std::function<void()> whenPutLater)
    { return placeItem (item, std::move (whenPutLater)); };

    // A preset dropped from the browser and put once its pack is in, its drag long ended, is noted by the browser then.
    setPlacedLaterListener ([this] (const juce::String& key) { browser.notePlacedLater (key); });
    playlist.onBrowserSoundPlaced = [this] (const juce::File& file) { browser.notePlaced (file); }; // once its clip is in
    browser.onShowSoundPack = [this] { commands.invoke ("help.phaziteSounds"); };
    browser.onGetMorePlugins = [this] { commands.invoke ("browser.getMore"); };
    browser.onGetMoreSoundPacks = [this] { showCatalogue (CataloguePage::Show::soundPacks); };
    devices.onChannelChanged = [this]
    {
        for (auto* area : layout.getAreas())
            area->refreshTrackTagSoon();
    };

    // Another device's editor shows, or none: its header in the tab row of the area that shows the Devices view.
    devices.onHeaderChanged = [this]
    {
        for (auto* area : layout.getAreas())
            if (area->getShownTab() == View::devices)
                area->refreshTools();
    };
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
    openingLabel.setText (words::appShell::labels::opening, juce::dontSendNotification);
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
    audioClipEditor.setScrollingContinuously (settings.get (Settings::scrollContinuously));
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
    setPackOffer ({});
    soundPacks.setInUse ({});

    // What the packs' offers started stops as the window goes, as their cards' Cancel would stop it.
    if (auto* card = getPackCard())
        card->stopOwnWork();

    for (const auto& offer : packOffers)
        if (offer.ownWork != 0 && offer.pack->getWorkNumber() == offer.ownWork)
            offer.pack->cancel(); // nothing once it has ended
    setPlacedLaterListener ({});

    soundPacks.removeListener (this);

    for (size_t i = 0; i < packStates.size(); ++i)
        soundPacks[(int) i + 1].removeChangeListener (&packsListener);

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
    updateTabsShown(); // another project's selection
    openingLabel.setVisible (! projectContext.hasProject());
    previewer.stop(); // which may be in time with the project that closes

    // A menu's choices name the items of the project that was open, and the new one's can have the same IDs.
    juce::PopupMenu::dismissAllActiveMenus();
}

void AppShell::songChanged (const SongChanges& changes)
{
    if (! changes.tracks && ! changes.clips && ! changes.devices)
        return;

    // The lower panel's track another with the selection as it was (an Undo or a Redo of a track, a device moved to another
    // channel): the tabs follow it, and the track named after them. Not at each value of a fader dragged, which leaves it as
    // it was. The track named after the tabs renamed or recoloured, or a clip moved to another track: that track alone.
    if (getTabsToFollow() != tabsFollowed)
    {
        ++tabUpdates.tabs;
        updateTabsShown();
    }
    else if (changes.clips || (changes.tracks && tabsFollowed.first.has_value() && changes.changedTracks.mayInclude (*tabsFollowed.first)))
    {
        ++tabUpdates.tags;

        for (auto* area : layout.getAreas())
            area->refreshTrackTagSoon();
    }
}

std::pair<std::optional<TrackID>, bool> AppShell::getTabsToFollow() const
{
    return { getShownChannel (projectContext), clipEditorApplies (projectContext) };
}

void AppShell::updateTabsShown()
{
    tabsFollowed = getTabsToFollow();
    layout.updateTabsShown();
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

PresetPick AppShell::placeItem (const LibraryItem& item, std::function<void()> whenPutLater)
{
    if (! projectContext.hasProject())
        return PresetPick::refused;

    const auto putIf = [] (bool put) { return put ? PresetPick::put : PresetPick::refused; };

    // A device goes onto the selected track, and so does a preset (a track's makes a new track after it: loadPreset()); a
    // sound goes at the play start. With no track selected an instrument goes onto a new one (phazite::addDeviceTo()), and an
    // effect onto the track the lower panel shows, which a clip, its notes or a device that is selected chose
    // (getShownChannel()): on the master, unasked, it would change the whole song, and nothing would say so.
    const auto isEffect = item.device.has_value()
                              ? ! item.device->isInstrument
                              : item.preset.has_value() && item.preset->kind != PresetKind::track && ! item.preset->isInstrument;
    const auto tracks = projectContext.getSongSelection().getTracks();
    const auto track = ! tracks.empty() ? tracks.front() : isEffect ? getShownChannel (projectContext).value_or (TrackID()) : TrackID();

    if (item.device.has_value())
        return putIf (addDeviceTo (projectContext, track, *item.device));

    if (item.kind == LibraryItem::Kind::preset)
        return placePreset (projectContext, item.file, track, std::move (whenPutLater));

    // An SFZ instrument on a new track of its own, below the tracks, as the browser's other instruments go where no track
    // is selected (model/devices/SamplerInstrumentModel.h: addInstrumentTrack()).
    if (item.kind == LibraryItem::Kind::instrumentFile)
        return putIf (addInstrumentTrack (projectContext, item.file, {}).isValid());

    return putIf (playlist.placeFile (item.file));
}

void AppShell::setScrollingContinuously (bool on)
{
    settings.set (Settings::scrollContinuously, on);
    playlist.setScrollingContinuously (on);
    pianoRoll.setScrollingContinuously (on); // while it follows playback (View > Follow Playback)
    audioClipEditor.setScrollingContinuously (on);
}

std::optional<UsageNumbers::Part> AppShell::findPart (const juce::Component& component) const
{
    using Part = UsageNumbers::Part;
    const std::pair<const juce::Component*, Part> parts[] {
        { &titleBar, Part::topBar },       { &topBar, Part::topBar },           { &activityBar, Part::topBar },
        { &statusBar, Part::topBar },      { &browser, Part::browser },         { &projectView, Part::project },
        { &versionsView, Part::versions }, { &assistantView, Part::assistant }, { &playlist, Part::playlist },
        { &inspector, Part::inspector },   { &pianoRoll, Part::pianoRoll },     { &audioClipEditor, Part::audioClipEditor },
        { &mixer, Part::mixer },           { &devices, Part::devices },         { modal.get(), Part::windows }
    };

    for (const auto* around = &component; around != nullptr; around = around->getParentComponent())
        for (const auto& [part, name] : parts)
            if (around == part)
                return name;

    return std::nullopt;
}

void AppShell::setListenerNotes (ListenerNotes* notes)
{
    listenerNotes = notes;
    playlist.setListenerNotes (notes);

    // Where the playlist can't be seen, another panel filling the window, say, it comes into sight.
    const auto showPlaylist = [this]
    {
        if (! playlist.isShowing())
            layout.revealView (View::playlist);
    };
    const auto goTo = [this, showPlaylist] (const ListenerNotes::Name& name)
    {
        if (listenerNotes->find (name) == nullptr)
            return; // it has gone since a notice told of it

        showPlaylist();
        playlist.goToListenerNote (name);
    };
    playlist.onNeedsSight = showPlaylist;
    playlist.onListenerNotesLooked = [this] (const juce::String& problem, int numNew) { showLookResult (problem, numNew); };
    playlist.onHeardVersionNotOpened = [this] (const juce::String& why)
    { notices.show ({ .title = words::appShell::listenerNotes::versionNotOpened, .text = why, .isProblem = true }); };
    playlist.onStemTrackPicked = [this] (TrackID track) { clipEditor.openClipAtPlayhead (track); };
    projectView.getListenerNotes().setNotes (notes);
    projectView.getListenerNotes().onPicked = goTo;

    if (notes != nullptr)
    {
        listenerNoteNotices = std::make_unique<ListenerNoteNotices> (notices, *notes);
        listenerNoteNotices->onPicked = goTo;
        listenerNoteNotices->isOpenInSight = [this] { return playlist.isShowing(); };

        auto& conversation = playlist.getListenerConversation();
        conversation.setWriter (settings.get (Settings::listenerReplyName));
        conversation.onWriterChanged = [this] (const juce::String& name) { settings.set (Settings::listenerReplyName, name); };
        conversation.onDraftLost = [this] (const juce::String& text) { listenerNoteNotices->tellLost (text); };
    }

    followListenerNotesSetting();
}

void AppShell::setListenerNotesShown (bool should)
{
    settings.set (Settings::showListenerNotes, should);
    followListenerNotesSetting();
}

void AppShell::followListenerNotesSetting()
{
    const auto shown = settings.get (Settings::showListenerNotes);
    playlist.setListenerNotesShown (shown);

    if (listenerNotes != nullptr)
        listenerNotes->setLooksByItself (shown);
}

void AppShell::showLookResult (const juce::String& problem, int numNew)
{
    namespace says = words::appShell::listenerNotes;

    if (problem.isNotEmpty())
        notices.show ({ .title = says::failed, .text = problem, .isProblem = true });
    else if (numNew == 0) // else what came is told of as whatever comes by itself
        notices.show ({ .title = says::none });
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
    // The window's frame, as VS Code's Modern UI's shell: behind the bars, and between the panels' cards (PanelCards). Its
    // ground, a plate (ui/theme/Materials.h), and under each card what a look draws there (its shadow on the ground); the
    // cards' rims are drawn over the panels (PanelCards::paint()). The cards are in this component's coordinates.
    const auto& p = getPalette (*this);
    const auto look = getLook (*this);
    drawPlate (g, look, p, { .kind = PlateKind::frame, .area = getLocalBounds().toFloat(), .fill = p.surface });

    // Where a look draws under a card outside it (Porcelain's shadow on the table), the cards' overlay repaints the whole shell
    // as they move (PanelCards::setCards()), this with it, as the overlay isn't opaque.
    for (const auto& card : cards.getCards())
        if (! card.isEmpty() && g.clipRegionIntersects (card.expanded (getPlateReach (look, p, PlateKind::panel))))
            drawPlate (g, look, p,
                       { .kind = PlateKind::panel, .area = card.toFloat(), .fill = p.surface, .radius = getPanelCorner (look) });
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

ModalCard& AppShell::showModal (std::unique_ptr<juce::Component> content, const juce::String& title, Icon icon, bool fitsContent)
{
    closeModal (true);

    // The keys held now go up under the card, which takes their releases: the notes they play end, the tools spring back.
    computerKeyboard.releaseAll();
    shortcutKeys.releaseHeldKeys();

    modal = std::make_unique<ModalCard> (
        std::move (content),
        ModalCard::Options { .title = title,
                             .icon = icon,
                             .titleBarHeight = drawsTitleBars (*this) ? Shell::titleBarHeight : 0, // the system's is above this
                             .fitsContent = fitsContent,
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
    showCatalogue (CataloguePage::Show::all);
}

void AppShell::showCatalogue (CataloguePage::Show shown)
{
    // Asked again while it shows, it shows what was asked for.
    if (modal != nullptr)
        if (auto* page = dynamic_cast<CataloguePage*> (&modal->getContent()))
        {
            page->setShown (shown);
            return;
        }

    auto page = std::make_unique<CataloguePage> (pluginInstalls, &soundPacks, getCommandName (commands, "options.scanPlugins"));
    page->setShown (shown);
    const auto title = page->getTitle();
    showModal (std::move (page), title, Icon::download);
}

bool AppShell::offerPack (const juce::String& packName, const juce::String& forName, std::function<void()> whenInstalled)
{
    auto* pack = soundPacks.find (packName);

    if (pack == nullptr)
        return false;

    // Asked again while an offer for the same pack is in line (its card shows, or it waits, or its pack is in and its puts
    // wait for their turn): this preset is put after those asked before it.
    for (auto& offer : packOffers)
    {
        if (offer.pack == pack)
        {
            if (whenInstalled != nullptr)
                offer.puts.push_back (std::move (whenInstalled));

            return true;
        }
    }

    if (pack->isInstalled())
        return false;

    PackOffer offer { .pack = pack, .forName = forName, .puts = {}, .number = ++packOffersMade };

    if (whenInstalled != nullptr)
        offer.puts.push_back (std::move (whenInstalled));

    packOffers.push_back (std::move (offer));

    // The first in line shows its card at once; another waits for the card before it.
    if (packOffers.size() == 1)
        showPackCard();

    return true;
}

void AppShell::showPackCard()
{
    const auto& offer = packOffers.front();
    auto card = std::make_unique<PackCard> (*offer.pack, offer.forName, offer.ownWork);
    card->onCancel = [this] { closeModal(); };

    // Once the pack is in: the card goes, then each preset is put, at the next turn of the message loop, outside the card's
    // own call; nothing if the card was closed meanwhile (Cancel pressed in that turn), whatever card shows by then.
    card->onInstalled = [safeThis = juce::Component::SafePointer<AppShell> (this), number = offer.number]
    {
        juce::MessageManager::callAsync (
            [safeThis, number]
            {
                if (safeThis != nullptr)
                    safeThis->packInstalled (number);
            });
    };

    const auto title = offer.pack->getRelease().name;
    const auto number = offer.number;
    showModal (std::move (card), title, Icon::download, true);
    packOfferShown = number;
}

void AppShell::packInstalled (int number)
{
    if (packOfferShown != number || packOffers.empty() || packOffers.front().number != number)
        return;

    const auto puts = std::move (packOffers.front().puts);
    packOffers.pop_front();
    packOfferShown = 0; // its card goes as it did its work: the offers after it stay in line
    dropModal();

    for (const auto& put : puts)
        put();

    // The next pack's card, once these are put.
    resumePackOffers();
}

void AppShell::resumePackOffers()
{
    // The first offer's card, unless another card shows; one of a pack installed meanwhile (while another card hid its own)
    // puts its presets at once, in the order asked.
    while (! packOffers.empty() && modal == nullptr && ! beingDeleted)
    {
        if (! packOffers.front().pack->isInstalled())
        {
            showPackCard();
            break;
        }

        const auto installedPuts = std::move (packOffers.front().puts);
        packOffers.pop_front();

        for (const auto& put : installedPuts)
            put();
    }
}

void AppShell::packsChanged()
{
    auto changed = false;

    for (size_t i = 0; i < packStates.size(); ++i) // those watched: the packs after Phazite Sounds
    {
        auto& was = packStates[i];
        auto& pack = soundPacks[(int) i + 1];

        if (const auto state = pack.getState(); was != state)
        {
            // A Remove refused (the open project plays it) changes nothing; an update in whose end the version before couldn't
            // go to the recycle bin installed the new one.
            using State = SoundPack::State;
            const auto installedOrGone = state == State::installed || (was == State::installed && state != State::failed)
                                         || (was == State::removing && state == State::notInstalled)
                                         || (was == State::installing && state == State::failed && pack.isInstalled());
            changed = changed || installedOrGone;

            // The open project's samplers that name its instruments, missing until now or gone now, read them again.
            if (installedOrGone)
                reloadPackInstruments (projectContext, pack.getRelease().name);

            was = state;
        }
    }

    if (changed)
        browser.packsChanged();
}

void AppShell::soundPackAdded (SoundPack& pack)
{
    packStates.push_back (pack.getState());
    pack.addChangeListener (&packsListener);
}

PackCard* AppShell::getPackCard() const
{
    return modal != nullptr ? dynamic_cast<PackCard*> (&modal->getContent()) : nullptr;
}

void AppShell::closeModal()
{
    closeModal (false);
}

void AppShell::closeModal (bool replaced)
{
    if (modal == nullptr)
        return;

    // A pack's card closed (Cancel, its Close or Escape) puts nothing it was asked for and stops the work it started. One
    // that another card replaces keeps its offer and the work it started, and shows again once that card closes: Cancel on
    // the card is the only way to drop what waits for the pack.
    if (packOfferShown != 0 && ! packOffers.empty())
    {
        auto* card = getPackCard();

        if (replaced)
        {
            packOffers.front().ownWork = card != nullptr ? card->getOwnWork() : 0;
        }
        else
        {
            if (card != nullptr)
                card->stopOwnWork();

            packOffers.pop_front();
        }
    }

    packOfferShown = 0;
    dropModal();

    if (! replaced)
        resumePackOffers();
}

void AppShell::dropModal()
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
        getHintBar().setAlert (words::appShell::texts::noAudioOutputNothing, [this] { commands.invoke ("options.audioSettings"); });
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
    const auto add = [&registry] (const char* id, text::Text name, text::Text description, juce::StringArray synonyms,
                                  std::function<void()> perform, std::function<bool()> isEnabled = {})
    {
        registry.add ({ .id = id,
                        .name = name,
                        .category = categories::view,
                        .description = description,
                        .synonyms = std::move (synonyms),
                        .perform = std::move (perform),
                        .isEnabled = std::move (isEnabled) });
    };

    add ("view.commandPalette", words::commands::view::commandPalette::name, words::commands::view::commandPalette::description,
         phazite::splitSynonyms (words::commands::view::commandPalette::synonyms), [this] { showCommandPalette(); });

    add (
        "view.menus", words::commands::view::menus::name, words::commands::view::menus::description,
        phazite::splitSynonyms (words::commands::view::menus::synonyms), [this] { titleBar.showMenus(); },
        [this] { return titleBar.hasMenus(); });

    add ("view.searchBrowser", words::commands::view::searchBrowser::name, words::commands::view::searchBrowser::description,
         phazite::splitSynonyms (words::commands::view::searchBrowser::synonyms),
         [this]
         {
             layout.revealBrowser();
             browser.focusSearch();
         });

    layout.addLeftViewCommands (registry);

    // The versions' quick inputs, as the Versions view's branch button and its menus open them, and Bounce Each Version, as
    // Save Version's menu shows it.
    registry.add ({ .id = "version.pickBranch",
                    .name = words::commands::version::pickBranch::name,
                    .category = categories::versions,
                    .description = words::commands::version::pickBranch::description,
                    .synonyms = phazite::splitSynonyms (words::commands::version::pickBranch::synonyms),
                    .perform = [this] { showBranchPicker (BranchPicker::Mode::pick); },
                    .isEnabled = [this] { return getCurrentBranch (projectContext).has_value(); } });

    registry.add ({ .id = "version.renameBranch",
                    .name = words::commands::version::renameBranch::name,
                    .category = categories::versions,
                    .description = words::commands::version::renameBranch::description,
                    .synonyms = phazite::splitSynonyms (words::commands::version::renameBranch::synonyms),
                    .perform = [this] { showBranchPicker (BranchPicker::Mode::rename); },
                    .isEnabled = [this] { return canRenameBranch (projectContext); } });

    registry.add ({ .id = "version.mergeBranch",
                    .name = words::commands::version::mergeBranch::name,
                    .category = categories::versions,
                    .description = words::commands::version::mergeBranch::description,
                    .synonyms = phazite::splitSynonyms (words::commands::version::mergeBranch::synonyms),
                    .perform = [this] { showBranchPicker (BranchPicker::Mode::merge); },
                    .isEnabled = [this] { return canMergeAnyBranch (projectContext); } });

    registry.add ({ .id = "version.deleteBranch",
                    .name = words::commands::version::deleteBranch::name,
                    .category = categories::versions,
                    .description = words::commands::version::deleteBranch::description,
                    .synonyms = phazite::splitSynonyms (words::commands::version::deleteBranch::synonyms),
                    .perform = [this] { showBranchPicker (BranchPicker::Mode::remove); },
                    .isEnabled = [this] { return canDeleteAnyBranch (projectContext); } });

    registry.add ({ .id = "version.recover",
                    .name = words::commands::version::recover::name,
                    .category = categories::versions,
                    .description = words::commands::version::recover::description,
                    .synonyms = phazite::splitSynonyms (words::commands::version::recover::synonyms),
                    .perform = [this] { showBranchPicker (BranchPicker::Mode::recover); },
                    .isEnabled = [this] { return canRecoverLostVersions (projectContext); } });

    registry.add ({ .id = "version.editMessage",
                    .name = words::commands::version::editMessage::name,
                    .category = categories::versions,
                    .description = words::commands::version::editMessage::description,
                    .synonyms = phazite::splitSynonyms (words::commands::version::editMessage::synonyms),
                    .perform = [this] { showBranchPicker (BranchPicker::Mode::message); },
                    .isEnabled = [this] { return canEditSelectedMessage (projectContext); } });

    registry.add ({ .id = "version.bounceEach",
                    .name = words::commands::version::bounceEach::name,
                    .category = categories::versions,
                    .description = words::commands::version::bounceEach::description,
                    .synonyms = phazite::splitSynonyms (words::commands::version::bounceEach::synonyms),
                    .perform = [this] { toggleBounceEachVersion(); },
                    .isTicked = [this] { return settings.get (Settings::versionBounce); } });

    registry.add ({ .id = "version.showAutomatic",
                    .name = words::commands::version::showAutomatic::name,
                    .category = categories::versions,
                    .description = words::commands::version::showAutomatic::description,
                    .synonyms = phazite::splitSynonyms (words::commands::version::showAutomatic::synonyms),
                    .perform = [this] { toggleShowAutomaticSaves(); },
                    .isTicked = [this] { return settings.get (Settings::versionShowAutomatic); } });

    registry.add ({ .id = "device.add",
                    .name = words::commands::device::add::name,
                    .category = categories::device,
                    .description = words::commands::device::add::description,
                    .synonyms = phazite::splitSynonyms (words::commands::device::add::synonyms),
                    .perform = [this] { showPluginPicker(); },
                    .isEnabled = [this] { return projectContext.hasProject(); } });

    // The list of time signatures for the song from the playhead's bar on, opened at the transport bar's.
    registry.add ({ .id = "transport.addTimeSignatureChange",
                    .name = words::commands::transport::addTimeSignatureChange::name,
                    .category = categories::transport,
                    .description = words::commands::transport::addTimeSignatureChange::description,
                    .synonyms = phazite::splitSynonyms (words::commands::transport::addTimeSignatureChange::synonyms),
                    .perform = [this] { topBar.showTimeSignaturesFromPlayhead(); },
                    .isEnabled = [this] { return projectContext.hasProject(); } });

    // The catalogue's free plug-ins, as the browser's row under Instruments and Effects opens it. Not among the commands a
    // key runs while the mouse is down or over a card (ui/input/InputGate.cpp): it shows a card, which would take the mouse
    // from a drag, or take the place of the card that shows.
    registry.add ({ .id = "browser.getMore",
                    .name = words::commands::browser::getMore::name,
                    .category = categories::browser,
                    .description = words::commands::browser::getMore::description,
                    .synonyms = phazite::splitSynonyms (words::commands::browser::getMore::synonyms),
                    .perform = [this] { showCatalogue(); } });

    browser.addCommands (registry); // saving presets, which the browser shows
    layout.addPanelCommands (registry, projectContext);

    registry.add ({ .id = "view.scrollContinuously",
                    .name = words::commands::view::scrollContinuously::name,
                    .category = categories::view,
                    .description = words::commands::view::scrollContinuously::description,
                    .synonyms = phazite::splitSynonyms (words::commands::view::scrollContinuously::synonyms),
                    .perform = [this] { setScrollingContinuously (! settings.get (Settings::scrollContinuously)); },
                    .isTicked = [this] { return settings.get (Settings::scrollContinuously); } });

    if (listenerNotes != nullptr)
        registry.add ({ .id = "view.listenerNotes",
                        .name = words::commands::view::listenerNotes::name,
                        .category = categories::view,
                        .description = words::commands::view::listenerNotes::description,
                        .synonyms = phazite::splitSynonyms (words::commands::view::listenerNotes::synonyms),
                        .perform = [this] { setListenerNotesShown (! settings.get (Settings::showListenerNotes)); },
                        .isTicked = [this] { return settings.get (Settings::showListenerNotes); } });

    layout.addPlaceCommands (registry);
    addTimelineCommands (registry, [this] { return getTimelineEditorInUse(); });
    playlist.addCommands (registry);

    // The note commands use the piano roll's grid, and Legato the gap its Legato... was given last.
    addNoteCommands (
        registry, projectContext, [this] (BeatPosition place) { return pianoRoll.getGridStepAt (place); },
        [this] { return pianoRoll.getLegatoGapBeats(); });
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
    assistantView.refreshTooltips();
    mixCheckView.refreshTooltips();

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
    return paletteKey.isEmpty() ? juce::String (words::appShell::searchHint::withoutKey)
                                : juce::String (words::appShell::searchHint::withKey (paletteKey));
}
} // namespace phazite::ui
