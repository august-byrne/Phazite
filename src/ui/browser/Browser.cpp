// SPDX-License-Identifier: AGPL-3.0-or-later
#include "Browser.h"
#include "devices/core/Clock.h"
#include "devices/core/OutsideXml.h"
#include "song/base/NoteValues.h"
#include "song/base/RealPath.h"
#include "song/base/WholeFile.h"
#include "song/mixer/ContainerModel.h"
#include "song/presets/PresetModel.h"
#include "ui/components/ValueText.h"
#include "ui/input/AppInFront.h"
#include "ui/input/LibraryDrag.h"
#include "ui/input/PresetPick.h"
#include "ui/theme/ButtonRole.h"
#include "ui/theme/LookAndFeel.h"

#include <PhaziteText/song-commands.h>
#include <PhaziteText/ui-browser.h>
#include <PhaziteText/ui-components.h>
#include <algorithm>
#include <utility>

namespace phazite::ui
{
namespace words = ::phazite::text::ui::browser;
namespace buttons = ::phazite::text::ui::components::buttons;
namespace categories = ::phazite::text::song::commands::categories;

namespace
{
    constexpr int iconSize = 16;
    constexpr int starWidth = 22;
    constexpr int statusHeight = 20;
    constexpr int soundViewHeight = 64; // a waveform, and a line of what the sound is

    // How deep a row is: 0 for the first level (the hidden root's rows).
    int getDepth (const juce::TreeViewItem& item)
    {
        auto depth = -1;

        for (auto* parent = item.getParentItem(); parent != nullptr; parent = parent->getParentItem())
            ++depth;

        return juce::jmax (0, depth);
    }

    // A row's path (TreeState.h): the names of the rows from the tree's first level down to it.
    RowPath getPath (const juce::TreeViewItem& row)
    {
        RowPath path;

        for (const auto* each = &row; each->getParentItem() != nullptr; each = each->getParentItem())
            path.insert (0, each->getUniqueName());

        return path;
    }

    // A row by its path, under the hidden root, or none.
    juce::TreeViewItem* findRow (juce::TreeViewItem& root, const RowPath& path)
    {
        auto* row = &root;

        for (const auto& name : path)
        {
            juce::TreeViewItem* next = nullptr;

            for (int i = 0; i < row->getNumSubItems() && next == nullptr; ++i)
                if (row->getSubItem (i)->getUniqueName() == name)
                    next = row->getSubItem (i);

            if (next == nullptr)
                return nullptr;

            row = next;
        }

        return row;
    }

    // The part of a tree that a mouse holds, pressed or dragged from: a row, or the scroll bar, under which new rows would jump.
    const juce::Component* findHeldIn (const juce::TreeView& tree, const juce::MouseInputSource& mouse)
    {
        const auto* pressed = mouse.isDragging() ? mouse.getComponentUnderMouse() : nullptr;
        return tree.isParentOf (pressed) ? pressed : nullptr;
    }

    // Opens a row, and each folder in it and in those, as their rows are made.
    void openWithFolders (juce::TreeViewItem& row)
    {
        row.setOpen (true);

        for (int i = 0; i < row.getNumSubItems(); ++i)
            if (auto* inside = row.getSubItem (i); inside->mightContainSubItems())
                openWithFolders (*inside);
    }

    Icon getIconFor (const LibraryItem& item)
    {
        switch (item.kind)
        {
            case LibraryItem::Kind::folder:
                return Icon::folder;
            case LibraryItem::Kind::midi:
                return Icon::midi;
            case LibraryItem::Kind::instrument:
            case LibraryItem::Kind::instrumentFile:
                return Icon::instrument;
            case LibraryItem::Kind::effect:
                return Icon::effect;
            case LibraryItem::Kind::preset: // as what it holds: an instrument, an effect or a container, or a track's sound
                if (item.preset.has_value() && item.preset->kind == PresetKind::track)
                    return Icon::sound;

                return item.preset.has_value() && item.preset->isInstrument ? Icon::instrument : Icon::effect;
            case LibraryItem::Kind::sound:
                break;
        }

        return Icon::sound;
    }
} // namespace

//==============================================================================
// A row of the tree.
struct Browser::Node : public juce::TreeViewItem
{
    explicit Node (Browser& b)
        : browser (b)
    {
        setDrawsInLeftMargin (true); // its row's wash, and its levels' guides, from the tree's left edge
        ++rowsMade;
    }

    static inline std::atomic<juce::int64> rowsMade { 0 }; // Browser::countRowsMade()

    virtual juce::String getText() const = 0;
    virtual juce::String getDetail() const { return {}; } // after its name, muted: a sound's key and tempo, a place's count
    virtual std::optional<Icon> getIcon() const { return std::nullopt; }
    virtual const LibraryItem* getItem() const { return nullptr; } // a sound, MIDI file, device or folder
    virtual bool says (const LibraryItem&) const { return false; } // whether its name says already what an item under it is
    virtual void populate() {}                                     // adds the rows under it, as it opens
    virtual void clicked() {}
    virtual void activate() {} // Enter, or a double-click
    virtual void showMenu() {}

    bool mightContainSubItems() override { return false; }
    int getItemHeight() const override { return rowHeight; }

    // A folder or a place, which a click opens and Enter too; not a device whose row holds its presets, which is put into the
    // song as any item, and opens by its chevron (or Right).
    virtual bool isFolder() { return mightContainSubItems(); }

    bool isOnChevron (const juce::MouseEvent& e) const { return e.x < SideBar::rowChevron + SideBar::chevronSize + SideBar::gap; }

    ~Node() override
    {
        // What waits for its rows goes with it: a key pressed on it, a reveal.
        if (reading)
            browser.openingRows.erase (this);

        if (browser.heldBack.has_value())
            browser.heldBack->folders.erase (this);

        if (browser.queuedKey.row == this)
            browser.dropQueuedKey();
    }

    void itemOpennessChanged (bool isNowOpen) override
    {
        // Its root's state told first (Browser::noteOpenness()). Filled each time it opens, so that it shows what is there
        // now; a listing still under way stops as it closes, and what waited for it is dropped.
        browser.noteOpenness (*this, isNowOpen);
        letGoOfRows();

        if (isNowOpen)
            populate();
    }

    // Its rows made anew, as its folder holds them now (a place whose list changed, the index changed): what its root's
    // state says is open or selected within them is, once they are in (Browser::rowsCame()); what waited for its rows
    // otherwise (a reveal) is dropped, and a row selected among them goes with it.
    void listAnew()
    {
        letGoOfRows();
        populate();
    }

    void letGoOfRows()
    {
        stopOpening();
        checker = nullptr;
        afterFill.clear();
        clearSubItems();
    }

    // Its rows as the model opens it (BrowserModel::open()): at once (the index's), then brought up to date in place if its
    // folder, read on a listing thread, holds something else now; or once its folder is read, a line saying so meanwhile.
    // And, shown open, its folder looked at again (BrowserModel::check()): read on a listing thread alone, nothing taken from
    // the index here, its rows brought up to date in place only where the folder differs; at most once in a few seconds.
    using Opening = std::function<std::unique_ptr<Library::FolderListing> (std::function<void (BrowserContents)>)>;
    void openWith (const Opening& open, Opening check);
    void show (BrowserContents);       // what its listing gave
    void setRows (BrowserContents);    // its first rows, or brought up to date in place; once no row held would move (HeldBack)
    void setRowsHeldBack();            // those, now
    void relist (const Opening& open); // filled, listed again (from the index as it is now), its rows brought up to date
    void lookAgain (bool whateverItsLastLook = false);
    void sayIfLate();                         // its folder still being read, its drive not answering for a few seconds: its line says so
    void filledWith (const BrowserContents&); // its first rows, and what waited for them (openness asked meanwhile, a reveal)

    void stopOpening() // never runs what waits: it may be in the middle of a change of the tree
    {
        listing = nullptr;
        rowsHeldBack.reset();

        if (std::exchange (reading, false))
            browser.openingRows.erase (this);
    }

    Opening checker;                                 // how it is looked at again, while it is open
    std::unique_ptr<Library::FolderListing> listing; // while its folder is read
    std::optional<BrowserContents> rowsHeldBack;     // what it gave while a row was held (setRows())
    bool filled = false, reading = false;            // its rows shown; its first rows still to come
    double checkedAt = 0.0;                          // when it was last looked at again (devices::Clock)
    bool saidLate = false;                           // its line says its drive isn't answering

    // What waits for its first rows by a rule rather than by rows named, which the tree's state can't say before they are
    // in: the way down to a preset saved (Browser::revealIn()), every folder of a swap's presets (makeSwapRoot()).
    std::vector<std::function<void()>> afterFill;

    void itemSelectionChanged (bool isNowSelected) override
    {
        // The sound view follows, once the tree is done changing (a selection can change as rows go).
        juce::MessageManager::callAsync (
            [safeBrowser = juce::Component::SafePointer<Browser> (&browser)]
            {
                if (safeBrowser != nullptr)
                    safeBrowser->selectionMoved();
            });

        if (! isNowSelected)
            return;

        browser.noteSelected (*this); // unless it is the row the state waited for, the user moved the selection

        // Until the click that selected it, if a click did, has been handled.
        browser.justSelected = this;
        juce::MessageManager::callAsync (
            [safeBrowser = juce::Component::SafePointer<Browser> (&browser)]
            {
                if (safeBrowser != nullptr)
                    safeBrowser->justSelected = nullptr;
            });
    }

    void itemClicked (const juce::MouseEvent& e) override
    {
        browser.userActed(); // a key or a selection waiting for rows: the user did something else first

        if (e.mods.isPopupMenu())
        {
            showMenu();
            return;
        }

        if (e.getNumberOfClicks() > 1)
            return; // a double-click's second click: itemDoubleClicked() follows

        // The star: a favorite's, or that of a row selected before this click (so that a click on a row's far right doesn't
        // star it by accident).
        if (const auto* item = getItem(); item != nullptr && e.x >= getItemPosition (false).getWidth() - starWidth - Space::xs
                                          && (browser.justSelected != this || browser.library.isFavorite (*item)))
        {
            browser.toggleFavorite (*item);
            return;
        }

        // A folder opens with one click, as in FL Studio's browser; a device's presets by its chevron, as in Ableton Live's.
        if (isFolder() || (mightContainSubItems() && isOnChevron (e)))
            setOpen (! isOpen());

        clicked();
    }

    void itemDoubleClicked (const juce::MouseEvent& e) override
    {
        if (! isFolder() && ! (mightContainSubItems() && isOnChevron (e))) // a folder opened with the first click
            activate();
    }

    juce::var getDragSourceDescription() override
    {
        if (const auto* item = getItem(); item != nullptr && BrowserModel::canPlace (*item))
            return toDragDescription (*item);

        return {};
    }

    juce::String getAccessibilityName() override
    {
        auto name = getText();

        if (const auto detail = getDetail(); detail.isNotEmpty())
            name = juce::String (words::browser::rowNames::withDetail (name, detail));

        if (const auto* item = getItem(); item != nullptr && browser.library.isFavorite (*item))
            name = juce::String (words::browser::rowNames::favorite (name));

        return name;
    }

    void paintItem (juce::Graphics& g, int width, int height) override
    {
        const auto* owner = getOwnerView();

        if (owner == nullptr)
            return;

        const auto& p = getPalette (*owner);
        const auto* item = getItem();
        const auto focused = owner->hasKeyboardFocus (true);
        const auto depth = getDepth (*this);

        // The whole row, from the tree's left edge (it draws in its left margin, its own level's indent), as VS Code's rows:
        // the selected one in the selection's wash, while the tree has the keys, else in the inactive selection's, outlined
        // in the focus colour while the keys moved to it (not after a click); the one under the pointer in the hover wash.
        const auto row = juce::Rectangle<int> (-depth * SideBar::indent, 0, width + depth * SideBar::indent, height)
                             .toFloat()
                             .reduced (ListRow::inset, 0.0f);

        if (isSelected())
        {
            g.setColour (focused ? p.selected : p.selectedInactive);
            g.fillRoundedRectangle (row, cornerRadius);

            if (focused && browser.keysMovedSelection)
            {
                g.setColour (p.focus);
                g.drawRoundedRectangle (row.reduced (0.5f), cornerRadius, 1.0f);
            }
        }
        else if (getRowNumberInTree() == browser.hoveredRow)
        {
            g.setColour (p.hover);
            g.fillRoundedRectangle (row, cornerRadius);
        }

        paintGuides (g, depth, height);

        const auto textColour = isSelected() ? p.textBright : p.text;
        const auto mutedColour = p.textMuted;
        auto area = juce::Rectangle<int> (width, height).withTrimmedLeft (SideBar::rowChevron).withTrimmedRight ((int) ListRow::inset);

        // Its chevron, a folder's, pointing down while it is open; a row without one leaves its column empty, so that the
        // icons of a level line up.
        const auto chevron = area.removeFromLeft (SideBar::chevronSize).toFloat();

        if (mightContainSubItems())
            browser.drawIcon (g, isOpen() ? Icon::expanded : Icon::folded,
                              chevron.withSizeKeepingCentre ((float) SideBar::chevronSize, (float) SideBar::chevronSize), p.text);

        area.removeFromLeft (SideBar::gap);

        // Its icon: in the focus colour while it plays.
        if (const auto icon = getIcon())
        {
            const auto playing = item != nullptr && browser.isPreviewing (*item);
            browser.drawIcon (g, *icon, area.removeFromLeft (iconSize).toFloat().withSizeKeepingCentre ((float) iconSize, (float) iconSize),
                              playing ? p.focus : mutedColour);
            area.removeFromLeft (SideBar::gap);
        }

        if (item != nullptr)
        {
            // A favorite's star, filled, and the selected row's, to click.
            const auto favorite = browser.library.isFavorite (*item);
            const auto star = area.removeFromRight (starWidth);

            if (favorite || isSelected())
                browser.drawIcon (g, Icon::favorite, star.toFloat().withSizeKeepingCentre (14.0f, 14.0f),
                                  favorite ? p.warning : mutedColour, favorite);

            // A preset whose pack isn't installed: a mark that picking it downloads the pack first.
            if (browser.findMissingPack (*item) != nullptr)
            {
                browser.drawIcon (g, Icon::download,
                                  area.removeFromRight (iconSize).toFloat().withSizeKeepingCentre ((float) iconSize, (float) iconSize),
                                  mutedColour);
                area.removeFromRight (SideBar::gap);
            }
        }

        if (const auto detail = getDetail(); detail.isNotEmpty())
        {
            const juce::Font font { juce::FontOptions (TextSize::small) };
            g.setFont (font);
            g.setColour (mutedColour);
            const auto detailWidth = juce::roundToInt (juce::GlyphArrangement::getStringWidth (font, detail)) + Space::s;
            g.drawText (detail, area.removeFromRight (detailWidth), juce::Justification::centredRight, false);
        }

        // While a swap is open, what it can't try is muted (folders lead to what it can).
        const auto unmuted =
            item == nullptr || ! browser.isSwapping() || item->kind == LibraryItem::Kind::folder || browser.canTryInSwap (*item);
        g.setFont (juce::FontOptions (TextSize::body));
        g.setColour (canBeSelected() && unmuted ? textColour : mutedColour);
        g.drawText (getText(), area, juce::Justification::centredLeft, true);
    }

    // A line down each level the row is in, under the chevron of the folder it is in, as VS Code draws its trees' indent
    // guides: the selected row's folder's (and an open folder's own, while it is selected) always; the others only while the
    // pointer is over the tree, fainter.
    void paintGuides (juce::Graphics& g, int depth, int height)
    {
        const auto& p = getPalette (*getOwnerView());
        auto* selectedRow = getOwnerView()->getSelectedItem (0);
        const auto* selectedFolder = selectedRow == nullptr                                         ? nullptr
                                     : selectedRow->isOpen() && selectedRow->mightContainSubItems() ? selectedRow
                                                                                                    : selectedRow->getParentItem();
        auto level = depth;

        for (const auto* folder = getParentItem(); folder != nullptr && --level >= 0; folder = folder->getParentItem())
        {
            const auto active = folder == selectedFolder;

            if (! active && ! browser.pointerOverTree)
                continue;

            // In the row's own coordinates, which start at its level's indent.
            const auto x = SideBar::rowChevron + SideBar::chevronSize / 2 + (level - depth) * SideBar::indent;
            g.setColour (active ? p.indentGuide : p.indentGuide.withMultipliedAlpha (ListRow::inactiveGuide));
            g.fillRect (x, 0, 1, height);
        }
    }

    Browser& browser;
};

//==============================================================================
// A line of text that can't be selected: a hint, or that nothing was found.
struct Browser::MessageNode : public Node
{
    MessageNode (Browser& b, juce::String message)
        : Node (b),
          text (std::move (message))
    {
    }

    juce::String getText() const override { return text; }
    bool canBeSelected() const override { return false; }
    // not user text: the row's key among the tree's rows, never shown
    juce::String getUniqueName() const override { return "message:" + text; }
    juce::String getTooltip() override { return text; } // for a message too long for the row

    const juce::String text;
};

void Browser::Node::openWith (const Opening& open, Opening check)
{
    checker = std::move (check);
    filled = false;
    saidLate = false;
    checkedAt = devices::Clock::getMilliseconds(); // read as it opens: not again at once
    listing = open ([this] (BrowserContents contents) { show (std::move (contents)); });

    // Its first rows still to come: a line says so.
    if (! filled && listing != nullptr)
    {
        reading = true;
        browser.openingRows.insert (this);
        addSubItem (new MessageNode (browser, words::browser::texts::readingThisFolder));
    }
}

void Browser::Node::show (BrowserContents contents)
{
    // What several folders gave while one of them doesn't answer: its line says so, under them, until the rest comes.
    if (listing != nullptr && listing->isPartial())
        contents.messages.add (words::browser::texts::thisDriveIsntAnswering);

    setRows (std::move (contents));
}

void Browser::Node::setRows (BrowserContents contents)
{
    if (auto* later = browser.movesRowHeld (*this) ? browser.holdBack() : nullptr)
    {
        rowsHeldBack = std::move (contents);
        later->folders.insert (this);
        return;
    }

    rowsHeldBack.reset(); // older ones

    if (filled)
        browser.updateRows (*this, contents); // what changed since the index's rows, in place
    else
        filledWith (contents);
}

void Browser::Node::setRowsHeldBack()
{
    if (auto contents = std::exchange (rowsHeldBack, std::nullopt); contents.has_value())
        setRows (std::move (*contents));
}

void Browser::Node::relist (const Opening& open)
{
    // Listed again in place: what is open and selected in it stays.
    listing = nullptr;
    listing = open ([this] (BrowserContents contents) { show (std::move (contents)); });
}

void Browser::Node::sayIfLate()
{
    if (! reading || saidLate || listing == nullptr || ! listing->isLate())
        return;

    saidLate = true;
    clearSubItems();
    addSubItem (new MessageNode (browser, words::browser::texts::thisDriveIsntAnswering));
}

void Browser::Node::filledWith (const BrowserContents& contents)
{
    filled = true;
    clearSubItems();
    browser.addRows (*this, contents);

    if (std::exchange (reading, false))
        browser.openingRows.erase (this);

    // The folders its root's state says are open within it, opened now, and the row it waits to select.
    browser.rowsCame (*this);

    // What waited for it (a key pressed on it, a reveal): later, once nothing is changing the tree.
    if (browser.queuedKey.row == this)
        browser.replayQueuedKey();

    for (auto& then : std::exchange (afterFill, {}))
        juce::MessageManager::callAsync (std::move (then));
}

void Browser::Node::lookAgain (bool whateverItsLastLook)
{
    const auto now = devices::Clock::getMilliseconds();

    if (checker == nullptr || ! filled || (! whateverItsLastLook && now - checkedAt < lookAgainMilliseconds))
        return;

    checkedAt = now;
    listing = checker ([this] (BrowserContents contents) { setRows (std::move (contents)); });
}

//==============================================================================
// Phazite Sounds, until they are installed: a row that downloads them, then shows how far the download is.
struct Browser::SoundPackNode : public Node
{
    using Node::Node;

    juce::String getText() const override { return browser.model.getSoundPackText(); }
    std::optional<Icon> getIcon() const override { return Icon::download; }
    juce::String getUniqueName() const override { return "soundPack"; }

    // A click downloads them; while they download, or after a download failed, it shows the details.
    void clicked() override
    {
        if (browser.model.canStartSoundPackDownload())
            browser.soundPack.download(); // whose change messages repaint the row
        else if (browser.onShowSoundPack != nullptr)
            browser.onShowSoundPack();
    }

    // Enter, or a double-click, whose first click has started the download.
    void activate() override
    {
        if (! browser.model.isSoundPackBusy())
            clicked();
    }

    juce::String getTooltip() override { return browser.model.getSoundPackTooltip(); }
};

//==============================================================================
// Last under Instruments and Effects: a row that opens the catalogue's free plug-ins (onGetMorePlugins).
struct Browser::GetMoreNode : public Node
{
    using Node::Node;

    juce::String getText() const override
    {
        const auto* command = browser.commandRegistry != nullptr ? browser.commandRegistry->find ("browser.getMore") : nullptr;
        return command != nullptr ? command->name : juce::String();
    }
    std::optional<Icon> getIcon() const override { return Icon::download; }
    juce::String getUniqueName() const override { return "getMorePlugins"; }

    // A click opens it, as Enter does; a double-click's second click finds it open already.
    void clicked() override
    {
        if (browser.onGetMorePlugins != nullptr)
            browser.onGetMorePlugins();
    }

    void activate() override { clicked(); }

    juce::String getTooltip() override { return words::browser::texts::freePlugInsTo; }
};

//==============================================================================
// Last under Sounds and in each sound pack's folder: a row that opens the same page with the sound packs shown
// (onGetMoreSoundPacks).
struct Browser::GetMoreSoundPacksNode : public Node
{
    using Node::Node;

    juce::String getText() const override { return words::getMoreSoundPacks::row; }
    std::optional<Icon> getIcon() const override { return Icon::download; }
    juce::String getUniqueName() const override { return "getMoreSoundPacks"; }

    void clicked() override
    {
        if (browser.onGetMoreSoundPacks != nullptr)
            browser.onGetMoreSoundPacks();
    }

    void activate() override { clicked(); }

    juce::String getTooltip() override { return words::getMoreSoundPacks::tip; }
};

//==============================================================================
// A sound, MIDI file, preset, device or folder. A device's row opens to its presets, while it has some.
struct Browser::ItemNode : public Node
{
    ItemNode (Browser& b, LibraryItem i, int presetsHeld = 0)
        : Node (b),
          item (std::move (i)),
          presets (presetsHeld)
    {
    }

    juce::String getText() const override { return item.name; }

    // What it is (an instrument or an effect; a preset, its device), but where a row it is under says so already.
    juce::String getDetail() const override
    {
        for (const auto* row = getParentItem(); row != nullptr; row = row->getParentItem())
            if (const auto* node = dynamic_cast<const Node*> (row); node != nullptr && node->says (item))
                return {};

        return BrowserModel::getDetail (item);
    }

    // A device's row holds its presets, and those of another device that were saved in its folder, which say whose they are.
    bool says (const LibraryItem& within) const override
    {
        return item.device.has_value() && within.preset.has_value() && within.preset->kind == PresetKind::device
               && within.preset->device.equalsIgnoreCase (item.name);
    }

    std::optional<Icon> getIcon() const override { return getIconFor (item); }
    const LibraryItem* getItem() const override { return &item; }
    bool mightContainSubItems() override { return item.kind == LibraryItem::Kind::folder || presets != 0; }
    bool isFolder() override { return item.kind == LibraryItem::Kind::folder; }
    juce::String getUniqueName() const override { return item.getKey(); }

    // How many presets its row holds now (BrowserContents::presets): one that has none any more closes; one open with none
    // before (left open last time) shows them; one open with others before (a preset saved from a plug-in's window, or one
    // that came from outside) lists them again, what is open and selected in it kept.
    void setPresets (int held)
    {
        const auto before = std::exchange (presets, held);

        if (before == held)
            return;

        if (held == 0 && isOpen())
            setOpen (false);
        else if (before == 0 && isOpen())
            populate();
        else if (isOpen() && filled)
            relist ([this] (std::function<void (BrowserContents)> opened) { return browser.model.open (item, std::move (opened)); });

        treeHasChanged();
    }

    void populate() override
    {
        // A device's row with no presets any more, asked to be open (as the browser was left last time): nothing in it, and
        // nothing open within it kept, as for any folder whose rows came without them.
        if (! mightContainSubItems())
        {
            browser.rowsCame (*this);
            return;
        }

        openWith ([this] (std::function<void (BrowserContents)> opened) { return browser.model.open (item, std::move (opened)); },
                  [this] (std::function<void (BrowserContents)> opened) { return browser.model.check (item, std::move (opened)); });
    }
    void clicked() override { browser.togglePreview (item); }

    void activate() override
    {
        if (BrowserModel::canPlace (item))
            browser.place (item);
    }

    void showMenu() override { browser.showMenu (item, false); }
    juce::String getTooltip() override
    {
        if (const auto* pack = browser.findMissingPack (item))
            return words::packs::needed (item.name, pack->getRelease().name,
                                         juce::File::descriptionOfSizeInBytes (pack->getRelease().size));

        return BrowserModel::getTooltip (item);
    }

    const LibraryItem item;
    int presets = 0; // a device's: how many presets its row holds, -1 while that isn't known
};

//==============================================================================
// A place in the tree, which lists sounds or devices: at the top, or a collection under "Collections"; while filters are
// set, with how many of its sounds have their values.
struct Browser::PlaceNode : public Node
{
    PlaceNode (Browser& b, BrowserPlace p)
        : Node (b),
          place (std::move (p))
    {
    }

    juce::String getText() const override { return place.name; }
    juce::String getDetail() const override { return place.count >= 0 ? juce::String (place.count) : juce::String(); }

    // Instruments and Effects hold devices of the one kind.
    bool says (const LibraryItem& within) const override
    {
        return within.device.has_value() && (place.kind == BrowserPlace::Kind::instruments || place.kind == BrowserPlace::Kind::effects);
    }

    std::optional<Icon> getIcon() const override
    {
        switch (place.kind)
        {
            case BrowserPlace::Kind::favorites:
                return Icon::favorite;
            case BrowserPlace::Kind::recent:
                return Icon::recent;
            case BrowserPlace::Kind::instruments:
            case BrowserPlace::Kind::instrumentContainers:
                return Icon::instrument;
            case BrowserPlace::Kind::effects:
            case BrowserPlace::Kind::containers:
                return Icon::effect;
            case BrowserPlace::Kind::addFolder:
                return Icon::addFolder;
            case BrowserPlace::Kind::newCollection:
                return Icon::plus;
            case BrowserPlace::Kind::collections: // a folder of sets, not the browser's own icon
            case BrowserPlace::Kind::sounds:
            case BrowserPlace::Kind::trackPresets: // a folder of the user's presets
            case BrowserPlace::Kind::otherPresets:
            case BrowserPlace::Kind::folder:
            case BrowserPlace::Kind::collection:
                break;
        }

        return Icon::folder;
    }

    bool mightContainSubItems() override { return place.holdsItems(); }
    // not user text: the row's key among the tree's rows, never shown
    juce::String getUniqueName() const override { return "place:" + place.getKey(); }
    void populate() override
    {
        // With filters, as the places were listed; without, as its folder holds it now.
        if (! browser.listedPlaces.filters.isEmpty())
        {
            browser.addRows (*this, browser.getPlaceContents (place));
            browser.rowsCame (*this);
        }
        else
            openWith ([this] (std::function<void (BrowserContents)> opened) { return browser.model.open (place, std::move (opened)); },
                      [this] (std::function<void (BrowserContents)> opened) { return browser.model.check (place, std::move (opened)); });
    }

    void clicked() override
    {
        if (place.kind == BrowserPlace::Kind::addFolder)
            browser.chooseFolderToAdd();
        else if (place.kind == BrowserPlace::Kind::newCollection)
            browser.newCollection (std::nullopt);
    }

    void activate() override { clicked(); }

    void showMenu() override
    {
        if (auto menu = browser.getPlaceMenu (place); menu.getNumItems() > 0)
            menu.showMenuAsync (juce::PopupMenu::Options());
    }

    juce::String getTooltip() override { return place.getTooltip(); }

    const BrowserPlace place;
};

//==============================================================================
// The tree's hidden root: the places, or the search results.
struct Browser::RootNode : public Node
{
    explicit RootNode (Browser& b)
        : Node (b)
    {
    }

    juce::String getText() const override { return {}; }
    bool mightContainSubItems() override { return true; }
    juce::String getUniqueName() const override { return "root"; }
    // Its rows are set from outside, and stay, also as layOutTreeNow() gives the tree its root again (which closes and
    // opens it). JUCE workaround W19 (docs/juce-workarounds.md).
    void itemOpennessChanged (bool) override {}

    // What its tree shows of its rows (TreeState.h): the rows open, kept as each opens or closes, with what is asked of the
    // rows of a folder still being read; and a row to select once it is in, while it waits for it. The row selected now is
    // the tree's, which forgets it as its row goes (a row taken away, or made anew), as a path can't: it names rows, which
    // come back. How far the tree is scrolled is the tree's too, read as its state is saved (Browser::getTreeState()); and
    // how far it waits to be, while rows still to come may make the view long enough (Browser::scrollWaiting()), with
    // where the view was left at the last try, which a view moved since was moved by hand.
    OpenRows rowsOpen;
    RowPath rowWaited;
    std::optional<int> scrollWaited, scrolledTo;
};

//==============================================================================
struct Browser::Tree : public juce::TreeView
{
    explicit Tree (Browser& b)
        : browser (b)
    {
    }

    // No row takes a drop: a track dragged in is the browser's, around the tree. A juce::TreeView says that it takes whatever
    // is dragged, for the rows it asks next, and then the browser is never asked; and it scrolls on under it.
    // JUCE workaround W99 (docs/juce-workarounds.md).
    bool isInterestedInDragSource (const SourceDetails&) override { return false; }
    bool isInterestedInFileDrag (const juce::StringArray&) override { return false; }

    bool keyPressed (const juce::KeyPress& key) override
    {
        // The keys in use: the selection's outline shows.
        if (! std::exchange (browser.keysMovedSelection, true))
            repaint();

        // Moving or Enter on a folder whose rows are still being read, or while the rows to come aren't in (a swap's first
        // places, the newest text's results): on those, once they are, never on the rows they replace; and only if nothing
        // else was done first and they came within a moment (Browser::queueKey()).
        const auto moves =
            key.isKeyCode (juce::KeyPress::downKey) || key.isKeyCode (juce::KeyPress::upKey) || key.isKeyCode (juce::KeyPress::returnKey);

        if (moves)
        {
            if (auto* selected = dynamic_cast<Node*> (getSelectedItem (0)); selected != nullptr && selected->reading)
            {
                browser.queueKey (key, selected);
                return true;
            }

            if (browser.isWaitingForRows())
            {
                browser.queueKey (key, nullptr);
                return true;
            }
        }

        browser.userActed(); // another key acts at once: one waiting is dropped, as is a selection waiting for rows

        auto* before = dynamic_cast<Node*> (getSelectedItem (0));

        // Enter puts an item into the song (a device whose row holds presets too); on a folder, it opens or closes it.
        if (key == juce::KeyPress::returnKey && before != nullptr && ! before->isFolder())
        {
            before->activate();
            return true;
        }

        // Shift+Enter, or Right on a sound, plays it again, as in Ableton Live.
        const auto replays = key == juce::KeyPress (juce::KeyPress::returnKey, juce::ModifierKeys::shiftModifier, 0)
                             || (key == juce::KeyPress::rightKey && before != nullptr && ! before->mightContainSubItems());

        if (replays && before != nullptr)
        {
            if (const auto* item = before->getItem())
                browser.preview (*item);

            return true;
        }

        // Esc puts back what a swap tried; else it stops a preview (and does what it does elsewhere when none plays).
        if (key == juce::KeyPress::escapeKey && browser.isSwapping())
        {
            browser.putBackSwap();
            return true;
        }

        if (key == juce::KeyPress::escapeKey && browser.previewer.isPlaying())
        {
            browser.previewer.stop();
            repaint();
            return true;
        }

        // Down with nothing selected goes to the first row that can be (swapping, the first it can try), and plays it, or
        // tries it.
        if (key == juce::KeyPress::downKey && before == nullptr)
        {
            if (auto* first = browser.findFirstRow())
            {
                first->setSelected (true, true);
                scrollToKeepItemVisible (first);

                if (const auto* item = first->getItem())
                    browser.preview (*item);

                return true;
            }
        }

        if (! juce::TreeView::keyPressed (key))
            return false;

        // Moving to a sound plays it.
        if (auto* after = dynamic_cast<Node*> (getSelectedItem (0)); after != nullptr && after != before)
            if (const auto* item = after->getItem())
                browser.preview (*item);

        return true;
    }

    void focusGained (FocusChangeType cause) override
    {
        // Given the keys by the keys (Tab, or Down from the search), the selection's outline shows; by a click, not.
        if (cause != focusChangedByMouseClick)
            browser.keysMovedSelection = true;

        repaint();
    }

    void focusLost (FocusChangeType) override { repaint(); }

    Browser& browser;
};

//==============================================================================
// Hears the pointer over the tree and its rows: the row it is on, and whether it is over the tree at all; a press, after
// which the selection's outline hides until the keys are used again; and the wheel.
struct Browser::TreeHover : public juce::MouseListener
{
    explicit TreeHover (Browser& b)
        : browser (b)
    {
        browser.tree->addMouseListener (this, true);
    }

    ~TreeHover() override { browser.tree->removeMouseListener (this); }

    void mouseEnter (const juce::MouseEvent& e) override { update (e); }
    void mouseMove (const juce::MouseEvent& e) override { update (e); }
    void mouseExit (const juce::MouseEvent& e) override { update (e); }

    void mouseDown (const juce::MouseEvent&) override
    {
        if (std::exchange (browser.keysMovedSelection, false))
            browser.tree->repaint();
    }

    // The view scrolled by hand: where a state waited to scroll it to is dropped.
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override { browser.scrolledByHand(); }

    void update (const juce::MouseEvent& e)
    {
        auto& view = *browser.tree;
        const auto position = e.getEventRelativeTo (&view).getPosition();
        const auto over = view.getLocalBounds().contains (position) && view.isMouseOver (true);
        const auto* item = over ? view.getItemAt (position.y) : nullptr;
        const auto row = item != nullptr ? item->getRowNumberInTree() : -1;

        if (over != browser.pointerOverTree || row != browser.hoveredRow)
        {
            browser.pointerOverTree = over;
            browser.hoveredRow = row;
            view.repaint();
        }
    }

    Browser& browser;
};

//==============================================================================
// Over the search while a swap is open: what it swaps, and what is in its place now; then Keep and Put Back.
struct Browser::SwapStrip : public juce::Component
{
    explicit SwapStrip (Browser& b)
        : browser (b)
    {
        setTitle (words::browser::titles::swap);
        setButtonIntent (keepButton, ButtonIntent::act);
        keepButton.setTooltip (words::browser::tooltips::keepsWhatIsIn);
        keepButton.onClick = [this] { browser.keepSwap(); };
        setButtonIntent (putBackButton, ButtonIntent::act);
        putBackButton.setTooltip (words::browser::tooltips::putsBackWhatWas);
        putBackButton.onClick = [this] { browser.putBackSwap(); };
        addAndMakeVisible (keepButton);
        addAndMakeVisible (putBackButton);
    }

    // "Swap Pad 1", and "Kick 03 in place of Kick", or what to do while nothing is tried yet.
    juce::String getTitleText() const
    {
        const auto* open = browser.swap.get();
        return open != nullptr ? juce::String (words::browser::swap::title (open->getTargetName())) : juce::String();
    }

    juce::String getStatusText() const
    {
        const auto* open = browser.swap.get();

        if (open == nullptr)
            return {};

        const auto tried = open->getTried().getFileNameWithoutExtension();
        const auto old = open->getOldName();
        const auto sound = open->getPad() >= 0;
        namespace said = words::browser::swap;

        if (tried.isEmpty() && old.isEmpty())
            return sound ? said::moveToSound : said::moveToPreset;

        if (tried.isEmpty())
            return sound ? said::moveToSoundInPlaceOf (old) : said::moveToPresetInPlaceOf (old);

        return old.isNotEmpty() ? juce::String (said::triedInPlaceOf (tried, old)) : tried;
    }

    void update()
    {
        setDescription (words::browser::swap::described (getTitleText(), getStatusText()));
        repaint();
    }

    void paint (juce::Graphics& g) override
    {
        const auto& p = getPalette (*this);
        const auto area = getLocalBounds().toFloat();
        g.setColour (p.accent.withAlpha (SwapTint::fill));
        g.fillRoundedRectangle (area, cornerRadius);
        g.setColour (p.accent);
        g.drawRoundedRectangle (area.reduced (0.5f), cornerRadius, 1.0f);

        // Its title, bold, as the table writes it (never put in capitals: a name in it stays as it was
        // written), then what is in place, muted.
        auto line = getLocalBounds()
                        .reduced (SwapTint::inset, 0)
                        .withTrimmedTop (SwapTint::inset)
                        .withHeight (juce::roundToInt (TextSize::body) + Space::xs);
        const juce::Font bold { juce::FontOptions (TextSize::small, juce::Font::bold) };
        const auto titleText = getTitleText();
        const auto titleWidth = juce::roundToInt (juce::GlyphArrangement::getStringWidth (bold, titleText)) + Space::s;
        g.setFont (bold);
        g.setColour (p.text);
        g.drawText (titleText, line.removeFromLeft (titleWidth), juce::Justification::centredLeft, true);
        g.setFont (juce::FontOptions (TextSize::small));
        g.setColour (p.textMuted);
        g.drawText (getStatusText(), line, juce::Justification::centredLeft, true);
    }

    void resized() override
    {
        auto row = getLocalBounds().reduced (SwapTint::inset).removeFromBottom (SwapTint::buttonHeight);
        keepButton.setBounds (row.removeFromLeft (SwapTint::buttonWidth));
        row.removeFromLeft (Space::xs);
        putBackButton.setBounds (row.removeFromLeft (SwapTint::buttonWidth));
    }

    Browser& browser;
    juce::TextButton keepButton { words::browser::texts::keep }, putBackButton { words::browser::texts::putBack };
};

//==============================================================================
// The field that names a collection, over its row: Enter, or a click elsewhere, names it; Esc doesn't.
struct Browser::NameField : public juce::TextEditor
{
    std::function<void (const juce::String&)> done;
    bool finished = false;
};

//==============================================================================
Browser::Browser (Library& l, Previewer& p, SoundPack& pack, Settings& s, const ProjectContext& context)
    : library (l),
      previewer (p),
      soundPack (pack),
      settings (s),
      projectContext (context),
      model (l, pack),
      soundPackWatch (pack),
      title (words::browser::titles::browser),
      tree (std::make_unique<Tree> (*this)),
      searchRoot (std::make_unique<RootNode> (*this)),
      previewButton (words::browser::preview::button, Icon::preview),
      volumeFader (Fader::Direction::horizontal, words::browser::preview::volume, decibelsToFaderPosition (Previewer::defaultDecibels))
{
    setOpaque (true); // it fills itself, so what is behind it needn't repaint with it
    setTitle (words::browser::titles::browser);

    // Its icon gives it the keys (and a screen reader its name), not its search field, so that Space plays on; Tab goes on into
    // its parts.
    setWantsKeyboardFocus (true);

    searchField.setTitle (words::browser::titles::searchSoundsInstruments);
    searchField.setTooltip (words::browser::tooltips::typeToFindSounds);
    searchField.setFont (juce::FontOptions (TextSize::body));
    searchField.addListener (this);
    searchField.onNavigationKey = [this] (const juce::KeyPress& key)
    {
        if (key != juce::KeyPress::downKey)
            return false;

        focusTreeAfterSearch(); // to the newest text's results, which are milliseconds away
        return true;
    };

    // Each level so far in as VS Code's trees; the rows draw their own chevrons, in its sizes (Node::paintItem()).
    tree->setTitle (words::browser::titles::soundsInstrumentsAnd);
    tree->setRootItemVisible (false);
    tree->setIndentSize (SideBar::indent);
    tree->setOpenCloseButtonsVisible (false);
    tree->setDefaultOpenness (false);
    tree->setMultiSelectEnabled (false);
    tree->setColour (juce::TreeView::selectedItemBackgroundColourId, juce::Colours::transparentBlack); // the rows paint it
    // The tree takes the keys itself: one stop for Tab, not two, as JUCE's tree and its viewport would each take the keys.
    // JUCE workaround W20 (docs/juce-workarounds.md).
    tree->getViewport()->setWantsKeyboardFocus (false);

    setButtonIntent (previewButton, ButtonIntent::toggle);
    previewButton.setClickingTogglesState (true);
    previewButton.setToggleState (isPreviewOn(), juce::dontSendNotification);
    previewButton.setTooltip (words::browser::tooltips::playsEachSoundAs);
    previewButton.onClick = [this]
    {
        settings.set (Settings::browserPreview, previewButton.getToggleState());

        if (! previewButton.getToggleState())
            previewer.stop();

        tree->repaint();
        repaint (statusArea);
    };

    showAsDecibels (volumeFader);
    volumeFader.setValue (settings.get (Settings::browserPreviewVolume, previewer.getVolume()), juce::dontSendNotification);
    volumeFader.setTooltip (words::browser::tooltips::howLoudSoundsPlay (formatDecibels (Previewer::defaultDecibels)));
    volumeFader.onValueChange = [this]
    {
        previewer.setVolume ((float) volumeFader.getValue());
        settings.set (Settings::browserPreviewVolume, volumeFader.getValue());
    };

    // Escape during a drag: the fader shows the level from before, which the previews take again.
    volumeFader.onDragCancelled = [this] { volumeFader.onValueChange(); };
    previewer.setVolume ((float) volumeFader.getValue());

    // The filters under the search, what each offers as the search and the others leave it, counted in the background as a
    // menu is to open, and Clear. What shows changing (the search's words, the filters, the index) cancels a count still
    // under way: its menu doesn't open.
    filterBar.askOptions = [this] (std::function<void (FilterOptions)> then)
    { model.startFilterOptions (searchField.getText(), filters, std::move (then)); };
    filterBar.onChange = [this] (const BrowserFilters& changed) { setFilters (changed); };
    filterBar.onClear = [this] { clearFiltersAndSearch(); };

    swapStrip = std::make_unique<SwapStrip> (*this);
    addChildComponent (*swapStrip); // while a swap is open

    for (auto* c : std::initializer_list<juce::Component*> { &title, &searchField, &filterBar, tree.get(), &previewButton, &volumeFader })
        addAndMakeVisible (c);

    treeHover = std::make_unique<TreeHover> (*this);

    addChildComponent (soundView); // while a sound is selected

    // Search finds more once the index of the sounds is ready, and the filters count what it found.
    library.onIndexChanged = [this]
    {
        if (auto* later = holdBack())
        {
            later->index = true;
            return;
        }

        model.cancelFilterOptions(); // counted in the index before
        searchShown.clear();         // the rows shown are of the index before: the same text finds them again

        if (! filters.isEmpty())
            rebuildPlaces(); // listed again from this index, what was being listed from the one before cancelled

        if (searchField.getText().trim().isNotEmpty())
            updateSearch (true);

        // A folder being read from the disk, listed anew: from this index, if it holds the folder whole now (not a swap's
        // presets' root, whose rows are set from its own listing). Each still among them as its turn comes (one listed before
        // may have taken another away), with what waited for it kept; nothing that waited run here, in the middle of the
        // change.
        for (auto* row : std::vector<Node*> (openingRows.begin(), openingRows.end()))
        {
            if (! openingRows.count (row) || dynamic_cast<RootNode*> (row) != nullptr)
                continue;

            auto waiting = std::exchange (row->afterFill, {}); // emptied, not moved from: more is added to it below
            row->listAnew();

            for (auto& then : waiting)
                row->afterFill.push_back (std::move (then));
        }

        // The devices' rows as many presets as the index counts now, and Other Presets as it holds now.
        refreshDevices();
        refreshOtherPresets();

        // The rows of a preset renamed or deleted, listed again once the index has it so.
        relistMovedPresets();

        // A preset just saved, shown where it belongs, selected, once the index has it (another change of it, a folder
        // patched, may come first).
        if (revealWhenIndexed.has_value() && library.getWholeIndex()->find (revealWhenIndexed->getFullPathName()).has_value())
            reveal (*std::exchange (revealWhenIndexed, std::nullopt));
    };

    soundPack.addChangeListener (this);
    deviceFolders = model.getDeviceFolders();
    rebuildPlaces();
    lookAndFeelChanged();
}

Browser::~Browser()
{
    soundPack.removeChangeListener (this);
    library.onIndexChanged = nullptr;
    model.cancelSearch(); // which would call back into it
    model.cancelFilterOptions();
    model.cancelFilteredPlaces();

    // What a swap tried stays, as anything else that changes the song leaves it.
    if (swap != nullptr && swap->isOpen())
        swap->keep();

    // The folders open now open again next time: as they were without the filters, if any are set.
    settings.set (Settings::browserOpenness, writeOpenRows (openUnfiltered.has_value() ? *openUnfiltered : placesRoot->rowsOpen)
                                                 ->toString (juce::XmlElement::TextFormat().singleLine().withoutHeader()));

    if (nameField != nullptr)
        nameField->finished = true; // nothing is named as it goes

    tree->setRootItem (nullptr);
}

juce::TreeView& Browser::getTree() noexcept
{
    return *tree;
}

//==============================================================================
void Browser::addRows (juce::TreeViewItem& parent, const BrowserContents& contents)
{
    if (contents.offersSoundPack)
        parent.addSubItem (new SoundPackNode (*this));

    for (const auto& place : contents.places)
        parent.addSubItem (new PlaceNode (*this, place));

    for (const auto& item : contents.items)
        parent.addSubItem (new ItemNode (*this, item, contents.getPresets (item)));

    for (const auto& message : getMessages (contents))
        parent.addSubItem (new MessageNode (*this, message));

    if (contents.offersPlugins)
        parent.addSubItem (new GetMoreNode (*this));

    if (contents.offersSoundPacks)
        parent.addSubItem (new GetMoreSoundPacksNode (*this));
}

juce::StringArray Browser::getMessages (const BrowserContents& contents) const
{
    auto messages = contents.messages;

    if (const auto* scan = commandRegistry != nullptr ? commandRegistry->find ("options.scanPlugins") : nullptr;
        scan != nullptr && contents.findsNoPlugins)
        messages.add (words::browser::texts::noPlugins (getCurrentName (*scan)));

    return messages;
}

void Browser::updateRows (juce::TreeViewItem& parent, const BrowserContents& contents)
{
    // The rows it should have, in addRows()' order, by their unique names (the nodes' getUniqueName()): those that went,
    // gone; those that stay, kept as they are (selected, open), moved where they go now; those that came, made where they
    // go. Nothing made, moved or taken away where nothing differs.
    enum class Kind
    {
        pack,
        place,
        item,
        message,
        getMore,
        getMoreSoundPacks
    };

    struct Wanted
    {
        juce::String name;
        Kind kind;
        size_t index;
    };

    const auto messages = getMessages (contents);
    std::vector<Wanted> wanted;
    wanted.reserve (contents.places.size() + contents.items.size() + (size_t) messages.size() + 2);

    if (contents.offersSoundPack)
        wanted.push_back ({ "soundPack", Kind::pack, 0 });

    for (size_t i = 0; i < contents.places.size(); ++i)
        wanted.push_back ({ "place:" + contents.places[i].getKey(), Kind::place, i }); // not user text: a row's key

    for (size_t i = 0; i < contents.items.size(); ++i)
        wanted.push_back ({ contents.items[i].getKey(), Kind::item, i });

    for (int i = 0; i < messages.size(); ++i)
        wanted.push_back ({ "message:" + messages[i], Kind::message, (size_t) i }); // not user text: a row's key

    if (contents.offersPlugins)
        wanted.push_back ({ "getMorePlugins", Kind::getMore, 0 });

    if (contents.offersSoundPacks)
        wanted.push_back ({ "getMoreSoundPacks", Kind::getMoreSoundPacks, 0 });

    std::set<juce::String> wantedNames;

    for (const auto& each : wanted)
        wantedNames.insert (each.name);

    for (int i = parent.getNumSubItems(); --i >= 0;)
        if (! wantedNames.count (parent.getSubItem (i)->getUniqueName()))
            parent.removeSubItem (i);

    // What its root's state says is open of the rows that went, forgotten.
    auto* root = findRoot (parent);
    const auto path = getPath (parent);

    if (root != nullptr && ! root->rowsOpen.getOpenWithin (path).empty())
    {
        juce::StringArray names;

        for (const auto& each : wanted)
            names.add (each.name);

        root->rowsOpen.keepOpenOf (path, names);
    }

    // A device's row that stays holds as many presets as it does now.
    const auto keep = [&contents] (juce::TreeViewItem* row)
    {
        if (auto* kept = dynamic_cast<ItemNode*> (row))
            kept->setPresets (contents.getPresets (kept->item));
    };

    for (int i = 0; i < (int) wanted.size(); ++i)
    {
        const auto& each = wanted[(size_t) i];

        if (i < parent.getNumSubItems() && parent.getSubItem (i)->getUniqueName() == each.name)
        {
            keep (parent.getSubItem (i));
            continue;
        }

        // One that stays, further down: moved here, as it is.
        auto moved = false;

        for (int j = i + 1; j < parent.getNumSubItems() && ! moved; ++j)
        {
            if (auto* row = parent.getSubItem (j); row->getUniqueName() == each.name)
            {
                // An open row put back in is opened again by the tree (TreeViewItem::addSubItem()), which lists it anew:
                // nothing open within it stays.
                if (root != nullptr && row->isOpen())
                {
                    auto rowPath = path;
                    rowPath.add (each.name);
                    root->rowsOpen.setOpen (rowPath, false);
                    root->rowsOpen.setOpen (rowPath, true);
                }

                parent.removeSubItem (j, false);
                parent.addSubItem (row, i);
                keep (row);
                moved = true;
            }
        }

        if (moved)
            continue;

        juce::TreeViewItem* made = nullptr;

        switch (each.kind)
        {
            case Kind::pack:
                made = new SoundPackNode (*this);
                break;
            case Kind::place:
                made = new PlaceNode (*this, contents.places[each.index]);
                break;
            case Kind::item:
                made = new ItemNode (*this, contents.items[each.index], contents.getPresets (contents.items[each.index]));
                break;
            case Kind::message:
                made = new MessageNode (*this, messages[(int) each.index]);
                break;
            case Kind::getMore:
                made = new GetMoreNode (*this);
                break;
            case Kind::getMoreSoundPacks:
                made = new GetMoreSoundPacksNode (*this);
                break;
        }

        parent.addSubItem (made, i);
    }
}

juce::int64 Browser::countRowsMade() noexcept
{
    return Node::rowsMade.load();
}

int Browser::lookAgainAtOpenFolders (bool cameToFront)
{
    // Every open folder of the rows shown, those in view first, as many as mostLookedAgain, each at most once in
    // lookAgainMilliseconds: what changed in it outside Phazite since, brought up to date in place. Phazite come to the
    // front (the user back from Explorer, where they may have just changed it), those in view whatever their last look.
    // Nothing read here: each is read on a listing thread.
    std::vector<Node*> open;
    std::function<void (juce::TreeViewItem*)> collect = [&collect, &open] (juce::TreeViewItem* item)
    {
        if (item == nullptr || ! item->isOpen())
            return;

        if (auto* node = dynamic_cast<Node*> (item); node != nullptr && node->filled && node->checker != nullptr)
            open.push_back (node);

        for (int i = 0; i < item->getNumSubItems(); ++i)
            collect (item->getSubItem (i));
    };

    collect (tree->getRootItem());

    const auto* viewport = tree->getViewport();
    const auto top = viewport->getViewPositionY(), bottom = top + viewport->getViewHeight();
    const auto inView = [top, bottom] (const Node* node)
    {
        const auto area = const_cast<Node*> (node)->getItemPosition (false);
        return area.getBottom() >= top && area.getY() <= bottom;
    };

    std::stable_partition (open.begin(), open.end(), inView);

    auto looked = 0;
    const auto now = devices::Clock::getMilliseconds();

    for (auto* node : open)
    {
        if (looked >= mostLookedAgain)
            break;

        const auto always = cameToFront && inView (node);

        if (! always && now - node->checkedAt < lookAgainMilliseconds)
            continue;

        node->lookAgain (always);
        ++looked;
    }

    return looked;
}

void Browser::queueKey (const juce::KeyPress& key, Node* row)
{
    queuedKey = { key, row, devices::Clock::getMilliseconds() };
}

void Browser::dropQueuedKey()
{
    queuedKey = {};
    ++keyGeneration;
}

void Browser::userActed()
{
    // What waited for rows to come is for what the user looked at before: dropped.
    dropQueuedKey();

    for (auto* root : { placesRoot.get(), searchRoot.get(), swapRoot.get() })
    {
        if (root != nullptr)
        {
            root->rowWaited.clear();
            root->scrollWaited.reset();
        }
    }
}

void Browser::scrolledByHand()
{
    for (auto* root : { placesRoot.get(), searchRoot.get(), swapRoot.get() })
        if (root != nullptr)
            root->scrollWaited.reset();
}

void Browser::replayQueuedKey()
{
    const auto queued = std::exchange (queuedKey, {});

    if (! queued.key.has_value() || devices::Clock::getMilliseconds() - queued.at > keyWaitMilliseconds)
        return; // none, or waited for too long: it would act on what the user no longer looks at

    juce::MessageManager::callAsync (
        [safeThis = juce::Component::SafePointer<Browser> (this), key = *queued.key, generation = keyGeneration]
        {
            if (safeThis != nullptr && safeThis->keyGeneration == generation)
                safeThis->tree->keyPressed (key);
        });
}

Browser::RootNode* Browser::findRoot (juce::TreeViewItem& row) const
{
    auto* top = &row;

    while (top->getParentItem() != nullptr)
        top = top->getParentItem();

    return dynamic_cast<RootNode*> (top);
}

void Browser::noteOpenness (Node& row, bool isOpen)
{
    // Opened, a row is open in its root's rows open, with what they ask of its rows (brought to them as they come); closed,
    // what was open within it is forgotten, as its rows go.
    if (auto* root = findRoot (row))
        root->rowsOpen.setOpen (getPath (row), isOpen);
}

void Browser::noteSelected (Node& row)
{
    // The row its root waited to select, come: selected as asked, not by the user. Any other: the user moved the
    // selection, or the browser did for them (Down onto the first row, a reveal): what waited for rows is dropped.
    if (auto* root = findRoot (row); root != nullptr && ! root->rowWaited.isEmpty() && root->rowWaited == getPath (row))
        root->rowWaited.clear();
    else
        userActed();
}

void Browser::rowsCame (Node& folder)
{
    if (auto* root = findRoot (folder))
    {
        showState (*root, folder, getPath (folder));
        selectWaiting (*root);

        // The view scrolled to where the root waits to be, once the tree is done changing (rows may come in the middle of
        // a change, as a folder opens).
        if (root->scrollWaited.has_value() && ! std::exchange (scrollPosted, true))
            juce::MessageManager::callAsync (
                [safeThis = juce::Component::SafePointer<Browser> (this)]
                {
                    if (safeThis == nullptr)
                        return;

                    safeThis->scrollPosted = false;

                    if (auto* shown = dynamic_cast<RootNode*> (safeThis->tree->getRootItem()))
                        safeThis->scrollWaiting (*shown);
                });
    }
}

void Browser::showState (RootNode& root, Node& folder, const RowPath& path)
{
    // A folder's rows brought to its root's rows open: those they name opened (their own rows brought to them as they
    // come), the others closed; and what they name of rows the folder doesn't hold, forgotten. A folder still being read
    // keeps what is asked of its rows until they are in. Its rows' names are asked only where some are to be open.
    if (folder.reading)
        return;

    const auto open = root.rowsOpen.getOpenWithin (path);
    juce::StringArray names;

    if (! open.empty())
    {
        for (int i = 0; i < folder.getNumSubItems(); ++i)
            names.add (folder.getSubItem (i)->getUniqueName());

        root.rowsOpen.keepOpenOf (path, names);
    }

    for (int i = 0; i < folder.getNumSubItems(); ++i)
    {
        auto* row = folder.getSubItem (i);
        const auto* named = open.empty() ? nullptr : findOpenRow (open, names[i]);

        if (named == nullptr)
        {
            if (row->isOpen())
                row->setOpen (false);

            continue;
        }

        if (! row->isOpen())
        {
            row->setOpen (true); // its rows, as they come (rowsCame())
            continue;
        }

        if (auto* node = dynamic_cast<Node*> (row))
        {
            auto inside = path;
            inside.add (names[i]);
            showState (root, *node, inside);
        }
    }
}

void Browser::selectWaiting (RootNode& root)
{
    // The row the root waits to select, once it is in (noteSelected() takes it from the root).
    if (! root.rowWaited.isEmpty())
        if (auto* row = findRow (root, root.rowWaited))
            row->setSelected (true, true); // one row at a time: nothing else selected meanwhile stays
}

TreeState Browser::getTreeState() const
{
    TreeState state;

    if (auto* root = dynamic_cast<RootNode*> (tree->getRootItem()))
    {
        state.open = root->rowsOpen;
        state.selected = root->rowWaited;

        if (auto* selected = tree->getSelectedItem (0))
            state.selected = getPath (*selected);
    }

    // Where the view waits to be scrolled to, while it does (its rows still to come keep it short of it), unless it was
    // moved by hand since; else where it is.
    state.scroll = tree->getViewport()->getViewPositionY();

    if (auto* root = dynamic_cast<RootNode*> (tree->getRootItem());
        root != nullptr && root->scrollWaited.has_value() && (! root->scrolledTo.has_value() || *root->scrolledTo == state.scroll))
        state.scroll = *root->scrollWaited;

    return state;
}

void Browser::scrollWaiting (RootNode& root)
{
    // Only the root shown has a view; one moved since the last try was moved by hand, and keeps its place.
    if (! root.scrollWaited.has_value() || tree->getRootItem() != &root)
        return;

    const auto* viewport = tree->getViewport();

    if (root.scrolledTo.has_value() && viewport->getViewPositionY() != *root.scrolledTo)
    {
        root.scrollWaited.reset();
        root.scrolledTo.reset();
        return;
    }

    scrollTreeTo (*root.scrollWaited);
    root.scrolledTo = viewport->getViewPositionY();

    if (*root.scrolledTo == *root.scrollWaited)
    {
        root.scrollWaited.reset();
        root.scrolledTo.reset();
    }
}

void Browser::showTreeState (const TreeState& state)
{
    // At once, as far as the rows there go; what a folder still being read is to show comes with its rows, and the view goes
    // on to where it was as they come (rowsCame()).
    if (auto* root = dynamic_cast<RootNode*> (tree->getRootItem()))
    {
        tree->clearSelectedItems();
        root->rowsOpen = state.open;
        root->rowWaited = state.selected;
        root->scrollWaited = state.scroll;
        root->scrolledTo.reset();
        showState (*root, *root, {});
        selectWaiting (*root);
        scrollWaiting (*root);
        return;
    }

    scrollTreeTo (state.scroll);
}

void Browser::rebuildPlaces()
{
    if (auto* later = holdBack())
    {
        placesPending = later->places = true;
        return;
    }

    // With filters set, the places of the index are gone through on the library's thread: the tree shows the places it
    // showed until the newest filters' are in, then those, whole, never a mix. What waits for the rows (Enter, Down, a
    // swap's end) waits for them too (afterSearch()).
    if (! filters.isEmpty())
    {
        placesPending = true;
        model.startFilteredPlaces (filters,
                                   [this] (BrowserModel::FilteredPlaces found)
                                   {
                                       if (auto* later = holdBack()) // still pending: listed again then
                                       {
                                           later->places = true;
                                           return;
                                       }

                                       placesPending = false;
                                       listedPlaces = std::move (found); // what the new places' rows list, as they open
                                       showPlaces (listedPlaces.places);
                                       runWhenSearchShown();
                                   });
        return;
    }

    model.cancelFilteredPlaces();
    placesPending = false;
    listedPlaces = {};
    showPlaces (model.getPlaces());
    runWhenSearchShown();
}

BrowserContents Browser::getPlaceContents (const BrowserPlace& place) const
{
    // As listed with the filters of the places the tree shows: what they were listed with, or for a collection under
    // Collections (a list of the user's own), its sounds with those filters' values.
    if (const auto found = listedPlaces.contents.find (place.getKey()); found != listedPlaces.contents.end())
        return found->second;

    return model.getContents (place, listedPlaces.filters);
}

void Browser::showPlaces (std::vector<BrowserPlace> places)
{
    // Folders open now stay open; at first, those open when Phazite last closed, or else Phazite's sounds. While the places
    // show, the tree's state carries over to the new rows (TreeState.h): the row selected is selected again as its row comes,
    // and the view goes back to where it was as rows come; else a row waiting to be selected waits on among them.
    std::optional<OpenRows> open;
    RowPath waiting;
    std::optional<int> scroll;

    if (placesRoot != nullptr)
    {
        open = placesRoot->rowsOpen;
        waiting = placesRoot->rowWaited;

        if (tree->getRootItem() == placesRoot.get())
        {
            const auto state = getTreeState();
            waiting = state.selected;
            scroll = state.scroll;
        }
    }
    else if (const auto saved = devices::parseOutsideXml (settings.get (Settings::browserOpenness)))
    {
        open = readOpenRows (*saved);
    }

    auto root = std::make_unique<RootNode> (*this);
    PlaceNode* sounds = nullptr;

    for (auto& place : places)
    {
        const auto isSounds = place.kind == BrowserPlace::Kind::sounds;
        auto* node = new PlaceNode (*this, std::move (place));
        root->addSubItem (node);

        if (isSounds)
            sounds = node;
    }

    const auto showing = placesRoot == nullptr || tree->getRootItem() == placesRoot.get();

    if (showing)
    {
        // The rows before go while the tree still has them, so that it lets go of what shows each: of one the mouse holds, it
        // keeps that otherwise, which reads the row once it is gone. JUCE workaround W102 (docs/juce-workarounds.md).
        if (placesRoot != nullptr)
            placesRoot->clearSubItems();

        tree->setRootItem (nullptr);
    }

    placesRoot = std::move (root);
    placesRoot->rowWaited = waiting;

    if (open.has_value())
    {
        placesRoot->rowsOpen = *open;
        showState (*placesRoot, *placesRoot, {});
    }
    else if (sounds != nullptr)
    {
        sounds->setOpen (true);
    }

    if (showing && searchField.getText().trim().isEmpty())
    {
        tree->setRootItem (placesRoot.get());
        selectWaiting (*placesRoot);

        if (scroll.has_value())
        {
            placesRoot->scrollWaited = scroll;
            scrollWaiting (*placesRoot);
        }
    }
}

bool Browser::isRowHeld() const
{
    const auto& mice = juce::Desktop::getInstance().getMouseSources();
    return isDragAndDropActive()
           || std::any_of (mice.begin(), mice.end(),
                           [this] (const juce::MouseInputSource& mouse) { return findHeldIn (*tree, mouse) != nullptr; });
}

bool Browser::movesRowHeld (const Node& folder) const
{
    // Its rows come after its own: they move those further down. (So one opened by the click that holds it shows its rows at
    // once.)
    const auto& mice = juce::Desktop::getInstance().getMouseSources();
    return folder.getOwnerView() == tree.get()
           && std::any_of (mice.begin(), mice.end(),
                           [this, y = folder.getItemPosition (true).getY()] (const juce::MouseInputSource& mouse)
                           {
                               const auto* held = findHeldIn (*tree, mouse);
                               return held != nullptr && y < tree->getLocalPoint (held, juce::Point<int>()).y;
                           });
}

Browser::HeldBack* Browser::holdBack()
{
    if (! isRowHeld())
        return nullptr;

    if (! heldBack.has_value())
        heldBack = HeldBack(); // not emplace(): Clang won't have it of a class nested here whose members have defaults

    return &*heldBack;
}

void Browser::listHeldBack()
{
    if (! heldBack.has_value() || isRowHeld())
        return;

    // The folders' rows first, as the rest may list them anew. One may go as another's come (~Node()).
    while (! heldBack->folders.empty())
        heldBack->folders.extract (heldBack->folders.begin()).value()->setRowsHeldBack();

    const auto waited = *std::exchange (heldBack, std::nullopt);

    if (waited.index)
        library.onIndexChanged();

    if (waited.places)
        rebuildPlaces();

    if (waited.search)
        updateSearch (true);

    for (const auto kind : waited.kinds)
        refreshPlace (kind);
}

void Browser::refreshPlace (BrowserPlace::Kind kind)
{
    // Later: what asked may be one of the rows this replaces, such as a favorite unstarred in Favorites.
    juce::MessageManager::callAsync (
        [safeThis = juce::Component::SafePointer<Browser> (this), kind]
        {
            if (safeThis == nullptr || safeThis->placesRoot == nullptr)
                return;

            if (auto* later = safeThis->holdBack())
            {
                later->kinds.insert (kind);
                return;
            }

            // While filters are set, every place's count may have changed with it.
            if (! safeThis->filters.isEmpty())
            {
                safeThis->rebuildPlaces();
                return;
            }

            // Listed anew, its folders open now open again (Node::listAnew()), and the row selected in it selected again as
            // its row comes, the view where it was (the tree's state, as around a swap), while the places show.
            auto& root = *safeThis->placesRoot;
            const auto shown = safeThis->tree->getRootItem() == &root;
            const auto before = shown ? std::optional<TreeState> (safeThis->getTreeState()) : std::nullopt;
            auto listed = false;

            const auto reopen = [kind, &listed] (juce::TreeViewItem* item)
            {
                if (auto* place = dynamic_cast<PlaceNode*> (item); place != nullptr && place->place.kind == kind && place->isOpen())
                {
                    place->listAnew();
                    listed = true;
                }
            };

            // The places at the top, and the collections under "Collections".
            for (int i = 0; i < root.getNumSubItems(); ++i)
            {
                auto* place = root.getSubItem (i);
                reopen (place);

                if (auto* holder = dynamic_cast<PlaceNode*> (place);
                    holder != nullptr && holder->place.kind == BrowserPlace::Kind::collections)
                    for (int j = 0; j < holder->getNumSubItems(); ++j)
                        reopen (holder->getSubItem (j));
            }

            if (listed && before.has_value())
                safeThis->showTreeState (*before);
        });
}

void Browser::refreshDevices()
{
    // Instruments and Effects open, without filters (with them, they don't show): brought up to date in place, so that what
    // is open within them stays.
    if (placesRoot == nullptr || ! listedPlaces.filters.isEmpty())
        return;

    for (int i = 0; i < placesRoot->getNumSubItems(); ++i)
        if (auto* place = dynamic_cast<PlaceNode*> (placesRoot->getSubItem (i));
            place != nullptr && place->isOpen() && place->filled
            && (place->place.kind == BrowserPlace::Kind::instruments || place->place.kind == BrowserPlace::Kind::effects))
            updateRows (*place, model.getContents (place->place));
}

void Browser::refreshOtherPresets()
{
    // Without filters: Other Presets shows while it holds any (the places listed again where it came or went), and holds
    // what no device's row lists (its rows listed again where the devices changed: a plug-in scanned, whose folder it held,
    // shows under the plug-in's row now). The places' open folders stay open.
    if (placesRoot == nullptr || ! filters.isEmpty() || ! listedPlaces.filters.isEmpty())
        return;

    const auto folders = model.getDeviceFolders();
    const auto devicesChanged = std::exchange (deviceFolders, folders) != folders;
    juce::StringArray shown, wanted;

    for (int i = 0; i < placesRoot->getNumSubItems(); ++i)
        shown.add (placesRoot->getSubItem (i)->getUniqueName());

    for (const auto& place : model.getPlaces())
        wanted.add ("place:" + place.getKey()); // not user text: a row's key

    if (shown != wanted)
        rebuildPlaces();
    else if (devicesChanged)
        refreshPlace (BrowserPlace::Kind::otherPresets);
}

void Browser::textEditorTextChanged (juce::TextEditor&)
{
    // Typed on after Enter or Down: the field keeps the keys, and the results to come don't take them. A filter's menu still
    // waiting for its counts doesn't open: they were of the words before.
    focusWhenShown = false;
    userActed(); // text typed: a key or a selection waiting for rows is dropped
    model.cancelFilterOptions();
    updateSearch();
    showFilters(); // Clear, while the search has words
}

void Browser::showFilters()
{
    const auto before = filterBar.getHeight();
    filterBar.show (filters, searchField.getText().trim().isNotEmpty());

    if (filterBar.getHeightForWidth (filterBar.getWidth()) != before)
        resized();
}

void Browser::setFilters (const BrowserFilters& changed)
{
    if (changed == filters)
        return;

    // The folders open without filters, kept while they are set, open again once they are all taken away.
    if (filters.isEmpty() && ! changed.isEmpty() && placesRoot != nullptr)
        openUnfiltered = placesRoot->rowsOpen;

    model.cancelFilterOptions(); // counted for the filters before
    filters = changed;
    showFilters();
    rebuildPlaces();

    if (filters.isEmpty() && openUnfiltered.has_value())
    {
        placesRoot->rowsOpen = std::move (*openUnfiltered);
        openUnfiltered.reset();
        showState (*placesRoot, *placesRoot, {});
    }

    if (searchField.getText().trim().isNotEmpty())
        updateSearch();

    selectionMoved();
}

void Browser::clearFiltersAndSearch()
{
    searchField.setText ({}, false);
    setFilters ({});
    updateSearch();
    showFilters();
}

void Browser::updateSearch (bool again)
{
    const auto query = searchField.getText().trim();

    // The places; or while a device's presets are swapped, they alone.
    if (query.isEmpty())
    {
        model.cancelSearch();
        searchPending = false;
        tree->setRootItem (swapRoot != nullptr ? swapRoot.get() : placesRoot.get());
        runWhenSearchShown();
        return;
    }

    // The rows of the same search, as they were (the search before a swap, back as it ends, its row selected again).
    if (! again && query == searchShown && filters == filtersShown && searchRoot->getNumSubItems() > 0)
    {
        model.cancelSearch();
        searchPending = false;
        tree->setRootItem (searchRoot.get());
        runWhenSearchShown();
        return;
    }

    // In the background, so that no key typed waits for it, each search cancelling the one before (known bug 128).
    searchPending = true;
    model.startSearch (query, filters,
                       [this, query, searched = filters] (const BrowserContents& found)
                       {
                           if (auto* later = holdBack()) // still pending: looked for again then
                           {
                               later->search = true;
                               return;
                           }

                           searchRoot->clearSubItems();
                           searchRoot->rowsOpen = {}; // new rows, none open
                           addRows (*searchRoot, found);
                           searchShown = query;
                           filtersShown = searched;
                           tree->setRootItem (searchRoot.get());
                           searchPending = false;
                           runWhenSearchShown();
                       });
}

void Browser::afterSearch (std::function<void()> then)
{
    if (! isWaitingForRows())
    {
        then();
        return;
    }

    whenSearchShown = [before = std::move (whenSearchShown), then = std::move (then)]
    {
        if (before != nullptr)
            before();

        then();
    };
}

void Browser::runWhenSearchShown()
{
    // Once the search's results and the filters' places are both in.
    if (isWaitingForRows())
        return;

    if (const auto then = std::exchange (whenSearchShown, nullptr))
        then();

    if (std::exchange (focusWhenShown, false))
        focusTree();

    // A key pressed while they came: on them now (later, on the message loop), if it is still wanted.
    if (queuedKey.key.has_value() && queuedKey.row == nullptr)
        replayQueuedKey();
}

void Browser::focusTreeAfterSearch()
{
    if (isWaitingForRows())
        focusWhenShown = true;
    else
        focusTree();
}

void Browser::textEditorReturnKeyPressed (juce::TextEditor&)
{
    focusTreeAfterSearch(); // the newest text's results, which are milliseconds away
}

void Browser::focusSearch()
{
    searchField.grabKeyboardFocus();
    searchField.selectAll();
}

void Browser::focusTree()
{
    // The first row that can be selected (swapping, the first it can try), unless one is.
    if (tree->getNumSelectedItems() == 0)
    {
        if (auto* first = findFirstRow())
        {
            first->setSelected (true, true);
            tree->scrollToKeepItemVisible (first);
        }
    }

    tree->grabKeyboardFocus();

    if (auto* node = dynamic_cast<Node*> (tree->getSelectedItem (0)))
        if (const auto* item = node->getItem())
            preview (*item);
}

Browser::Node* Browser::findFirstRow() const
{
    Node* first = nullptr;

    for (int row = 0; row < tree->getNumRowsInTree(); ++row)
    {
        auto* node = dynamic_cast<Node*> (tree->getItemOnRow (row));

        if (node == nullptr || ! node->canBeSelected())
            continue;

        if (! isSwapping())
            return node;

        if (const auto* item = node->getItem(); item != nullptr && canTryInSwap (*item))
            return node;

        if (first == nullptr)
            first = node;
    }

    return first;
}

void Browser::textEditorEscapeKeyPressed (juce::TextEditor&)
{
    if (isSwapping())
        putBackSwap();
    else
        searchField.setText ({}, true);
}

void Browser::changeListenerCallback (juce::ChangeBroadcaster*)
{
    // Once Phazite Sounds are installed, updated or gone, their place lists what is there, and search and the filters find it.
    if (soundPackWatch.haveFilesChanged())
    {
        stopSoundOf (soundPack);
        model.soundPackChanged();
        library.refresh();
        refreshPlace (BrowserPlace::Kind::sounds);
    }

    tree->repaint(); // the download's row
}

//==============================================================================
bool Browser::place (const LibraryItem& item)
{
    // Swapping, Enter or a double-click keeps it, tried first if it wasn't yet; a preset whose sound pack isn't here offers
    // the pack first, and is tried and kept once it is in, if the swap is still open (ui/input/PresetPick.h).
    if (isSwapping())
    {
        if (! canTryInSwap (item))
            return false;

        if (item.preset.has_value() && item.preset->pack.isNotEmpty() && needsPackOffer (item.file))
        {
            const juce::Component::SafePointer<Browser> safeThis (this);
            return pickPreset (projectContext, item.file,
                               [safeThis, item]
                               {
                                   if (safeThis == nullptr || ! safeThis->isSwapping())
                                       return false;

                                   safeThis->swap->tryFile (item.file);
                                   safeThis->noteUsed (item);
                                   safeThis->keepSwap();
                                   return true;
                               })
                   != PresetPick::refused;
        }

        if (swap->getTried() != item.file)
            swap->tryFile (item.file);

        noteUsed (item);
        keepSwap();
        return true;
    }

    if (onPlace == nullptr)
        return false;

    // A preset offered its pack is noted once it is put, after the pack is in; never, if the offer is cancelled.
    const juce::Component::SafePointer<Browser> safeThis (this);
    const auto picked = onPlace (item,
                                 [safeThis, item]
                                 {
                                     if (safeThis != nullptr)
                                         safeThis->noteUsed (item);
                                 });

    // A sound or a MIDI file is noted once its import has put it into the song (notePlaced()).
    if (picked == PresetPick::put && item.kind != LibraryItem::Kind::sound && item.kind != LibraryItem::Kind::midi)
        noteUsed (item);

    return picked != PresetPick::refused;
}

void Browser::notePlaced (const juce::File& file)
{
    if (const auto item = library.findItem (file.getFullPathName()))
        noteUsed (*item);
}

void Browser::notePlacedLater (const juce::String& key)
{
    if (const auto item = library.findItem (key))
        noteUsed (*item);
}

void Browser::noteUsed (const LibraryItem& item)
{
    library.noteUsed (item);
    refreshPlace (BrowserPlace::Kind::recent);

    if (onUsed != nullptr)
        onUsed (item);
}

void Browser::dragOperationEnded (const juce::DragAndDropTarget::SourceDetails& details)
{
    // Dropped where it went into the song.
    if (wasPlaced (details.description))
        if (const auto item = library.findItem (getDraggedKey (details.description)))
            noteUsed (*item);
}

void Browser::preview (const LibraryItem& item)
{
    // Swapping, it plays in place instead, through the track, whether previews are on or not: that is the swap.
    if (isSwapping())
    {
        previewer.stop();

        // Not one whose sound pack isn't here, which Enter offers (place()).
        if (canTryInSwap (item) && ! (item.preset.has_value() && item.preset->pack.isNotEmpty() && needsPackOffer (item.file)))
            swap->tryFile (item.file);

        swapStrip->update();
    }
    else if (BrowserModel::canPreview (item) && isPreviewOn())
    {
        previewer.play (item.file, projectContext, BrowserModel::previewsInTime (item));
    }
    else
    {
        previewer.stop();
    }

    wasPlaying = previewer.isPlaying();
    tree->repaint();
    repaint (statusArea);
}

void Browser::togglePreview (const LibraryItem& item)
{
    // A one-shot plays again from its start, as clicked again and again to hear it; a loop, which plays until something
    // stops it, stops. Swapping, a click tries it again.
    if (isSwapping() || ! isPreviewing (item) || ! previewer.isInTime())
    {
        preview (item);
        return;
    }

    previewer.stop();
    wasPlaying = false;
    tree->repaint();
    repaint (statusArea);
}

bool Browser::isPreviewing (const LibraryItem& item) const
{
    if (isSwapping())
        return item.isFile() && item.file == swap->getTried();

    return item.isFile() && item.file == previewer.getFile() && previewer.isPlaying();
}

bool Browser::isPreviewOn() const
{
    return settings.get (Settings::browserPreview);
}

void Browser::toggleFavorite (const LibraryItem& item)
{
    library.setFavorite (item, ! library.isFavorite (item));
    refreshPlace (BrowserPlace::Kind::favorites);
    tree->repaint();
}

void Browser::showMenu (const LibraryItem& item, bool canRemoveFolder)
{
    getItemMenu (item, canRemoveFolder).showMenuAsync (juce::PopupMenu::Options());
}

juce::PopupMenu Browser::getItemMenu (const LibraryItem& item, bool canRemoveFolder)
{
    const juce::Component::SafePointer<Browser> safeThis (this);
    juce::PopupMenu menu;

    if (BrowserModel::canPlace (item) && ! isSwapping())
        menu.addItem (words::browser::menu::addToTheSong,
                      [safeThis, item]
                      {
                          if (safeThis != nullptr)
                              safeThis->place (item);
                      });

    menu.addItem (library.isFavorite (item) ? words::browser::menu::removeFromFavorites : words::browser::menu::addToFavorites,
                  [safeThis, item]
                  {
                      if (safeThis != nullptr)
                          safeThis->toggleFavorite (item);
                  });

    // Its collections, each ticked while it is in it (choosing one again takes it out), and a new one with it in it.
    juce::PopupMenu collections;

    for (const auto& name : library.getCollections())
        collections.addItem (name, true, library.isInCollection (item, name),
                             [safeThis, item, name]
                             {
                                 if (safeThis == nullptr)
                                     return;

                                 auto& lib = safeThis->library;
                                 lib.setInCollection (item, name, ! lib.isInCollection (item, name));
                                 safeThis->refreshPlace (BrowserPlace::Kind::collection);
                             });

    if (collections.getNumItems() > 0)
        collections.addSeparator();

    collections.addItem (words::browser::menu::newCollection,
                         [safeThis, item]
                         {
                             if (safeThis != nullptr)
                                 safeThis->newCollection (item);
                         });
    menu.addSubMenu (words::browser::menu::addToCollection, collections);

    if (item.isFile())
        menu.addItem (getShowInFolderText(), [file = item.file] { file.revealToUser(); });

    if (canRemoveFolder)
        menu.addItem (words::browser::menu::removeFromTheBrowser,
                      [safeThis, folder = item.file]
                      {
                          if (safeThis == nullptr)
                              return;

                          safeThis->library.removeUserFolder (folder);
                          safeThis->rebuildPlaces();
                      });

    // A preset of the user's, as a collection: its name typed anew over its row, or it deleted once asked (to the recycle bin,
    // with its sounds). Phazite's own presets have neither.
    if (isUserPreset (item))
    {
        menu.addSeparator();
        menu.addItem (words::browser::menu::rename,
                      [safeThis, file = item.file]
                      {
                          if (safeThis != nullptr)
                              safeThis->renamePreset (file);
                      });
        menu.addItem (words::browser::menu::deletePreset,
                      [safeThis, file = item.file]
                      {
                          if (safeThis == nullptr)
                              return;

                          const auto name = file.getFileNameWithoutExtension();
                          juce::AlertWindow::showAsync (juce::MessageBoxOptions()
                                                            .withIconType (juce::MessageBoxIconType::QuestionIcon)
                                                            .withTitle (words::browser::asks::deletePreset (name))
                                                            .withMessage (words::browser::texts::itMovesToThe)
                                                            .withButton (buttons::deleteIt, 1)
                                                            .withButton (buttons::cancel, 0)
                                                            .withAssociatedComponent (safeThis.getComponent()),
                                                        [safeThis, file] (int chosen)
                                                        {
                                                            if (safeThis != nullptr && chosen == 1)
                                                                safeThis->deletePreset (file);
                                                        });
                      });
    }

    return menu;
}

bool Browser::isUserPreset (const LibraryItem& item) const
{
    return item.kind == LibraryItem::Kind::preset && library.getPresetsFolder() != juce::File()
           && item.file.isAChildOf (library.getPresetsFolder());
}

void Browser::renamePreset (const juce::File& preset)
{
    // Over its row: the selected one if it shows it (a preset can show in Favorites and under its device at once), else
    // the first that does.
    const juce::TreeViewItem* row = nullptr;
    const auto shows = [&preset] (juce::TreeViewItem* each)
    {
        const auto* node = dynamic_cast<Node*> (each);
        const auto* item = node != nullptr ? node->getItem() : nullptr;
        return item != nullptr && item->kind == LibraryItem::Kind::preset && item->file == preset;
    };

    if (auto* selected = tree->getSelectedItem (0); selected != nullptr && shows (selected))
        row = selected;

    for (int i = 0; i < tree->getNumRowsInTree() && row == nullptr; ++i)
        if (shows (tree->getItemOnRow (i)))
            row = tree->getItemOnRow (i);

    const juce::Component::SafePointer<Browser> safeThis (this);
    askForName (row, preset.getFileNameWithoutExtension(),
                [safeThis, preset] (const juce::String& newName)
                {
                    if (safeThis == nullptr || newName == preset.getFileNameWithoutExtension())
                        return;

                    if (const auto renamed = renameUserPreset (safeThis->library.getPresetsFolder(), preset, newName); renamed.failed())
                        safeThis->showPresetProblem (words::browser::texts::phaziteCouldntRename, renamed.getErrorMessage());
                    else
                        safeThis->presetFileChanged (preset, preset.getSiblingFile (newName.trim() + presetExtension));
                });
}

void Browser::deletePreset (const juce::File& preset)
{
    const auto deleted = deleteUserPreset (library.getPresetsFolder(), preset);

    if (deleted.failed())
        showPresetProblem (words::browser::texts::phaziteCouldntDelete, deleted.getErrorMessage());

    // Told whether or not it all went: its folder of sounds may stay when the preset went.
    presetFileChanged (preset, {});
}

void Browser::presetFileChanged (const juce::File& from, const juce::File& to)
{
    // Its place in favorites and collections follows it (its text, and so what they know it by, changed with its folder of
    // sounds); the index takes the one away and the other in, as for a preset saved (onIndexChanged then lists the places
    // again: a device's row whose count changed, search).
    if (to != juce::File())
        library.noteFileMoved (from, to);

    library.notePresetSaved (from);

    if (to != juce::File())
        library.notePresetSaved (to);

    // The rows that showed it, under a device or in a folder, listed again once the index has it so, where the count of
    // their presets alone wouldn't list them again (a rename). Not at once from the disk: a look again tells only what differs
    // from the index, which may have it so already (the patch's thread and the listing's race), and then tells nothing.
    movedPresets.emplace_back (from, to);
    relistMovedPresets();

    refreshPlace (BrowserPlace::Kind::favorites);
    refreshPlace (BrowserPlace::Kind::collection);
    refreshPlace (BrowserPlace::Kind::recent);
}

void Browser::relistMovedPresets()
{
    if (movedPresets.empty() || tree == nullptr)
        return;

    // Those the index has as they are now: the old path gone, the new one in (paths as spelled: on Windows a name changed in
    // its case alone is the same file, and the index holds it by its new spelling once its patch is in).
    const auto indexed = library.getWholeIndex();
    std::vector<juce::String> done;

    for (auto moved = movedPresets.begin(); moved != movedPresets.end();)
    {
        const auto& [from, to] = *moved;

        if (indexed->find (from.getFullPathName()).has_value()
            || (to != juce::File() && ! indexed->find (to.getFullPathName()).has_value()))
        {
            ++moved;
            continue;
        }

        done.push_back (from.getFullPathName());
        moved = movedPresets.erase (moved);
    }

    if (done.empty())
        return;

    // The folders whose rows show one of them (by its path as spelled), each listed again: not the search's results, which
    // the index's change searches again.
    std::set<Node*> folders;

    for (int i = 0; i < tree->getNumRowsInTree(); ++i)
        if (auto* node = dynamic_cast<Node*> (tree->getItemOnRow (i)))
            if (const auto* item = node->getItem(); item != nullptr && item->kind == LibraryItem::Kind::preset
                                                    && std::find (done.begin(), done.end(), item->file.getFullPathName()) != done.end())
                if (auto* parent = dynamic_cast<Node*> (node->getParentItem());
                    parent != nullptr && dynamic_cast<RootNode*> (parent) == nullptr)
                    folders.insert (parent);

    for (auto* folder : folders)
        folder->listAnew();
}

void Browser::showPresetProblem (const juce::String& heading, const juce::String& reason)
{
    juce::AlertWindow::showAsync (juce::MessageBoxOptions()
                                      .withIconType (juce::MessageBoxIconType::WarningIcon)
                                      .withTitle (heading)
                                      .withMessage (reason)
                                      .withButton (buttons::ok, 0)
                                      .withAssociatedComponent (this),
                                  nullptr);
}

juce::PopupMenu Browser::getPlaceMenu (const BrowserPlace& place)
{
    const juce::Component::SafePointer<Browser> safeThis (this);

    // A collection's: its name typed anew over its row, or it deleted, once asked (its sounds stay where they are).
    if (place.kind == BrowserPlace::Kind::collection)
    {
        juce::PopupMenu menu;
        menu.addItem (words::browser::menu::rename,
                      [safeThis, name = place.name]
                      {
                          if (safeThis == nullptr)
                              return;

                          const juce::TreeViewItem* row = nullptr;
                          auto& places = *safeThis->tree;

                          for (int i = 0; i < places.getNumRowsInTree() && row == nullptr; ++i)
                              if (auto* node = dynamic_cast<PlaceNode*> (places.getItemOnRow (i));
                                  node != nullptr && node->place.kind == BrowserPlace::Kind::collection && node->place.name == name)
                                  row = node;

                          safeThis->askForName (row, name,
                                                [safeThis, name] (const juce::String& newName)
                                                {
                                                    if (safeThis != nullptr && safeThis->library.renameCollection (name, newName))
                                                        safeThis->refreshPlace (BrowserPlace::Kind::collections);
                                                });
                      });
        menu.addItem (words::browser::menu::deleteCollection,
                      [safeThis, name = place.name]
                      {
                          if (safeThis == nullptr)
                              return;

                          juce::AlertWindow::showAsync (juce::MessageBoxOptions()
                                                            .withIconType (juce::MessageBoxIconType::QuestionIcon)
                                                            .withTitle (words::browser::asks::deleteCollection (name))
                                                            .withMessage (words::browser::texts::itsSoundsPresetsAnd)
                                                            .withButton (buttons::deleteIt, 1)
                                                            .withButton (buttons::cancel, 0)
                                                            .withAssociatedComponent (safeThis.getComponent()),
                                                        [safeThis, name] (int chosen)
                                                        {
                                                            if (safeThis == nullptr || chosen != 1)
                                                                return;

                                                            safeThis->library.removeCollection (name);
                                                            safeThis->refreshPlace (BrowserPlace::Kind::collections);
                                                        });
                      });
        return menu;
    }

    // A folder's, Phazite Sounds' and the user's folder of track presets, of containers' or of other presets, as the items'
    // are; the user's folders can go from the browser.
    const auto isFolder = place.kind == BrowserPlace::Kind::folder;
    const auto isPresets =
        (model.getShelf (place).has_value() || place.kind == BrowserPlace::Kind::otherPresets) && place.folder.isDirectory();

    if (isFolder || isPresets || (place.kind == BrowserPlace::Kind::sounds && soundPack.isInstalled()))
        return getItemMenu (library.makeFileItem (place.folder, place.folder), isFolder);

    return {};
}

void Browser::askForName (const juce::TreeViewItem* row, const juce::String& name, std::function<void (const juce::String&)> done)
{
    nameField = std::make_unique<NameField>();
    auto& field = *nameField;
    field.setTitle (words::browser::titles::name);
    field.setFont (juce::FontOptions (TextSize::body));
    setFloating (field); // over the row's own name
    field.setText (name, false);
    field.done = std::move (done);

    // Named once: Enter, or the keys going elsewhere, names it; Esc doesn't. The field goes after the key or the click that
    // ended it.
    const juce::Component::SafePointer<Browser> safeThis (this);
    const auto finish = [safeThis] (bool named)
    {
        if (safeThis == nullptr || safeThis->nameField == nullptr || std::exchange (safeThis->nameField->finished, true))
            return;

        const auto text = safeThis->nameField->getText().trim();
        auto then = safeThis->nameField->done;
        safeThis->nameField->setVisible (false);
        juce::MessageManager::callAsync (
            [safeThis]
            {
                if (safeThis != nullptr && safeThis->nameField != nullptr && safeThis->nameField->finished)
                    safeThis->nameField = nullptr;
            });

        if (named && text.isNotEmpty() && then != nullptr)
            then (text);

        if (safeThis != nullptr)
            safeThis->tree->grabKeyboardFocus();
    };

    field.onReturnKey = [finish] { finish (true); };
    field.onEscapeKey = [finish] { finish (false); };
    field.onFocusLost = [finish] { finish (true); };

    // Over its row, or the tree's first while it has none.
    auto area = tree->getBounds().withHeight (rowHeight);

    if (row != nullptr)
        area = row->getItemPosition (true).withHeight (row->getItemHeight()) + tree->getPosition();

    addAndMakeVisible (field);
    field.setBounds (area.withTrimmedLeft (SideBar::rowChevron + SideBar::chevronSize));
    field.grabKeyboardFocus();
    field.selectAll();
}

void Browser::newCollection (std::optional<LibraryItem> toAdd)
{
    // Over its row in Collections, if that is open; else at the tree's top.
    const juce::TreeViewItem* row = nullptr;

    for (int i = 0; i < tree->getNumRowsInTree() && row == nullptr; ++i)
        if (auto* node = dynamic_cast<PlaceNode*> (tree->getItemOnRow (i));
            node != nullptr && node->place.kind == BrowserPlace::Kind::newCollection)
            row = node;

    const juce::Component::SafePointer<Browser> safeThis (this);
    askForName (row, words::browser::texts::newCollection,
                [safeThis, toAdd] (const juce::String& name)
                {
                    if (safeThis == nullptr)
                        return;

                    const auto made = safeThis->library.addCollection (name);

                    if (made.isNotEmpty() && toAdd.has_value())
                        safeThis->library.setInCollection (*toAdd, made, true);

                    safeThis->refreshPlace (BrowserPlace::Kind::collections);
                });
}

//==============================================================================
bool Browser::isSwapping() const
{
    return swap != nullptr && swap->isOpen();
}

bool Browser::canTryInSwap (const LibraryItem& item) const
{
    // Not an SFZ instrument: what Swap tries is a pad's sound or a device's preset (backlog: an instrument tried in place).
    if (! isSwapping() || ! item.isFile() || item.kind == LibraryItem::Kind::folder || item.kind == LibraryItem::Kind::instrumentFile)
        return false;

    const auto [known, isNew] = triable.try_emplace (item.file.getFullPathName(), false);

    if (isNew)
        known->second = swap->canTry (item.file);

    return known->second;
}

juce::Component& Browser::getSwapStrip()
{
    return *swapStrip;
}

juce::TextEditor* Browser::getNameField() noexcept
{
    return nameField.get();
}

void Browser::startSwap (DeviceID device, int pad)
{
    // Asked again for what it swaps, it keeps what is in its place (a Swap button clicked again); asked for another, it keeps
    // what it tried first, as anything else does.
    const auto same = isSwapping() && swap->getDevice() == device && swap->getPad() == pad;

    if (swap != nullptr)
    {
        // Its sound copied into the project first (in the background): the next swap starts once it is kept, as none
        // opens meanwhile (SwapModel.h).
        const auto pending = swap->isOpen()
                             && swap->keep (
                                 [safeThis = juce::Component::SafePointer<Browser> (this), device, pad, same]
                                 {
                                     if (safeThis != nullptr && ! same)
                                         safeThis->startSwap (device, pad);
                                 });

        endSwap();

        if (pending)
            return;
    }

    endedSwapRoot = nullptr;

    if (same)
        return;

    auto& context = const_cast<ProjectContext&> (projectContext); // trying something in place changes the open project
    swap = std::make_unique<Swap> (context, device, pad);
    triable.clear();

    if (! swap->isOpen())
    {
        // Held back by another swap's keep, which copies its sounds in (SwapModel.h), only when code asks at the wrong time:
        // the window takes no click or key from that copy's start (app/InputHold.h, song/arrangement/internal/AudioWork.h),
        // and the swap asked for by what began the keep waits for it (above). Said, so that what asks so fails clearly,
        // rather than the swap it asked for being dropped without a word.
        jassert (! swap->isHeldBack());
        swap = nullptr;
        return;
    }

    previewer.stop();
    treeBeforeSwap = getTreeState(); // its folders open, the row selected and how far it is scrolled
    searchBeforeSwap = searchField.getText();
    filtersBeforeSwap = filters;
    searchField.setText ({}, false);

    // What fits, from the tree's top: a pad's sounds of its sound's type, where there are some, by the filters; a device's
    // presets alone, every folder of them open, as Ableton Live's Hot-Swap opens the device's folder, and with nothing
    // else around them to get lost in (they are made once the filters are gone, which would hide them).
    BrowserFilters fitting;

    if (pad >= 0)
    {
        // An empty pad's, the drum General MIDI puts on its note.
        const auto old = swap->getOldName();
        const auto types = getSoundTypesIn (old.isNotEmpty() || pad < 35 || pad > 81 ? old : getDrumName (pad));

        // The first in the Type filter's order that some sounds are, by the index's counts (none of it gone through here).
        for (const auto& type : Library::getSoundTypes())
            if (fitting.type.isEmpty() && types.contains (type) && model.countSoundsOfType (type) > 0)
                fitting.type = type;
    }

    setFilters (fitting);

    if (pad < 0)
        swapRoot = makeSwapRoot (device);

    updateSearch();
    scrollTreeTo (0);
    tree->clearSelectedItems();
    selectionMoved();
    filterBar.setVisible (swapRoot == nullptr); // presets have none of the filters' values, which would hide them
    swapStrip->update();
    swapStrip->setVisible (true);
    resized();

    if (onSwapStarted != nullptr)
        onSwapStarted();

    tree->grabKeyboardFocus();
    tree->repaint();
}

void Browser::keepSwap()
{
    if (swap != nullptr)
        swap->keep();

    endSwap();
}

void Browser::putBackSwap()
{
    if (swap != nullptr)
        swap->putBack();

    endSwap();
}

void Browser::endSwap()
{
    if (swap == nullptr)
        return;

    swap = nullptr; // puts back what is tried, unless it was kept
    swapStrip->setVisible (false);

    // As the browser was before it: its search and its filters, and its tree as it was, its folders open, the row selected
    // and how far it was scrolled; a device's presets gone from it, their rows kept until the next swap, as it can end in
    // one of their own callbacks (Enter or a double-click on a preset keeps it).
    endedSwapRoot = std::move (swapRoot);
    searchField.setText (searchBeforeSwap, false);
    setFilters (filtersBeforeSwap);
    updateSearch();

    // Onto the rows of the search before the swap, once they are back (found again if the index changed meanwhile).
    afterSearch (
        [this, before = std::exchange (treeBeforeSwap, {})]
        {
            showTreeState (before);
            selectionMoved();
        });

    filterBar.setVisible (true);
    showFilters();
    resized();
    tree->repaint();
    repaint (statusArea);
}

void Browser::layOutTreeNow()
{
    // JUCE's tree lays its rows out on the next message after they change, and a scroll before then goes by where they were,
    // or is lost while the old rows fit in view: given its root again, it lays them out at once. JUCE workaround W19
    // (docs/juce-workarounds.md).
    if (auto* root = tree->getRootItem())
    {
        tree->setRootItem (nullptr);
        tree->setRootItem (root);
    }
}

void Browser::scrollTreeTo (int y)
{
    layOutTreeNow();
    tree->getViewport()->setViewPosition (0, y);
}

std::unique_ptr<Browser::RootNode> Browser::makeSwapRoot (DeviceID device)
{
    // As its row under Instruments or Effects lists them: Phazite's and the user's as one, every folder of them open, so that
    // every preset is there for Down to go to (those of a folder still being read, once it is in).
    auto root = std::make_unique<RootNode> (*this);
    const auto shelf = PresetShelf::ofDevice (getPresetFolderName (projectContext, device), swap->getTargetName());
    auto* opened = root.get();
    opened->openWith ([this, shelf] (std::function<void (BrowserContents)> then) { return model.open (shelf, std::move (then)); },
                      [this, shelf] (std::function<void (BrowserContents)> then) { return model.check (shelf, std::move (then)); });

    if (opened->filled)
        openWithFolders (*opened);
    else
        opened->afterFill.push_back (
            [safeThis = juce::Component::SafePointer<Browser> (this), opened]
            {
                if (safeThis != nullptr && safeThis->swapRoot.get() == opened)
                    openWithFolders (*opened);
            });

    return root;
}

void Browser::chooseFolderToAdd()
{
    folderChooser = std::make_unique<juce::FileChooser> (words::browser::texts::addAFolderOf,
                                                         juce::File::getSpecialLocation (juce::File::userMusicDirectory));

    folderChooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectDirectories,
                                [safeThis = juce::Component::SafePointer<Browser> (this)] (const juce::FileChooser& chooser)
                                {
                                    const auto chosen = getRealPath (chooser.getResult());

                                    if (safeThis == nullptr || ! chosen.isDirectory())
                                        return;

                                    safeThis->library.addUserFolder (chosen);
                                    safeThis->rebuildPlaces();
                                });
}

//==============================================================================
void Browser::addCommands (CommandRegistry& registry)
{
    commandRegistry = &registry;

    registry.add ({ .id = "device.savePreset",
                    .name = words::commands::device::savePreset::name,
                    .category = categories::device,
                    .description = words::commands::device::savePreset::description,
                    .synonyms = phazite::splitSynonyms (words::commands::device::savePreset::synonyms),
                    .perform = [this] { saveSelectedDevicePreset(); },
                    .isEnabled = [this] { return canSaveDevicePreset(); } });

    registry.add ({ .id = "track.savePreset",
                    .name = words::commands::track::savePreset::name,
                    .category = categories::track,
                    .description = words::commands::track::savePreset::description,
                    .synonyms = phazite::splitSynonyms (words::commands::track::savePreset::synonyms),
                    .perform = [this] { saveSelectedTrackPreset(); },
                    .isEnabled = [this] { return canSaveTrackPreset(); } });
}

bool Browser::canSaveDevicePreset() const
{
    return projectContext.getSongSelection().getDevices().size() == 1;
}

bool Browser::canSaveTrackPreset() const
{
    const auto tracks = projectContext.getSongSelection().getTracks();
    const auto channel = tracks.size() == 1 ? getChannel (projectContext, tracks.front()) : std::nullopt;
    return channel.has_value() && channel->kind == ChannelKind::track; // not a folder's
}

void Browser::saveSelectedDevicePreset()
{
    if (! canSaveDevicePreset())
        return;

    // In its device's folder, or Containers, named after it (its folder's last name: a plug-in's is in the plug-ins').
    const auto device = projectContext.getSongSelection().getDevices().front();
    const auto folder = getPresetFolderName (projectContext, device);
    const auto container = getContainerName (projectContext, device);
    choosePresetFile (folder, container.isNotEmpty() ? container : folder.fromLastOccurrenceOf ("/", false, false),
                      [this, device] (const juce::File& file) { return saveDevicePreset (projectContext, device, file); });
}

void Browser::saveSelectedTrackPreset()
{
    if (! canSaveTrackPreset())
        return;

    const auto track = projectContext.getSongSelection().getTracks().front();
    choosePresetFile (trackPresetsFolder, getChannel (projectContext, track)->name,
                      [this, track] (const juce::File& file) { return phazite::saveTrackPreset (projectContext, track, file); });
}

void Browser::choosePresetFile (const juce::String& folder, const juce::String& name, std::function<bool (const juce::File&)> save)
{
    // Saved once the plug-ins that said they changed have given their states, where it is chosen (known bug 166).
    askWhereToSavePreset (presetChooser, library.getPresetsFolder().getChildFile (folder), name,
                          [safeThis = juce::Component::SafePointer<Browser> (this), onChosen = std::move (save)] (const juce::File& file)
                          {
                              if (safeThis == nullptr || file == juce::File())
                                  return;

                              const_cast<ProjectContext&> (safeThis->projectContext)
                                  .withPluginStates (
                                      [safeThis, onChosen, file] (bool go)
                                      {
                                          if (go && safeThis != nullptr && onChosen (file))
                                              safeThis->presetSaved (file);
                                      });
                          });
}

void Browser::showDevicePresetMenu (DeviceID device, const juce::String& name, juce::Component& target)
{
    auto menu = getDevicePresetMenu (device, name);

    if (menu.getNumItems() > 0)
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&target));
}

juce::PopupMenu Browser::getDevicePresetMenu (DeviceID device, const juce::String& name)
{
    const auto folder = getPresetFolderName (projectContext, device);

    if (folder.isEmpty())
        return {};

    auto& context = const_cast<ProjectContext&> (projectContext); // loading into the device changes the open project
    const juce::Component::SafePointer<Browser> safeThis (this);
    auto presets = makeDevicePresetMenu (library, folder, name,
                                         [&context, device] (const juce::File& file)
                                         {
                                             (void) pickPreset (context, file,
                                                                [&context, device, file]
                                                                {
                                                                    loadPresetWithPluginStates (context, device, file);
                                                                    return true;
                                                                });
                                         });

    // First, one of Phazite's own devices' presets tried in place from the browser, each heard as the browser moves to it.
    juce::PopupMenu menu;

    if (getDeviceHandle (context, device).isValid())
    {
        menu.addItem (words::browser::menu::swapTryThemIn,
                      [safeThis, device]
                      {
                          if (safeThis != nullptr)
                              safeThis->startSwap (device);
                      });
        menu.addSeparator();
    }

    for (juce::PopupMenu::MenuItemIterator item (presets); item.next();)
        menu.addItem (item.getItem());

    if (presets.getNumItems() == 0)
        menu.addItem (words::browser::asks::noPresets (name), false, false, nullptr);

    menu.addSeparator();
    menu.addItem (words::browser::menu::savePreset,
                  [safeThis, device, folder, name]
                  {
                      if (safeThis != nullptr)
                          safeThis->choosePresetFile (
                              folder, name, [safeThis, device] (const juce::File& file)
                              { return safeThis != nullptr && saveDevicePreset (safeThis->projectContext, device, file); });
                  });
    return menu;
}

namespace
{
    // The presets for a device in the presets' folders of one name (the user's and Phazite's, as one), and the folders in
    // them, each a submenu: those that hold none for it left out, as Swap mutes what it can't try. A folder whose rows aren't
    // known yet holds a line that says so.
    juce::PopupMenu makePresetFolderMenu (const Library& library, const KnownPresetRows& rows, const juce::Array<juce::File>& folders,
                                          const juce::String& deviceName, const std::function<void (const juce::File&)>& load)
    {
        juce::PopupMenu menu;
        const auto known = rows (folders);

        if (! known.has_value())
        {
            menu.addItem (getReadingPresetsText(), false, false, nullptr);
            return menu;
        }

        for (const auto& item : known->value_or (std::vector<LibraryItem>()))
        {
            if (item.kind == LibraryItem::Kind::folder)
            {
                if (auto inside = makePresetFolderMenu (library, rows, library.getPresetFoldersWith (item.file), deviceName, load);
                    inside.getNumItems() > 0)
                    menu.addSubMenu (item.name, inside);
            }
            else if (item.preset.has_value() && item.preset->kind == PresetKind::device && item.preset->device == deviceName)
            {
                menu.addItem (item.name, [load, file = item.file] { load (file); });
            }
        }

        return menu;
    }
} // namespace

juce::String getReadingPresetsText()
{
    return words::browser::readingPresets;
}

juce::PopupMenu makeDevicePresetMenu (const Library& library, const juce::String& folderName, const juce::String& deviceName,
                                      std::function<void (const juce::File&)> load)
{
    const auto fromDisk = [&library] (const juce::Array<juce::File>& folders)
    { return std::optional<std::optional<std::vector<LibraryItem>>> (std::in_place, library.listFolders (folders)); };

    return makeDevicePresetMenu (library, fromDisk, folderName, deviceName, std::move (load));
}

juce::PopupMenu makeDevicePresetMenu (const Library& library, const KnownPresetRows& rows, const juce::String& folderName,
                                      const juce::String& deviceName, std::function<void (const juce::File&)> load)
{
    return makePresetFolderMenu (library, rows, library.getPresetFolders (folderName), deviceName, load);
}

void askWhereToSavePreset (std::unique_ptr<juce::FileChooser>& chooser, const juce::File& folder, const juce::String& name,
                           std::function<void (const juce::File&)> save)
{
    folder.createDirectory();
    chooser = std::make_unique<juce::FileChooser> (words::browser::texts::saveAPreset,
                                                   folder.getChildFile (makeUsableFileName (name) + presetExtension),
                                                   "*" + juce::String (presetExtension));

    chooser->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles
                              | juce::FileBrowserComponent::warnAboutOverwriting,
                          [onChosen = std::move (save)] (const juce::FileChooser& dialog)
                          {
                              if (const auto chosen = getRealPath (dialog.getResult()); chosen != juce::File())
                                  onChosen (chosen.withFileExtension (presetExtension));
                          });
}

void Browser::saveTrackPreset (TrackID track)
{
    const auto channel = getChannel (projectContext, track);

    if (! channel.has_value() || channel->kind != ChannelKind::track)
        return;

    // Once the plug-ins that said they changed have given their states, where the track is dropped (known bug 166).
    const_cast<ProjectContext&> (projectContext)
        .withPluginStates (
            [safeThis = juce::Component::SafePointer<Browser> (this), track, name = channel->name] (bool go)
            {
                if (! go || safeThis == nullptr)
                    return;

                const auto folder = safeThis->library.getPresetsFolder().getChildFile (trackPresetsFolder);
                folder.createDirectory();
                const auto file = folder.getNonexistentChildFile (makeUsableFileName (name), presetExtension, true);

                if (phazite::saveTrackPreset (safeThis->projectContext, track, file))
                    safeThis->presetSaved (file);
            });
}

void Browser::packChanged (const SoundPack& pack)
{
    stopSoundOf (pack);
    library.refresh();
    packsMissing.clear();
    rebuildPlaces();
    tree->repaint(); // the marks on presets that need it
}

void Browser::setPacks (const SoundPacks* all)
{
    packs = all;
    packsMissing.clear();
    tree->repaint();
}

bool Browser::isInMovingPack (const juce::File& file) const
{
    const auto isMoving = [&file] (const SoundPack& pack)
    {
        const auto state = pack.getState();
        return (state == SoundPack::State::installing || state == SoundPack::State::removing) && file.isAChildOf (pack.getFolder());
    };

    if (isMoving (soundPack))
        return true;

    for (int i = 0; packs != nullptr && i < packs->size(); ++i)
        if (isMoving ((*packs)[i]))
            return true;

    return false;
}

void Browser::stopSoundOf (const SoundPack& pack)
{
    // One the timer didn't stop as the pack's folder moved, which can begin and end between two of its looks: an open file
    // holds the folder on Windows alone, and a MIDI file that plays isn't open.
    if (previewer.isPlaying() && previewer.getFile().isAChildOf (pack.getFolder()))
        previewer.stop();
}

const SoundPack* Browser::findMissingPack (const LibraryItem& item) const
{
    if (packs == nullptr || item.kind != LibraryItem::Kind::preset || ! item.preset.has_value() || item.preset->pack.isEmpty())
        return nullptr;

    const auto* pack = packs->find (item.preset->pack);

    if (pack == nullptr)
        return nullptr;

    auto [found, isNew] = packsMissing.try_emplace (item.preset->pack, false);

    if (isNew)
        found->second = ! pack->isInstalled();

    return found->second ? pack : nullptr;
}

void Browser::presetSaved (const juce::File& file)
{
    // Search finds it, and its place shows it, selected, once the index has it: under its device, the containers' row or
    // Track Presets (BrowserModel::findHome()).
    revealWhenIndexed = file;
    library.notePresetSaved (file);
}

void Browser::reveal (const juce::File& file)
{
    const auto home = model.findHome (file);

    if (placesRoot == nullptr || ! home.has_value())
        return;

    // The place, listed anew with its folders open as they were (its rows as the index has them now: the device's row with
    // its presets), and opened down to the file.
    for (int i = 0; i < placesRoot->getNumSubItems(); ++i)
    {
        auto* place = dynamic_cast<PlaceNode*> (placesRoot->getSubItem (i));

        if (place == nullptr || place->place.kind != home->place)
            continue;

        if (place->isOpen())
            place->listAnew();
        else
            place->setOpen (true);

        revealIn (file);
        return;
    }
}

void Browser::revealIn (const juce::File& file)
{
    // Down to the file, a row at a time, each once its rows are in (a folder read on a listing thread).
    if (isWaitingForRows())
    {
        afterSearch (
            [safeThis = juce::Component::SafePointer<Browser> (this), file]
            {
                if (safeThis != nullptr)
                    safeThis->revealIn (file);
            });
        return;
    }

    const auto home = model.findHome (file);

    if (placesRoot == nullptr || ! home.has_value())
        return;

    // Whether a row leads to the file: the containers' row it is in, its device's row, or a folder it is in.
    const auto leads = [this, &home, &file] (Node& node)
    {
        if (const auto* place = dynamic_cast<PlaceNode*> (&node))
            return home->container.has_value() && place->place.kind == *home->container;

        const auto* item = node.getItem();

        if (item == nullptr)
            return false;

        if (item->device.has_value())
            return home->deviceFolder.isNotEmpty() && BrowserModel::getShelf (*item)->folderName == home->deviceFolder;

        return model.leadsTo (*item, file);
    };

    for (int i = 0; i < placesRoot->getNumSubItems(); ++i)
    {
        auto* place = dynamic_cast<PlaceNode*> (placesRoot->getSubItem (i));

        if (place == nullptr || place->place.kind != home->place || ! place->isOpen())
            continue;

        // On once a folder being read has its rows (dropped if it closes or goes first).
        const auto onceFilled = [this, file] (Node& reading)
        {
            reading.afterFill.push_back (
                [safeThis = juce::Component::SafePointer<Browser> (this), file]
                {
                    if (safeThis != nullptr)
                        safeThis->revealIn (file);
                });
        };

        if (place->reading)
        {
            onceFilled (*place);
            return;
        }

        for (juce::TreeViewItem* parent = place; parent != nullptr;)
        {
            juce::TreeViewItem* next = nullptr;

            for (int j = 0; j < parent->getNumSubItems() && next == nullptr; ++j)
            {
                auto* node = dynamic_cast<Node*> (parent->getSubItem (j));

                if (node == nullptr)
                    continue;

                if (const auto* item = node->getItem(); item != nullptr && item->file == file)
                {
                    node->setSelected (true, true);
                    layOutTreeNow(); // the rows just opened
                    tree->scrollToKeepItemVisible (node);
                    return;
                }

                if (! node->mightContainSubItems() || ! leads (*node))
                    continue;

                if (! node->isOpen())
                    node->setOpen (true);

                if (node->reading)
                {
                    onceFilled (*node);
                    return;
                }

                next = node;
            }

            parent = next;
        }

        return;
    }
}

bool Browser::isInterestedInDragSource (const SourceDetails& details)
{
    return projectContext.hasProject() && getDraggedTrack (details.description).has_value();
}

void Browser::itemDragEnter (const SourceDetails&)
{
    trackDropping = true;
    repaint();
}

void Browser::itemDragExit (const SourceDetails&)
{
    trackDropping = false;
    repaint();
}

void Browser::itemDropped (const SourceDetails& details)
{
    itemDragExit (details);

    if (const auto track = getDraggedTrack (details.description))
        saveTrackPreset (*track);
}

//==============================================================================
std::optional<LibraryItem> Browser::getSelectedItem() const
{
    if (auto* node = dynamic_cast<Node*> (tree->getSelectedItem (0)))
        if (const auto* item = node->getItem())
            return *item;

    return std::nullopt;
}

void Browser::drawIcon (juce::Graphics& g, Icon icon, juce::Rectangle<float> area, juce::Colour colour, bool filled)
{
    auto& drawable = icons[{ icon, filled, colour.getARGB(), juce::roundToInt (juce::jmin (area.getWidth(), area.getHeight())) }];

    if (drawable == nullptr)
    {
        drawable = createIcon (icon, filled);

        if (drawable == nullptr)
            return;

        drawable->replaceColour (juce::Colour (madeIconColour), colour);
    }

    drawIconWithin (g, *drawable, area);
}

void Browser::paint (juce::Graphics& g)
{
    const auto& p = getPalette (*this);
    g.fillAll (p.surface);

    g.setColour (p.textMuted);
    g.setFont (juce::FontOptions (TextSize::small));
    static const juce::String swapping (words::browser::swap::status); // made once, not at each paint
    g.drawText (isSwapping() ? swapping : BrowserModel::getPreviewStatus (isPreviewOn(), previewer), statusArea,
                juce::Justification::centredLeft, true);

    // A track about to be saved as a preset, as a mixer channel shows a device about to be dropped on it.
    if (trackDropping)
    {
        g.setColour (p.accent);
        g.drawRoundedRectangle (getLocalBounds().toFloat().reduced (1.0f), cornerRadius, 2.0f);
    }
}

void Browser::resized()
{
    // As VS Code's side bar lays out a view (SideBar): its title; the search in a row of its own, as its search view's field;
    // the tree as wide as the panel, its rows inset; and the fields and buttons at the foot from the panel's sides.
    auto area = getLocalBounds();
    const auto fromSides = [] (juce::Rectangle<int> row)
    { return row.withTrimmedLeft (SideBar::fieldLeft).withTrimmedRight (SideBar::fieldRight); };

    title.setBounds (area.removeFromTop (SideBar::titleHeight));

    // While a swap is open, what it swaps, over the search.
    if (swapStrip->isVisible())
    {
        swapStrip->setBounds (fromSides (area.removeFromTop (SwapTint::height)));
        area.removeFromTop (Space::xs);
    }

    const auto search = fromSides (area.removeFromTop (SideBar::inputRowHeight));
    searchField.setBounds (search.withSizeKeepingCentre (search.getWidth(), SideBar::controlHeight));

    // The filters under it, in as many rows as they need, while they show.
    if (filterBar.isVisible())
    {
        const auto filtersWidth = fromSides (area).getWidth();
        filterBar.setBounds (fromSides (area.removeFromTop (filterBar.getHeightForWidth (filtersWidth))));
        area.removeFromTop (Space::xs);
    }

    auto footer = fromSides (area.removeFromBottom (SideBar::buttonRowHeight));
    footer = footer.withSizeKeepingCentre (footer.getWidth(), SideBar::controlHeight);
    previewButton.setBounds (footer.removeFromLeft (SideBar::controlHeight));
    footer.removeFromLeft (Space::s);
    volumeFader.setBounds (footer);

    statusArea = fromSides (area.removeFromBottom (statusHeight));

    // The sound selected, under the tree, while one is.
    if (soundView.showsSound())
    {
        area.removeFromBottom (Space::xs);
        soundView.setBounds (fromSides (area.removeFromBottom (soundViewHeight)));
    }

    area.removeFromBottom (Space::xs);
    tree->setBounds (area);
}

void Browser::selectionMoved()
{
    if (tree == nullptr)
        return;

    const auto before = soundView.showsSound();
    soundView.show (getSelectedItem());
    soundView.setVisible (soundView.showsSound());

    if (soundView.showsSound() != before)
        resized();
}

void Browser::sightChanged()
{
    // Out of sight (hidden, or what holds it: the left panel closed, dragged shut, another panel maximized), the browser plays
    // nothing and swaps nothing, once, as it goes (what plays after, the startup sound, isn't the browser's to stop): what a
    // swap tried stays, as anything else leaves it. Its timer rests until it is seen again.
    const auto seen = isInSight (*this);

    if (seen == inSight)
        return;

    inSight = seen;

    if (seen)
    {
        // Its open folders looked at again, those in view whatever their last look, as when Phazite comes to the front: while
        // it couldn't be seen its timer didn't watch the front, and they may have changed outside meanwhile. Then again only
        // once the keys or the front are taken again.
        wasFocused = hasKeyboardFocus (true);
        wasInFront = isAppInFront();
        lookAgainAtOpenFolders (true);
        startTimerHz (10);
    }
    else
    {
        stopTimer();
        stopWhileHidden();
    }
}

void Browser::stopWhileHidden()
{
    previewer.stop();

    if (isSwapping())
        keepSwap();
}

void Browser::lookAndFeelChanged()
{
    searchField.setTextToShowWhenEmpty (words::browser::placeholders::searchSoundsAndDevices, getPalette (*this).textMuted);
}

void Browser::timerCallback()
{
    // A swap something else ended (a change that kept what it tried, its device gone, another project): the browser as it
    // was before it, once no row of it is held.
    if (swap != nullptr && ! swap->isOpen() && ! isRowHeld())
        endSwap();

    listHeldBack();
    previewer.keepInTime (projectContext);

    // A sound of a pack that is being updated or removed stops: on Windows the pack's folder can't move while it plays.
    if (previewer.isPlaying() && isInMovingPack (previewer.getFile()))
        previewer.stop();

    // A folder whose read has waited on its drive for a few seconds: its line says the drive isn't answering.
    for (auto* node : openingRows)
        node->sayIfLate();

    // The browser taking the keys again, or Phazite coming to the front (the user back from Explorer or another program):
    // its open folders looked at again, what changed in them outside brought up to date. No folder is watched meanwhile.
    const auto focused = hasKeyboardFocus (true);
    const auto inFront = isAppInFront();

    if (inFront && ! wasInFront)
        lookAgainAtOpenFolders (true);
    else if (focused && ! wasFocused)
        lookAgainAtOpenFolders (false);

    wasFocused = focused;
    wasInFront = inFront;

    // A one-shot ends by itself.
    if (const auto playing = previewer.isPlaying(); playing != wasPlaying)
    {
        wasPlaying = playing;
        tree->repaint();
        repaint (statusArea);
    }
}
} // namespace phazite::ui
