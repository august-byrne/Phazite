// SPDX-License-Identifier: AGPL-3.0-or-later
// The browser (docs/design.md, section 11; roadmap step 1.5): favorites, recent items, the user's collections, Sounds
// (Phazite Sounds, or until they are downloaded a row that downloads them), the instruments and effects, each device's row
// opening to its presets (Phazite's and the user's as one), the user's track presets and own folders, in a tree as in FL
// Studio's browser, laid out as VS Code's Explorer under its title (its rows, chevrons, levels
// and their guides); or, while the search field has text, what search finds in all of them. Under the search, the filters
// (FilterBar.h): with any set, each place lists its sounds with their values as one list. Clicking a sound,
// or moving to it with the arrow keys, plays it (a loop in time with the song). Dragging an item puts it into the song:
// onto the playlist (a track, or empty space for a new one) or a mixer channel. So do Enter and a double-click: a sound
// onto the selected track at the play start, a device or a preset onto the selected track. A track dragged in from the
// playlist is saved as a preset (roadmap step 2.4), as are the selected device and track by their commands. While it swaps
// a drum pad's sound or a device's preset (Swap, song/devices/SwapModel.h), what it moves to plays in that place instead.
#pragma once

#include "FilterBar.h"
#include "SoundView.h"
#include "TreeState.h"
#include "player/engine/Preview.h"
#include "services/BrowserModel.h"
#include "song/commands/CommandRegistry.h"
#include "song/devices/SwapModel.h"
#include "song/mixer/MixerModel.h"
#include "song/project/ProjectContext.h"
#include "ui/components/Controls.h"
#include "ui/components/SightWatcher.h"
#include "ui/components/ViewTitle.h"
#include "ui/input/PresetPick.h"
#include "ui/theme/DesignTokens.h"
#include "ui/theme/Icons.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <map>
#include <optional>
#include <set>
#include <tuple>
#include <utility>
#include <vector>

namespace phazite::ui
{
class Browser : public juce::Component,
                public juce::DragAndDropContainer,
                public juce::DragAndDropTarget,
                private juce::TextEditor::Listener,
                private juce::ChangeListener,
                private juce::Timer
{
public:
    // The library's factory sounds are the sound pack's. Loops preview in time with the open project.
    Browser (Library&, Previewer&, SoundPack&, Settings&, const ProjectContext&);
    ~Browser() override;

    // Saving presets of the selected device and the selected track (song/presets/PresetModel.h), each in a dialog that
    // starts in its folder of the presets: "device.savePreset" and "track.savePreset". The registry's "browser.getMore"
    // names the row that opens Get More Plug-ins.
    void addCommands (CommandRegistry&);
    bool canSaveDevicePreset() const;
    bool canSaveTrackPreset() const;

    // Saves a preset of a track in the presets' Tracks folder, named after it (with a number if the name is taken), as a
    // track dropped here is, once the plug-ins that said they changed have given their states; shows it in Track Presets.
    void saveTrackPreset (TrackID);

    // A preset just saved (by the commands above, a device's Save Preset... or a track dropped here): indexed again, and
    // shown where it belongs, selected, once the index has it (BrowserModel::findHome()).
    void presetSaved (const juce::File&);

    // Another sound pack (the Grand Piano's) installed, updated or gone: a sound of it that plays stops, its files are
    // indexed again, and its place is listed or not, after Sounds.
    void packChanged (const SoundPack&);

    // The packs Phazite offers (the app's: services/SoundPack.h), by which a preset whose sound is in a pack not installed
    // shows a mark, and the pack and its size in its hint; none for no marks.
    void setPacks (const SoundPacks*);
    const SoundPack* findMissingPack (const LibraryItem&) const; // the pack a preset needs that isn't installed

    // A device's presets, as its Presets button in the Devices view shows them: Phazite's for it, by kind of sound, then
    // the user's; the one chosen loads into the device as one undo step (PresetModel.h: loadPresetInto()). And Save
    // Preset..., in a dialog that starts in its folder of the user's presets. A preset whose sound is in a pack not
    // installed offers the pack first (ui/input/PresetPick.h). getDevicePresetMenu() is the menu it shows (for tests).
    void showDevicePresetMenu (DeviceID, const juce::String& deviceName, juce::Component& target);
    juce::PopupMenu getDevicePresetMenu (DeviceID, const juce::String& deviceName);

    // A track dragged out of the playlist.
    bool isInterestedInDragSource (const SourceDetails&) override;
    void itemDragEnter (const SourceDetails&) override;
    void itemDragExit (const SourceDetails&) override;
    void itemDropped (const SourceDetails&) override;

    // Puts an item into the song (Enter, a double-click, or the plug-in picker): whether it went in, was offered its sound
    // pack first (a preset: ui/input/PresetPick.h; whenPutLater called if it goes in once the pack is in), or was refused.
    std::function<PresetPick (const LibraryItem&, std::function<void()> whenPutLater)> onPlace;

    // Shows the welcome window's Phazite Sounds page: after a download failed, or where Phazite can't download.
    std::function<void()> onShowSoundPack;

    // Opens Get More Plug-ins and Sound Packs (the command browser.getMore): its row, last under Instruments and Effects, clicked or entered.
    std::function<void()> onGetMorePlugins;

    // Opens the same page with the sound packs shown: its row, last under Sounds and in each sound pack's folder.
    std::function<void()> onGetMoreSoundPacks;

    // An item went into the song, placed or dropped there.
    std::function<void (const LibraryItem&)> onUsed;

    // Puts an item into the song with onPlace, and notes it as used, for the recent items, once it is in: a sound or a MIDI
    // file once its import has put it in the song, which reads it in the background (notePlaced(), from the playlist); a
    // preset offered its pack once the pack is in and it is put. Whether it went in or was offered its pack.
    bool place (const LibraryItem&);
    void notePlaced (const juce::File&);

    // An item dragged from here and dropped that went into the song only after its drag ended, by its key (a preset put once
    // its pack is in: ui/input/LibraryDrag.h, notePlacedLater()).
    void notePlacedLater (const juce::String& key);

    // Plays a sound or a MIDI file, unless previews are off; stops the preview for anything else. A click on an item plays
    // it, and stops it if it is a loop playing (togglePreview()).
    void preview (const LibraryItem&);
    void togglePreview (const LibraryItem&);

    // Puts the keyboard focus in the search field, with its text selected.
    void focusSearch();

    // Asks for a folder to add to the browser.
    void chooseFolderToAdd();

    // The filters (FilterBar.h), as the user sets them; and Clear, which takes away the search's words with them.
    void setFilters (const BrowserFilters&);
    const BrowserFilters& getFilters() const noexcept { return filters; }
    void clearFiltersAndSearch();

    // Swap (docs/design.md, section 11; song/devices/SwapModel.h): the sound on a drum sampler's pad, or with pad -1 the
    // preset of one of Phazite's own devices, tried in place as the browser moves to each, heard in the beat; Enter or Keep
    // keeps one as one undo step, Esc or Put Back puts the old one back, and starting another, or anything else that changes
    // the song, keeps what was tried. Meanwhile a strip over the search says what is swapped, previews stay silent, and
    // the tree shows what fits, from its top: a pad's sounds of its type ("Kick", by its sound's name), by the filters; or
    // the device's presets alone, as its row lists them (Phazite's and the user's as one), every folder of them open, so that
    // Down goes from one to the next, the filters hidden (presets have none of their values). Once it ends, the browser is as it was: its search, its
    // filters, its folders open, the row selected and how far it was scrolled. onSwapStarted shows the browser, which then has the keys. Asked again for what it swaps (its Swap
    // button clicked again), it keeps what is in its place.
    void startSwap (DeviceID, int pad = -1);
    bool isSwapping() const;
    void keepSwap();
    void putBackSwap();
    std::function<void()> onSwapStarted;

    void paint (juce::Graphics&) override;
    void resized() override;
    void lookAndFeelChanged() override;

    // For tests.
    juce::TreeView& getTree() noexcept;
    bool isTicking() const noexcept { return isTimerRunning(); } // only while it can be seen
    juce::TextEditor& getSearchField() noexcept { return searchField; }
    FilterBar& getFilterBar() noexcept { return filterBar; }
    std::optional<LibraryItem> getSelectedItem() const;
    const SoundView& getSoundView() const noexcept { return soundView; }
    void dragOperationEnded (const juce::DragAndDropTarget::SourceDetails&) override;
    const Swap* getSwap() const noexcept { return swap.get(); }
    juce::Component& getSwapStrip();

    // Whether rows the tree is to show are still to come from the library's thread: the newest text's search results, or the
    // places the newest filters leave (the tree shows what it showed meanwhile).
    bool isWaitingForRows() const noexcept { return searchPending || placesPending; }

    // Whether a folder of the tree is being read, its rows still to come (tests).
    bool isReadingFolders() const noexcept { return ! openingRows.empty(); }

    // Whether something is to be listed once the row the mouse holds is let go (tests).
    bool isHoldingBack() const noexcept { return heldBack.has_value(); }

    // How many rows the tree has made since the program started (the gates: a folder looked at again that hasn't changed
    // makes none). And its open folders looked at again, as when it takes the keys again or Phazite comes to the front.
    static juce::int64 countRowsMade() noexcept;
    int lookAgainAtOpenFolders (bool cameToFront); // how many it looked at again

    // A row's menu, as a right-click shows it: an item's (into the song, favorites, collections, its folder; a preset of the
    // user's: rename or delete it), or a place's (a collection's: rename or delete it). And the field that names a collection
    // or a preset, while it shows.
    juce::PopupMenu getItemMenu (const LibraryItem&, bool canRemoveFolder);
    juce::PopupMenu getPlaceMenu (const BrowserPlace&);
    juce::TextEditor* getNameField() noexcept;

    // A preset of the user's deleted, as its row's Delete Preset does once its question is answered Delete (the model's
    // deleteUserPreset(): to the recycle bin, with its folder of sounds); what goes wrong is shown.
    void deletePreset (const juce::File& preset);

    static constexpr int rowHeight = ListRow::height;

private:
    struct Node;
    struct ItemNode;
    struct PlaceNode;
    struct MessageNode;
    struct SoundPackNode;
    struct GetMoreNode;
    struct GetMoreSoundPacksNode;
    struct RootNode;
    struct Tree;
    struct TreeHover;
    struct SwapStrip;
    struct NameField;

    Library& library;
    Previewer& previewer;
    SoundPack& soundPack;
    Settings& settings;
    const ProjectContext& projectContext;
    const CommandRegistry* commandRegistry = nullptr; // addCommands()'s
    BrowserModel model;                               // what the tree shows
    SoundPackWatch soundPackWatch;                    // Phazite Sounds', which the tree lists

    ViewTitle title;
    SearchField searchField;
    FilterBar filterBar;
    BrowserFilters filters;
    std::optional<OpenRows> openUnfiltered; // the places' folders open before filters were set

    // The rows whose folders are being read (Node::openWith()): the listings' state, not the tree's, which the timer asks
    // ten times a second (Node::sayIfLate()) and the index's change lists anew.
    std::set<Node*> openingRows;

    // While the mouse holds a row, pressed or dragged, no rows are made anew, and none come or go above it: JUCE hears the
    // mouse through that row, so its drag would end with nothing dropped, and a press would drag what came in its place. What
    // is to be listed meanwhile (the index changed, the places the filters leave or the search's results came in, a place's
    // list changed, a folder above was read) is noted here, and listed by the timer once the row is let go (listHeldBack()).
    // JUCE workaround W98 (docs/juce-workarounds.md).
    struct HeldBack
    {
        bool index = false, places = false, search = false;
        std::set<BrowserPlace::Kind> kinds; // of the places refreshPlace() was asked for
        std::set<Node*> folders;            // with their rows to come (Node::setRows())
    };

    std::optional<HeldBack> heldBack;
    std::unique_ptr<Tree> tree;
    std::unique_ptr<RootNode> placesRoot, searchRoot;
    std::unique_ptr<RootNode> swapRoot;      // while a device's presets are swapped, they alone (makeSwapRoot())
    std::unique_ptr<RootNode> endedSwapRoot; // the last swap's, until the next starts (endSwap())

    // The swap open, the strip that shows it, and the search, the filters and the tree as they were before it (its folders
    // open, the row selected and how far it was scrolled); and which files it can try, by path, as the rows ask at every
    // paint (a preset is read to know).
    std::unique_ptr<Swap> swap;
    std::unique_ptr<SwapStrip> swapStrip;
    juce::String searchBeforeSwap;
    BrowserFilters filtersBeforeSwap;
    TreeState treeBeforeSwap;
    mutable std::map<juce::String, bool> triable;

    // The field that names a new collection, or renames one, over its row.
    std::unique_ptr<NameField> nameField;

    // The row under the pointer, whether the pointer is over the tree (its levels' guides show then, as VS Code's do), and
    // whether the keys moved the selection last (its outline shows then, not after a click, as in VS Code's Modern UI).
    std::unique_ptr<TreeHover> treeHover;
    int hoveredRow = -1; // its number in the tree
    bool pointerOverTree = false, keysMovedSelection = false;
    IconButton previewButton;
    Fader volumeFader;
    std::unique_ptr<juce::FileChooser> folderChooser, presetChooser;
    SoundView soundView;             // under the tree: the sound selected
    juce::Rectangle<int> statusArea; // under it: what plays
    bool wasPlaying = false;
    bool trackDropping = false; // a track dragged over it, to save as a preset

    // The row the click being handled selected, if it did: of that click alone, which the tree's state can't tell. It leans
    // on JUCE's tree selecting a row as the mouse is pressed and only then telling the row of the click (itemClicked()), an
    // order JUCE doesn't promise. JUCE workaround W68 (docs/juce-workarounds.md).
    const void* justSelected = nullptr;

    // Icons are drawn often, so each is read once for each color and size (in whole pixels) it is drawn in: one drawn at
    // two sizes in turn would have its lines made again at each (ui::drawIconWithin()).
    std::map<std::tuple<Icon, bool, juce::uint32, int>, std::unique_ptr<juce::Drawable>> icons;
    void drawIcon (juce::Graphics&, Icon, juce::Rectangle<float>, juce::Colour, bool filled = false);

    // The places at the top of the tree, as the filters leave them: with none set, at once; with some, listed in the
    // background (BrowserModel::startFilteredPlaces()), the tree showing the places it showed until the newest filters'
    // arrive, whole. What places the tree shows were listed for (none: the places without filters), and what each lists.
    const SoundPacks* packs = nullptr;
    mutable std::map<juce::String, bool> packsMissing; // by name, asked of the disk once until a pack changes

    void rebuildPlaces();
    void showPlaces (std::vector<BrowserPlace>);
    BrowserContents getPlaceContents (const BrowserPlace&) const;
    BrowserModel::FilteredPlaces listedPlaces;
    bool placesPending = false;
    void refreshPlace (BrowserPlace::Kind); // after what places of that kind list changed
    bool isRowHeld() const;
    bool movesRowHeld (const Node& folder) const; // with its own rows, as they come or go
    HeldBack* holdBack();                         // while a row is held, where to note what is to be listed; else none: it is listed now
    void listHeldBack();
    void saveSelectedDevicePreset();
    void saveSelectedTrackPreset();
    void choosePresetFile (const juce::String& folder, const juce::String& name, std::function<bool (const juce::File&)> save);
    void refreshDevices();                       // Instruments and Effects open: as many presets on each device's row as now
    void refreshOtherPresets();                  // Other Presets shown while it holds any, holding what no device's row lists
    juce::StringArray deviceFolders;             // the devices' presets' folders, as refreshOtherPresets() last saw them
    void reveal (const juce::File& preset);      // a preset where it shows (BrowserModel::findHome()): its rows opened, it selected
    void revealIn (const juce::File& preset);    // the rows opened down to it, each once its rows are in
    std::optional<juce::File> revealWhenIndexed; // a preset saved: once the index has it

    // The presets of the user's renamed (to the second) or deleted (to none) that the index hasn't caught up with: once it
    // has, the rows that showed them are listed again from it (relistMovedPresets()).
    std::vector<std::pair<juce::File, juce::File>> movedPresets;
    void relistMovedPresets();
    void addRows (juce::TreeViewItem& parent, const BrowserContents&);
    // The contents' lines, and where Scan for Plug-ins is while it has found none (said only once the command is registered).
    juce::StringArray getMessages (const BrowserContents&) const;
    void updateRows (juce::TreeViewItem& parent, const BrowserContents&); // in place: only what differs added, moved or taken away
    bool wasFocused = false, wasInFront = false;                          // at the timer's last look
    static constexpr double lookAgainMilliseconds = 5000.0;               // a folder looked at again at most once in so long
    static constexpr int mostLookedAgain = 16;                            // open folders looked at again at once, those in view first

    // A key that moves or Enter, pressed while the rows it is for are to come: the folder selected being read (row), or the
    // newest search's results or filters' places (none). Run on them once they are in, if they come within a moment of it
    // and nothing else was done first (a click, another key, the selection moved, text typed): else dropped. Never run in the
    // middle of a change of the tree: later, on the message loop. A key, not the tree's state: what it moves to is the first
    // of rows still to come, which the state can't name before they are in.
    struct QueuedKey
    {
        std::optional<juce::KeyPress> key;
        Node* row = nullptr;
        double at = 0.0; // devices::Clock
    };

    QueuedKey queuedKey;
    int keyGeneration = 0; // one more at each drop: a replay on its way sees it
    static constexpr double keyWaitMilliseconds = 1000.0;
    void queueKey (const juce::KeyPress&, Node* row);
    void dropQueuedKey();
    void userActed(); // a click, a key, the selection moved, text typed: what waited for rows (a key, a selection) dropped
    void replayQueuedKey();

    // The tree's state (TreeState.h): each hidden root holds which of its rows are open, the row it waits to select and how
    // far it waits to be scrolled (RootNode::rowsOpen, rowWaited, scrollWaited). What a row does tells its root at once:
    // opened or closed (noteOpenness()), selected (noteSelected()). And the rows are brought to what the root holds in one
    // place (showState()), as a state is set (showTreeState(), from getTreeState(): around a swap, and a place listed anew)
    // and again as rows come (rowsCame(): a folder read in the background, a place listed with the filters): what it names
    // that isn't there yet is opened, selected or scrolled to once it is, and what it names that a folder no longer holds is
    // forgotten. The user's hand wins: a click, a key or the view scrolled by hand drops the row and the scroll waited for.
    RootNode* findRoot (juce::TreeViewItem&) const; // the hidden root a row is under, or itself
    void noteOpenness (Node&, bool isOpen);
    void noteSelected (Node&);
    void rowsCame (Node& folder);
    void showState (RootNode&, Node& folder, const RowPath&);
    void selectWaiting (RootNode&);
    void scrollWaiting (RootNode&); // scrolled again to where it waits to be, unless the view was moved by hand meanwhile
    void scrolledByHand();          // the wheel: the scroll waited for, dropped
    bool scrollPosted = false;      // a scrollWaiting() on its way, once the tree is done changing (rowsCame())
    TreeState getTreeState() const; // the shown root's: its rows open, the row selected and how far it is scrolled
    void showTreeState (const TreeState&);
    // What search finds for the text in the field, found in the background (BrowserModel::startSearch()): the tree shows the
    // rows it showed until the newest text's arrive. Again, to look again for the same (the index changed).
    void updateSearch (bool again = false);
    void focusTree();
    Node* findFirstRow() const; // the first row that can be selected; swapping, the first it can try, while one shows
    void layOutTreeNow();       // the tree's rows where they are now, for a scroll to go by (JUCE's tree waits a message)
    void scrollTreeTo (int y);  // the tree scrolled so far down, its rows laid out as they are now
    void showMenu (const LibraryItem&, bool canRemoveFolder);
    void toggleFavorite (const LibraryItem&);
    void noteUsed (const LibraryItem&);
    bool isPreviewing (const LibraryItem&) const;
    bool isInMovingPack (const juce::File&) const; // a file of a pack that is being installed anew or removed
    void stopSoundOf (const SoundPack&);           // what plays, if it is a file of this pack, whose files have changed
    bool isPreviewOn() const;
    void selectionMoved();  // the sound view shows the item selected now
    void showFilters();     // the filter bar as the filters and the search are now
    void endSwap();         // once it is kept, put back, or closed by something else: the browser as it was before it
    void stopWhileHidden(); // no preview plays, and a swap keeps what it tried, as anything else leaves it
    bool canTryInSwap (const LibraryItem&) const;
    std::unique_ptr<RootNode> makeSwapRoot (DeviceID); // a device's presets, its folders open, or a line that it has none

    // Asks for a collection's name in a field over a row of the tree (from the browser's top while it has none), named as
    // given at first; done gets the name typed, as Enter or a click elsewhere leaves it, unless Esc does.
    void askForName (const juce::TreeViewItem*, const juce::String& name, std::function<void (const juce::String&)> done);
    void newCollection (std::optional<LibraryItem> toAdd); // named as the user types, with an item in it if one is given

    // A preset of the user's (in the library's presets folder, not one of Phazite's own); renamed in a field over its row;
    // and, once renamed or deleted, the library told, and the rows that showed it looked at again from the disk.
    bool isUserPreset (const LibraryItem&) const;
    void renamePreset (const juce::File& preset);
    void presetFileChanged (const juce::File& from, const juce::File& to);
    void showPresetProblem (const juce::String& heading, const juce::String& reason);

    // The search the rows of searchRoot show: its text and its filters, which a search for the same shows again without
    // looking (a swap's end, which puts back the rows as they were).
    juce::String searchShown;
    BrowserFilters filtersShown;

    // Whether the newest text's results are still to come, and what waits for them (Enter, Down, a swap's end): run once
    // they are shown, and the places the newest filters leave with them, or at once while none are to come.
    bool searchPending = false;
    std::function<void()> whenSearchShown;
    void afterSearch (std::function<void()>);
    bool focusWhenShown = false; // Enter or Down: the tree, once the results are in, unless the text changes first
    void focusTreeAfterSearch();
    void runWhenSearchShown();

    void textEditorTextChanged (juce::TextEditor&) override;
    void textEditorReturnKeyPressed (juce::TextEditor&) override;    // to the newest text's results, once they are in
    void textEditorEscapeKeyPressed (juce::TextEditor&) override;    // puts back what a swap tried, else empties the search
    void changeListenerCallback (juce::ChangeBroadcaster*) override; // the sound pack's download went on

    // While it can be seen, ten times a second, what tells it nothing: a swap something else ended, a loop kept in time with
    // the song, a folder whose drive hasn't answered for a while, the browser taking the keys or Phazite the front again,
    // and a one-shot that ended by itself.
    void timerCallback() override;

    // Whether it could be seen when last told; told again as it, or what holds it, shows or hides (SightWatcher.h).
    bool inSight = false;
    void sightChanged();
    SightWatcher sight { *this, [this] { sightChanged(); } };
};

// A menu of the presets for a device, by its folder's name among the presets (PresetModel.h: getPresetFolderName()) and
// its name as its presets give it, as the browser lists them when Swap shows them: Phazite's and the user's as one list
// (Library::getPresetFolders(), listFolders()), the folders first, each a submenu holding both's of its name, then the
// presets by name. Choosing one calls load with its file. Empty if there are none. Read from the disk as it is made; or,
// for a menu that waits for no disk, from rows (what is known of a folder's folders: Library::knowFolders(), listings made
// beforehand), where a folder not known yet holds "Reading the presets...", disabled.
juce::PopupMenu makeDevicePresetMenu (const Library&, const juce::String& folderName, const juce::String& deviceName,
                                      std::function<void (const juce::File&)> load);

using KnownPresetRows = std::function<std::optional<std::optional<std::vector<LibraryItem>>> (const juce::Array<juce::File>& folders)>;
juce::PopupMenu makeDevicePresetMenu (const Library&, const KnownPresetRows& rows, const juce::String& folderName,
                                      const juce::String& deviceName, std::function<void (const juce::File&)> load);
juce::String getReadingPresetsText(); // what a device's presets menu says while it reads them

// Asks where to save a preset, in a dialog that starts in a folder of the user's presets (made if it isn't there), with
// the name of what the preset holds. Calls save with the file chosen, with the presets' extension, unless the dialog is
// cancelled or chooser goes meanwhile. The browser's commands use it, and plug-in windows' Save Preset....
void askWhereToSavePreset (std::unique_ptr<juce::FileChooser>& chooser, const juce::File& folder, const juce::String& name,
                           std::function<void (const juce::File&)> save);
} // namespace phazite::ui
