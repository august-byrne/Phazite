// SPDX-License-Identifier: AGPL-3.0-or-later
// A row of controls, each as wide as it asks, laid out from the left in the order added: a view's controls as they sit in its
// area's tab row, right of its tabs (ui/shell/Panels.h), as Bitwig 6 puts each panel's tools along its top. Where the row is
// too narrow, the least needed of them go, one at a time, into the More button at its end, whose menu offers each in its
// place, as VS Code's editor actions overflow into More Actions and Microsoft's command bars keep their most important
// commands in sight: nothing drops off its edge. The More button also offers what the row's owner always has there (the
// piano roll's notes menu); with that, it always shows. Before any control leaves, those that can narrow do (a device's
// views' tabs, then its choices, become their lists), and the room left after goes back to them; a device's modes and
// views leave last, and the More button keeps its room while it has something to offer. The controls are the owner's; the
// row only places them.
#pragma once

#include "ui/theme/Icons.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>
#include <memory>
#include <optional>
#include <vector>

namespace phazite::ui
{
// A row's button that names what is chosen and opens its menu, with an arrow that says a click opens one: the grid's size as
// an editor uses it now, "1/4 beat" or "2 bars", with "auto" after it, quieter, while the grid adapts to the zoom; the piano
// roll's key ("C minor", "snap" after it) and chord stamp. Quiet, as the row's icon buttons; its text muted while nothing
// is chosen there ("Key", "Chord"). As wide as what it says (getIdealWidth()): the grid's was 180 pixels wide in a toolbar
// of its own until 2026-11-13.
class RowMenuButton : public juce::Button
{
public:
    explicit RowMenuButton (const juce::String& title);

    // What it says: its text, a quieter word after it (none for an empty one), and both in words (the text, if not given),
    // which a screen reader says after its title and getButtonText() gives; and whether the text names something chosen, or
    // is muted.
    void setText (const juce::String& text, const juce::String& quieter = {}, const juce::String& spoken = {});
    void setChosen (bool);
    int getIdealWidth() const;

    void paintButton (juce::Graphics&, bool isHighlighted, bool isDown) override;

private:
    juce::String text, quieterWord;
    bool chosen = true;
    std::unique_ptr<juce::Drawable> arrow;
    juce::Colour arrowColour { madeIconColour };
};

// The keys go past a row of tools as they come to a part of the window by themselves, because what had them hid or went. JUCE
// gives them to the first control it finds there, which the tools along a view's top are, and a key meant for the view would
// then act on one of them: Enter choose the Reverb's Room, an arrow key turn the Multiband's Low Cut. So the centre, its rows
// and their areas (ui/shell/) answer with the first control outside any ToolRow, and a ToolRow with none, so that JUCE asks
// its parent. Tab's order stays JUCE's: the tools, then their view. JUCE workaround W69 (docs/juce-workarounds.md)
struct PastToolsTraverser : public juce::KeyboardFocusTraverser
{
    juce::Component* getDefaultComponent (juce::Component* parent) override;
};

class ToolRow : public juce::Component
{
public:
    ToolRow();

    static constexpr int narrowsFirst = 0, narrowsNext = 1, narrowsLast = 2;

    struct Item
    {
        juce::Component* control = nullptr;
        std::function<int()> getWidth {};                    // as wide as it is now (a button's text can change)
        std::function<void (juce::PopupMenu&)> addToMenu {}; // what the More menu offers in its place while it doesn't fit
        int priority = 0;                                    // the least needed (lowest) leaves the row first
        int gapBefore = 0;                                   // room between it and the control before it in the row
        std::function<bool()> isWanted {};                   // whether it belongs in the row now at all; always, if unset
        std::function<bool()> isInUse {};                    // the one of a group in use now (a tool): it leaves after the rest

        // Where it can narrow, the least it narrows to (a device's views' tabs, as their list; a choice's buttons, as their
        // list), and when: narrowsFirst and narrowsNext before anything leaves the row, in that order (the views, then the
        // choices and pickers), narrowsLast only once all else that can leave has left (a device's modes). Unset, it keeps
        // its width. Once laid out, the room left over goes back to what narrowed, up to its own width, the last to narrow
        // first; and what is left after that to the one that fills (a drum kit's name). One that narrows by changing its form
        // (buttons into their list) gets its whole width back or none, as a part of it would show nothing more.
        std::function<int()> getLeastWidth {};
        int narrows = narrowsFirst;
        bool narrowsWhole = false;
        bool fills = false;

        // One that leavesLast goes into the More menu only once all else has left and all has narrowed (a device's modes and
        // views, which go only where even their lists can't be whole in the row). One with no form in the menu (addToMenu
        // unset) never leaves; where it can't be whole it is cut short.
        bool leavesLast = false;
    };

    // Adds a control at the row's end; the row shows it and places it.
    void add (Item);

    // What the More button offers after what doesn't fit, whenever it is set: with it, the button always shows.
    void setMoreItems (std::function<void (juce::PopupMenu&)>, const juce::String& moreTooltip);

    // Lays the row out again, after a control's width, or whether it is wanted, changed.
    void update();

    // Told once the row's ideal width changed (a device's mode switched, its More shown), so that its area lays out again:
    // the track's name beside it gives way, or comes back.
    std::function<void()> onIdealWidthChanged;

    // Whether a control shows in the row now; whether it is in the More menu instead, wanted but without room; whether it is
    // cut short (for tests).
    bool isInRow (const juce::Component&) const;
    bool isInMoreMenu (const juce::Component&) const;
    bool isCutShort (const juce::Component&) const; // in the row, but narrower than it narrows to: never, while it has a menu form
    juce::Button& getMoreButton() noexcept { return moreButton; }
    juce::PopupMenu getMoreMenu() const; // what the More button shows now: what doesn't fit, then the owner's own

    // How wide the row is with every control it wants in it, and the More button if it always shows.
    int getIdealWidth() const;

    // Where the row runs on to a corner of its panel's card (a view area's tab row with nothing after it, ui/shell/Panels.h):
    // how far the card's top right corner is from the row's right end and its top, across and down; nowhere (nullopt) where the
    // row ends short of the card's edge. The control at the row's right end, the one that comes near the corner as the row
    // fills, takes a corner concentric with the card's there (ui::setCardCornerGaps()); the others keep their own, as each is
    // a button of its own.
    void setCardCorner (std::optional<juce::Point<float>> fromRowEnd);

    void resized() override;
    std::unique_ptr<juce::ComponentTraverser> createKeyboardFocusTraverser() override { return std::make_unique<PastToolsTraverser>(); }

private:
    std::vector<Item> items;
    std::vector<bool> inRow, cutShort; // each item's, as laid out last
    std::function<void (juce::PopupMenu&)> moreItems;
    IconButton moreButton;
    std::optional<juce::Point<float>> cardCorner; // setCardCorner()'s
    int lastIdealWidth = -1;                      // as onIdealWidthChanged was told last

    bool isWanted (size_t index) const;
    void showMoreMenu();
};
} // namespace phazite::ui
