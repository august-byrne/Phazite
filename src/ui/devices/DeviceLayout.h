// SPDX-License-Identifier: AGPL-3.0-or-later
// How a device's editor lays out its parts (docs/design.md, section 9): columns side by side, each a stack of parts, each
// part a title over what it shows (a graph, controls, or both). Its width is the same at any height, so that a shorter dock
// never makes it wider. A part whose height can shrink (a graph) gives way first, and one that can grow takes what is left
// over. In the area it is given it takes the first of these that fits, so that it shows tabs only where nothing else shows
// every part (the owner, 2026-12-19):
// 1. every column as designed;
// 2. a column too tall for the area showing its parts side by side, each under its title, in the width to spare beside the
//    columns, as a column that spreads does (setSpreads()), the leftmost such column first;
// 3. the parts in reading order (each column's from top to bottom, the columns from left to right) in rows across the area,
//    each part at its own width under its title, a row as tall as its tallest part, a part that grows taking what height
//    is left;
// 4. that column's parts side by side again, narrowed: those whose controls wrap into more rows (Part::wrapsTo), each no
//    narrower than its widest control and with every name whole;
// 5. a column under tabs of its parts' titles (the one chosen stays chosen), or a column that spreads with its first part
//    beside the others under tabs.
// Given a width narrower than its columns side by side, as the dock or a window may give it, its graphs narrow first, down to
// their least; narrower still, the columns wrap into rows, every part showing, where the height there is takes them; else the
// parts in rows of reading order (3.); where neither fits, they show in pages, as many columns on each as fit side by side,
// one page at a time under a bar of their names (the one chosen stays chosen), each part under its title still (the owner,
// 2026-11-06: every block that works in its own way names itself), so that the editor fits the dock without scrolling. A page
// never shows a column under tabs, so that no more than two rows of tabs show at once (the views' tabs and the pages' bar): a
// column too tall for its page shows its parts side by side across it (2.), or else takes pages of its own: one with all of
// them in rows across it where they fit so, at their own widths or else narrowed (4.), else each with as many of its parts
// side by side as fit, in order, named by its column's name where one holds them all, else by its parts' names;
// only a column with a part that doesn't fit a page even alone (a third of the dock) keeps its tabs there. The bar shows the
// pages' names that fit whole, and the page shown always; the rest are in the menu of its More button at its end, as a view's
// tools overflow into More (ToolRow.h). A part whose controls wrap into more rows where its column is narrower than the part
// (Part::heightsAt: a third of the dock) is as tall as that there. Under tabs, the shown part's on/off switch stands at the
// right end of the tabs' row, as a title's does at its title's, and a tab is the choice of a part alone. Titles are drawn as
// given, in Title Case; a part without one has no title's row, and under tabs or on a page, where it shows alone, is named by
// the name it gives for that (Part::name), so that its tab doesn't repeat what one of its controls says beside it; without
// one, by its content's title. Given a width wider than its columns side by side, the columns that hold a part that takes
// width (a picture: Part::takesWidth) share what is to spare; with none, it keeps its own width, at the left. The layout
// chosen for an area is the same every time it is given that area.
#pragma once

#include "ui/theme/LookAndFeel.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

namespace phazite::ui
{
class DeviceLayout
{
public:
    // What a part's content leaves free at the right of its last row, in its own bounds: the room, from its last control to
    // its right edge, the row's height; and the cell of the room in the row's last column, under that column of the row above
    // (the room itself where the row leaves no column free). Empty where it leaves none.
    struct EndRoom
    {
        juce::Rectangle<int> room {}, cell {};
    };

    struct Part
    {
        juce::String title {};                  // shown over it, or on its tab, as given: in Title Case ("Sub and Noise")
        juce::String name {};                   // untitled, what names it where it shows alone, on its tab and its page
        juce::Component* content = nullptr;     // the editor's
        int width = 0;                          // its width,
        int height = 0;                         // the height it wants,
        int minimumHeight = 0;                  // and the least it takes (as much, unless it shrinks); titles not included
        bool grows = false;                     // takes what the column has left over (a graph)
        int minimumWidth = 0;                   // the least width it narrows to (a graph's); 0 for one as wide always
        juce::Component* titleSwitch = nullptr; // what switches it on or off (a juce::Button: a PowerSwitch): at its title's right
                                                // end, or under tabs at their row's right end while it shows, its title or tab
                                                // faint while it is off

        // At a width narrower than its own: the height it wants and its least there, where it wraps (controls in more rows,
        // at a third of the dock); none for one as tall at any width. Whole: the least at which it shows every name and value
        // whole (controls wrapped at their own widths), where that is more than its least: a column of such parts shows them
        // under tabs where the stack can't take them whole and a tab can, before any is squeezed; never one with a part that
        // grows (a picture), which isn't hidden for the sake of words.
        struct Heights
        {
            int height = 0, minimum = 0, whole = 0;
        };

        std::function<Heights (int width)> heightsAt = nullptr;

        // Takes what width its view has to spare beside the other columns (a picture), and is as tall as heightsAt says at
        // that width too.
        bool takesWidth = false;

        // What picks what it shows, in its title's row after its title's words, up to its switch (the Multiband's band tabs):
        // under tabs, in their row after them where it has this width beside their names whole and the switch's room at
        // the row's end, else in a row of a title's height over it, as its tab names it.
        juce::Component* titleControl = nullptr;
        int titleControlWidth = 0;

        // Stands at its column's right end at its own width; at the others' foot where it shares a row with them (a synth's
        // level, last as the sound goes), at its top where it shows alone.
        bool standsAtEnd = false;

        // What the device puts out, set by a control or two of a view's (an instrument's Level, the drum sampler's Kit Level): while
        // its editor shows views side by side, it stands at the editor's right end beside them all, not among its view's parts,
        // where it would be in the editor's middle, if the width holds as many views so (DeviceEditorBase::fitsOutputApart()). One
        // part of an editor, the same in each view that has it.
        bool isOutput = false;

        // Where it wraps narrower than its width (heightsAt, controls in more rows), the least width at which each of its
        // controls still shows whole (a column of its widest): beside others in a column too tall, it narrows that far, where
        // it fits the height so with every name whole; 0 for one kept at its width there.
        int wrapsTo = 0;

        // At a width and height, what its content leaves free at the right of its last row (EndRoom): where the part after it
        // in a stack stands at the end (standsAtEnd) and fits that room, it stands there, in front of this part, in the cell's
        // column, and this part takes the column's height. None for a part that leaves none.
        std::function<EndRoom (int width, int height)> freeAtEnd = nullptr;

        // Alone in its column in a row of setRows()' rows, the width it takes at the height its content has there (a square
        // picture over its tools: the Multiband's curve), from its least (minimumWidth) up to what the row's columns that
        // take width leave above their least, which take what it leaves and give what it takes; elsewhere, its width. None
        // for one as wide at any height.
        std::function<int (int height)> widthAt = nullptr;

        // The same part, untitled, named where it shows alone (name) in a word a producer knows for what it holds (a picture's
        // "Graph", a part of the main knobs' "Sweep"), never a word one of its controls shows there, as its first control's
        // name, which names it without one, would. Its content takes it as its title, for screen readers.
        Part withName (const juce::String& shownAlone) const
        {
            jassert (title.isEmpty()); // a titled part is named by its title
            auto named = *this;
            named.name = shownAlone;
            return named;
        }
    };

    using Column = std::vector<Part>;

    // In the editor that shows the parts: it adds their contents, and tab buttons where a column needs them.
    DeviceLayout (juce::Component& editor, std::vector<Column>);
    ~DeviceLayout();

    // At any height: the columns side by side, as wide as their parts want; and the least width that shows them side by
    // side, their graphs narrowed.
    int getWidth() const;
    int getNarrowestWidth() const;

    // The least height: each column's tallest part under its tabs, or its stack if that is all one part. And at a width: as
    // wide as the columns side by side, narrowed, that; narrower, that and the pages' bar, as it shows its columns in pages if
    // it is that short.
    int getMinimumHeight() const;
    int getMinimumHeightForWidth (int width) const;

    // Every part showing: the tallest column's stack, or with the columns wrapped to a narrower width, their rows'.
    int getHeightForWidth (int width) const;

    // The least width that shows every part: the widest column, narrowed, with the columns one under another or in pages.
    int getMinimumWidth() const;

    // Whether a part of it takes what width there is to spare (Part::takesWidth).
    bool takesWidth() const;

    // Places the parts in an area of the editor, and remembers their titles' places for paint(); after another layout beside
    // it (another view, the editor's corner), with a line before its first column as between columns.
    void layOut (juce::Rectangle<int>, bool afterAnother = false);
    void paint (juce::Graphics&) const; // the parts' titles, and a line between columns

    // Hides every part, with its tabs, switches and pages' bar, until it is laid out again: for an editor that shows another
    // layout in its place (DeviceEditorBase::setModes()).
    void hide();

    // Whether a column shows its parts under tabs now; and which one it shows (for tests).
    bool usesTabs (int column) const;
    int getShownPart (int column) const;
    void showPart (int column, int part);

    // Its columns and their parts' titles, as given and as drawn (for tests); a part's tab, while its column has tabs, or
    // nullptr; and whether a part is off: it has a switch, off, which shows its title or tab faint.
    int getNumColumns() const noexcept { return (int) columns.size(); }
    int getNumParts (int column) const;
    juce::String getTitle (int column, int part) const;
    juce::Button* getPartTab (int column, int part) const;

    // What names a part where it shows alone, on its tab and its page: its title, or untitled, its name (Part::name), or
    // without one its content's title.
    juce::String getPartName (int column, int part) const;
    bool isPartOff (int column, int part) const;

    // Whether it shows its columns in pages now, how many, and the one it shows; and another one shown (its bar's click), which
    // stays chosen as the room changes. A page is named by its columns: each by its name, or by what names its first part
    // (getPartName()); a page of some of a column's parts by their names.
    bool usesPages() const noexcept { return pages.size() > 1; }
    int getNumPages() const noexcept { return (int) pages.size(); }
    int getShownPage() const noexcept { return shownPage; }
    juce::String getPageName (int page) const;
    void showPage (int);

    // The pages' bar: each page's tab, and its More button at its end, which holds the pages whose tabs don't fit whole
    // (nullptr while it shows no pages); how many pages have tabs of their own now, the first so many, and the page shown's
    // besides, in place of the last before the button, where it is not among them; and the More button's menu: the pages
    // whose tabs don't show, by name.
    juce::Button* getPageTab (int page) const;
    juce::Button* getMorePagesButton() const noexcept;
    int getNumPagesInBar() const noexcept { return pagesInBar; }
    juce::PopupMenu getMorePagesMenu();

    // A column's name, which names its page where it is in pages: a word for all it holds, which none of its parts' tabs or
    // controls says (the Drum Sampler's Pad over its Sound, Envelope and Playback; Motion's Controls over its Sweep and Tone).
    // Every column whose parts a page can show under tabs, at a third of the dock or in the dock down to its least height,
    // has one, so that no page is named as a tab shown under it (tests/DeviceFrameTests.cpp tries each editor at both widths'
    // least heights). Named again, its page's tab says the new name at once.
    void setColumnName (int column, const juce::String&);
    juce::String getColumnName (int column) const; // empty where it has none

    // Makes a column lead every page, where it shows its columns in pages, beside the page's own: what picks which part of the
    // device the others show, such as a multiband's band. A page isn't named by it.
    void setPinned (int column);

    // The same, only where the room beside it takes the others at their least widths: narrower, it is a page of its own, as
    // they are (the drum sampler's pads at a third of the dock, beside which none of a pad's controls would fit).
    void setPinnedWhereRoom (int column);

    // Lays its columns out in rows at any width, a row from each column given (the first always starts one) up to the next:
    // a row's columns side by side, a line between them, and where the width is narrower than them, wrapping onward as
    // columns do; its rows one under another. It is as wide as its widest row and as tall as its rows, those that hold a
    // part that grows (a picture) taking the height left over, or giving way first, down to their least; shorter than
    // that, it shows its columns in pages, as many of a row's on each as fit side by side. For a view drawn as rows of
    // groups of controls (the sampler's Main: its sound drawn over a row of its mode's controls and a row of its amp's and
    // filter's), each group a column, so that a narrower dock shows them in pages rather than cutting a row. An untitled
    // group in a row with a titled one sits level with the titled one's controls, under its title's row. Call before it is
    // laid out.
    void setRows (std::vector<int> firstColumns);

    // Makes a column of several parts show as many of them side by side as the width it is given takes, never stacked: all of
    // them, each under its title, where they fit at their own widths (the width to spare beside the other columns given to it
    // first); else its first under its title beside the others under tabs, where those two fit; else all under tabs. It is as
    // wide as its widest part and as tall as one under tabs, so that it takes no more room than a column of tabs, and spreads
    // into what its view has to spare (a synth's envelopes and LFOs, the amp's beside the others).
    void setSpreads (int column);

    // A column whose parts may have notes (setPartNote()), declared before it is laid out: its tabs at their names' widths where
    // they fit, whichever part shows and whether one has a note or not, to leave room for one after them.
    void setTakesNotes (int column);

    // A word after a part's title, faint (a synth's envelope that no slot of its matrix uses: "not used"), or none (empty), in
    // a column that takes notes; under tabs, its tab's name faint and its tooltip the explanation given, and the word, faint,
    // in the tabs' row after them while that part shows, where it has room there. Repaints only as it changes. And the word now.
    void setPartNote (int column, int part, const juce::String& note, const juce::String& explanation = {});
    juce::String getPartNote (int column, int part) const;

    // Another title for a titled part, as what it shows changes (the FM's selected operator's parts: "Op 2 Tone"): over it,
    // on its tab, on its page's tab and as its content's title where that was its title. Placed again where it is laid out.
    void setPartTitle (int column, int part, const juce::String& title);

    // Another control in a part's title's row (Part::titleControl), so wide, or none (nullptr) while something else beside the
    // layout picks what the part shows: the one before hidden, and no row kept for it. Placed again where it is laid out.
    void setTitleControl (int column, int part, juce::Component*, int width);

    // A part's title and tab faint while what it shows does nothing, as a part switched off shows them (the FM's selected
    // operator's parts while it is off), or not; and whether a part's title shows faint now, off or so (for tests).
    void setPartFaint (int column, int part, bool faint);
    bool isPartFaint (int column, int part) const;

    // Where the shown part's note is drawn in its column's tabs' row; empty where none is (for tests).
    juce::Rectangle<int> getTabNoteArea (int column) const;

    // Whether a column that spreads shows a part under its title now, beside the others (for tests).
    bool showsTitled (int column, int part) const;

    // Its width with each column that spreads as wide as the most of its parts under their titles take, within a width: all of
    // them, or the first beside the others under tabs; or its own width, where neither fits.
    int getSpreadWidthWithin (int width) const;

    // What a part shows, or nullptr if there is no such part.
    juce::Component* getContent (int column, int part) const;

    // What switches a part at its title (Part::titleSwitch), or nullptr.
    juce::Component* getTitleSwitch (int column, int part) const;

    static constexpr int titleHeight = 18, pageBarHeight = 22;
    // Each part placed in the room another part's content leaves free (Part::freeAtEnd): its content, the content in front of
    // which it stands, and that room, in the editor's bounds; the one place where two parts' contents overlap (for tests).
    struct InCorner
    {
        const juce::Component* front = nullptr;
        const juce::Component* host = nullptr;
        juce::Rectangle<int> room {};
    };

    std::vector<InCorner> getPartsInCorners() const;

    static juce::FontOptions getTitleFont();   // a part's title as drawn, for what draws a title of its own (the drum pads' kit)
    static constexpr int columnGap = Space::m; // between columns, and between views side by side

private:
    struct ColumnState;

    // What a page shows of a column: its parts from one up to another (all of them, a whole column), and whether they show
    // apart, side by side under their titles, on a page of their own (a column too tall for the page it would share); and
    // where they show apart in rows across the page, the first part of each row after the first.
    struct PagePiece
    {
        size_t column = 0, from = 0, to = 0;
        bool apart = false;
        std::vector<size_t> rowsFrom {};

        bool operator== (const PagePiece&) const = default;
    };

    using Page = std::vector<PagePiece>;

    // How a row of columns is placed in an area: each one's width; whether each shows its parts side by side under their
    // titles (one too tall for the area, where the width to spare beside the columns takes them, or a page's piece apart);
    // and whether one still doesn't fit, which shows under tabs.
    struct RowPlan
    {
        std::vector<int> widths;
        std::vector<bool> flat;
        bool tabbed = false;
    };

    // What shares a width: each one's least width, its own, and whether it takes what is to spare.
    struct WidthWanted
    {
        int least = 0, own = 0;
        bool takes = false;
    };

    // A part in a row of the parts in reading order (placeFlowWhereFits()), and its width there.
    struct FlowPart
    {
        size_t column = 0, part = 0;
        int width = 0;
    };

    juce::Component& editor;
    std::vector<Column> columns;
    std::vector<std::unique_ptr<ColumnState>> states;
    std::vector<Page> pages; // what each page shows, while it shows pages; none otherwise
    int shownPage = 0;
    std::optional<std::pair<size_t, size_t>> chosenPart; // the column and the first part of the page chosen last, which stays chosen
    juce::OwnedArray<juce::Button> pageTabs;
    std::unique_ptr<juce::Button> moreButton;
    int pagesInBar = 0;
    juce::Rectangle<int> laidOut; // the area it was last laid out in
    bool laidOutAfterAnother = false;

    // How narrow each part goes in a height (getNarrowestPartWidth()), each sought once while it is laid out.
    struct NarrowestWidth
    {
        const Part* part = nullptr;
        int height = 0, width = 0;
    };

    mutable std::vector<NarrowestWidth> narrowestKept;
    mutable bool keepsNarrowest = false;
    std::vector<size_t> rowStarts; // the columns that start its rows (setRows()); none while its columns are side by side

    bool fitsSideBySide (int width) const; // its columns all in one row at that width
    bool startsRow (size_t column) const;
    // In rows (setRows()): the heights of the rows its columns make at a width, each its tallest column's, and the least.
    std::vector<std::pair<int, int>> getRowHeights (const std::vector<std::vector<size_t>>& rows, int width) const;
    bool rowGrows (const std::vector<size_t>& row) const; // a part that grows in one of its columns

    // A column's heights at the width it is given (its parts' heights there: Part::heightsAt).
    int getStackHeight (size_t column, int width) const;
    int getStackMinimumHeight (size_t column, int width) const;
    int getStackedMinimumHeight (size_t column, int width) const; // its parts one over another, whether it spreads or not
    int getStackWholeHeight (size_t column, int width) const;     // stacked, each part whole (Part::Heights::whole)
    bool showsWholeUnderTabs (size_t column, int width, int height) const;
    int getColumnMinimumHeight (size_t column, int width) const; // stacked, or under its tabs
    int getWidthOf (size_t column) const;
    int getMinimumWidthOf (size_t column) const;
    std::pair<int, int> getSpreadWidths (size_t column) const; // a column that spreads: the first apart, and all apart
    // Narrowed to share the width, as wide as they are placed: none wider than what the width has left of it. And the same
    // for what each of a row wants, with what is to spare beyond their own widths to those that take width, or not.
    std::vector<int> getWidthsOf (const std::vector<size_t>& row, int width) const;
    static std::vector<int> shareWidth (const std::vector<WidthWanted>&, int width, bool spareToTakers);
    // The columns in rows as wide, each as many as fit; as pages, each led by the pinned columns.
    std::vector<std::vector<size_t>> split (int width, bool asPages) const;
    bool spreads (size_t column) const;
    bool takesWidth (size_t column) const;
    // Under tabs from a part (those before it apart, where it spreads: placeSpread()): a part's title control beside its tabs
    // (Part::titleControlWidth); its tabs as wide as their names, not shared; a part under them with a switch, at their row's
    // end; their row's room but for that switch's; and which part is the first under them.
    bool holdsInTabRow (size_t column, const Part&, int width, size_t from) const;
    bool hasTabsAtNameWidths (size_t column, int width, size_t from) const;
    bool hasSwitchUnderTabs (size_t column, size_t from) const;
    int getTabRowRoom (size_t column, int width, size_t from) const;
    size_t getFirstUnderTabs (size_t column, size_t from) const;
    void placeAgain (int column);                                          // where it shows: placed again in the same area
    void placeNoteArea (size_t column, size_t part);                       // where a note after its title goes, as the title is placed
    int getControlRowHeight (size_t column, const Part&, int width) const; // under tabs, the row over it for that control

    // Whether a column would show its parts under tabs at that width and height; how wide its parts from one up to another are
    // side by side, each at its own width, and at the least each narrows to in a height; the widths they share of a width so;
    // and whether they fit a height so, each under its title (one alone at the width).
    bool needsTabs (size_t column, int width, int height) const;
    int getFlatWidth (size_t column, size_t from, size_t to) const;
    int getNarrowestFlatWidth (size_t column, size_t from, size_t to, int height) const;
    int getNarrowestPartWidth (const Part&, int height) const; // how narrow it goes in a height, kept while it is laid out
    std::vector<int> getSideBySideWidths (size_t column, size_t from, size_t to, int width, int height) const;
    bool fitsFlat (size_t column, size_t from, size_t to, int width, int height) const;
    bool isWhole (const PagePiece&) const;
    Page getWholePieces (const std::vector<size_t>& row) const;
    RowPlan planRow (const Page& row, int width, int height, bool narrows = true) const; // narrows: a column's parts, to lie flat
    void fitWidthsToHeight (const Page& row, RowPlan&, int height) const;                // in setRows()' rows: Part::widthAt

    // A column's parts in groups that each fit side by side in a page's room and height, in order, each at least its least
    // width, or where it narrows, the least it narrows to there; none where one doesn't fit even alone. How tall those groups
    // are as rows in the room, one under another, each under its titles; and how wide the widest is, at its parts' least
    // widths in a height and their own.
    std::vector<std::pair<size_t, size_t>> splitParts (size_t column, int room, int height, bool narrows) const;
    int getRowsHeight (size_t column, const std::vector<std::pair<size_t, size_t>>& groups, int room, int height) const;
    WidthWanted getRowsWidth (const PagePiece&, int height) const;
    std::vector<Page> splitIntoPages (int width, int height) const; // the pages, no column under tabs on one where it can be helped
    std::vector<std::vector<FlowPart>> getFlowRows (int width) const;
    bool placeFlowWhereFits (juce::Rectangle<int>); // the parts in rows of reading order, where every part fits so

    void placeRow (const std::vector<size_t>& row, juce::Rectangle<int>,
                   bool underTitles = false); // underTitles: in setRows()' rows, untitled parts level with titled ones
    void placePlanned (const Page& row, juce::Rectangle<int>, const RowPlan&, bool underTitles);
    void place (size_t column, juce::Rectangle<int>, bool leads);
    void placeStack (int column, juce::Rectangle<int>);
    void placeTabs (int column, juce::Rectangle<int>);
    void placeSpread (int column, juce::Rectangle<int>);
    void placeFlat (int column, juce::Rectangle<int>, size_t from, size_t to); // those parts side by side, the others hidden
    void placeInRows (int column, juce::Rectangle<int>, const PagePiece&);     // a piece's rows of parts, one under another
    void placeSideBySide (size_t column, juce::Rectangle<int>, size_t from, size_t to, bool leads);
    void placeTitled (size_t column, size_t part, juce::Rectangle<int> title, juce::Rectangle<int> content);
    void placeTitleControl (const Part&, juce::Rectangle<int>& title) const;
    void hide (size_t column);
    void hidePart (const Part&);
    void setPages (std::vector<Page>);
    int findPageShowing (size_t column, size_t part) const; // -1 where none does
    void placeAgainWhereShown();                            // laid out as it was, after a change to its parts, where it shows
    void renamePages(); // its pages' tabs named again, as their columns' names and parts' titles are now
    void placePageBar (juce::Rectangle<int>);
    void showMorePagesMenu();
    void moveFocusAlongBar (const juce::Component& from, int step);
};

//==============================================================================
// A tab of a bar along a device editor's top, a page tab (paintTab()): its name bare in small text, the one that shows bright
// with its line under its name, a wash under the pointer. Never narrower than its name. The arrows move the keyboard focus
// along its bar (onArrow), and Space clicks it, as Enter does. A layout's pages' bar has them, and an editor's header its
// views' tabs.
class PageTab : public juce::Button
{
public:
    explicit PageTab (const juce::String& name);

    std::function<void (int)> onArrow; // -1 left, 1 right

    int getIdealWidth() const;

    bool keyPressed (const juce::KeyPress&) override;
    void paintButton (juce::Graphics&, bool isMouseOver, bool isMouseDown) override;
};
} // namespace phazite::ui
