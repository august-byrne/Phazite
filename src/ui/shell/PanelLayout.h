// SPDX-License-Identifier: AGPL-3.0-or-later
// Which of the main window's panels show, and how large (docs/design.md, section 4): the left panel (one of its views, as
// the activity bar beside it picks: ActivityBar.h), the song's views (the playlist or the mixer) in the centre over the
// editor dock, and the inspector on the right. Each can be hidden, and one at a time can fill the window, maximized, until
// it is restored: the others then come back as they were, at their sizes. Asking to see another panel restores the window
// first. The centre always shows the song's views, the editor dock or both, so hiding the one of them that shows shows the
// other. A panel in a window of its own (detached) takes no room in the main window and can't be maximized; the song's
// views always stay in it. Plain values, which ShellLayout lays out and the settings keep, so the window opens as it was
// left (detached panels come back docked). And the buttons in the lower panel's top right corner that change how it shows,
// and the dividers between panels.
#pragma once

#include "ui/input/CommandBridge.h"
#include "ui/theme/DesignTokens.h"
#include "ui/theme/Icons.h"
#include "ui/theme/Materials.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <array>
#include <optional>
#include <vector>

namespace phazite::ui
{
enum class Panel
{
    left, // one of its views (LeftView)
    song, // the playlist or the mixer
    editor,
    inspector
};

// What the left panel shows: the browser, what the project holds (its notes, audio files and plug-ins), the project's
// versions (docs/design/versions.md), the AI Assistant (docs/design/ai.md) or the check of the mix (docs/design/mixer.md), in
// that order down the activity bar.
enum class LeftView
{
    browser,
    project,
    versions,
    assistant,
    mixCheck
};

inline constexpr std::array leftViews { LeftView::browser, LeftView::project, LeftView::versions, LeftView::assistant, LeftView::mixCheck };

// How the settings name a view of the left panel ("browser", "project", "versions", "assistant", "mixCheck"), and back.
juce::String getLeftViewKey (LeftView);
std::optional<LeftView> findLeftViewByKey (const juce::String&);

struct DividerDrag;
struct DividerRoom;

class PanelLayout
{
public:
    bool isShown (Panel) const noexcept;
    void show (Panel);
    void hide (Panel); // unless canHide()
    void toggle (Panel);

    // The song's views stay while the editor dock is in a window of its own: the centre would be empty. And whether its Show
    // or Hide command can do anything: not while it is in a window of its own (closing that window puts it back).
    bool canHide (Panel) const noexcept;
    bool canToggle (Panel panel) const noexcept { return ! isDetached (panel) && (! takesRoom (panel) || canHide (panel)); }

    std::optional<Panel> getMaximized() const noexcept { return maximized; }
    bool isMaximized (Panel panel) const noexcept { return maximized == panel; }
    bool canMaximize (Panel panel) const noexcept { return ! isDetached (panel); }
    void maximize (Panel); // shows it; unless canMaximize()
    void restore() noexcept { maximized.reset(); }
    void toggleMaximized (Panel);

    void setDetached (Panel, bool); // not the song's views
    bool isDetached (Panel) const noexcept;

    // Whether the panel takes room in the main window now: shown, not in a window of its own, and no other maximized.
    bool takesRoom (Panel) const noexcept;

    // The layouts arrange the panels; they don't hide features: every panel shown, none maximized, but the left panel for
    // mixing and the inspector for making beats, the editor dock at its share (the mix's a little less, for a larger mixer).
    enum class Arrangement
    {
        beat, // playlist and piano roll, browser open
        mix,  // a large mixer, inspector open
        full  // everything
    };

    void arrange (Arrangement);

    // A panel back at the size it starts at: a double-click on its divider.
    void resetSize (Panel);

    // What an activity bar icon does to the left panel (as VS Code's): the view that shows hides the panel; another one, or any
    // while the panel is hidden, shows there. In a window of its own, the panel just shows it.
    void pickLeftView (LeftView, bool inOwnWindow);

    // The sizes the dividers were dragged to, kept while panels hide and show: the side panels' widths, in pixels (the left
    // panel's the same for all its views), and the share of the centre the editor dock takes under the song's views.
    int leftWidth = Shell::leftPanelWidth, inspectorWidth = Shell::inspectorWidth;
    double editorShare = Shell::editorShare;

    // What the left panel shows, while it shows and while it is hidden.
    LeftView leftView = LeftView::browser;

    // While a row of the centre has two areas side by side (Panels.h: ViewRow), the left one's share of its width: the upper
    // row's, then the lower one's.
    std::array<double, 2> rowShares { 0.5, 0.5 };

    // The side panels' widths in a window this wide (0 for one that takes no room): as kept, but narrower, down to their
    // least, where the centre would otherwise be narrower than its least; a maximized one, the whole width. And the editor
    // dock's height under the song's views in a centre this tall, each at least its least.
    struct SideWidths
    {
        int left = 0, inspector = 0;
    };

    SideWidths getSideWidths (int width) const;
    int getEditorHeight (int centreHeight) const;

    // Where a divider's drag takes the layout, from this one (as its last step left it), moved by the distance from where the
    // drag began (right or down), as far as the room allows. A side panel's width follows the drag between its least and its
    // most, and no wider than leaves the other side panel and the centre at its least; the editor dock's share, the same
    // between the shares it may have and each of the centre's panels at its least. As VS Code's sashes: dragged until the
    // panel would be under half its least (Shell::dividerSnap), it closes, keeping the size it had as the drag began, for
    // when it opens; dragged back, it opens again. The editor dock's divider closes the song's views the same at the top,
    // the one shown again before the other closes, so that the centre always shows one.
    PanelLayout withDividerDragged (const DividerDrag&, int distance, const DividerRoom&) const;

    // Whether another layout shows, hides, maximizes and detaches the same panels (their sizes aside).
    bool showsSamePanels (const PanelLayout&) const noexcept;

    // What its commands are called as menus show them now: "Hide the Left Panel" while it shows here, otherwise "Show the
    // Left Panel"; and "Restore the Panels" while it fills the window (or, for the panel in use, any does), otherwise nothing
    // (the command's own name).
    juce::String getToggleName (Panel) const;
    juce::String getMaximizeName (Panel) const;
    juce::String getMaximizeInUseName() const;

    // For the settings ("shown=leftPanel,song,editor maximized=song left=240 leftView=versions inspector=260 editor=0.45
    // upperSplit=0.5 lowerSplit=0.5"), and back: what a text doesn't say, or says wrongly, stays as it is.
    juce::String toText() const;
    void setFromText (const juce::String&);

private:
    std::array<bool, 4> shown { true, true, true, true };
    std::array<bool, 4> detached {};
    std::optional<Panel> maximized;

    static size_t indexOf (Panel panel) noexcept { return (size_t) panel; }
};

// A drag of the divider beside a panel: the left panel's edge, the inspector's, or the one over the editor dock
// (Panel::editor). The layout as the drag began, and the panel's width (the editor dock's height) as it showed then.
struct DividerDrag
{
    Panel panel = Panel::left;
    PanelLayout atStart;
    int sizeAtStart = 0;
};

// The room a divider's drag has, in pixels: the width that the side panels and the centre share (getSideWidths()'s: the
// window's without the activity bar and the margins) and the other side panel's as it shows (0 where it takes no room), for a
// side panel's; the centre's height, for the editor dock's (none: the drag changes nothing).
struct DividerRoom
{
    int sharedWidth = 0, otherSideWidth = 0, centreHeight = 0;
};

// The name a panel goes by in the settings ("leftPanel", "song", "editor", "inspector"); its commands' IDs ("view." and
// the verb, then "LeftPanel", "Song", "Editor" or "Inspector": view.toggleLeftPanel); its name in commands ("Left Panel",
// "Upper Panel"); and what a tooltip calls it ("the left panel").
juce::String getPanelKey (Panel);
std::optional<Panel> findPanelByKey (const juce::String&);
juce::String getPanelCommandID (const char* verb, Panel);
juce::String getPanelName (Panel);
juce::String describePanel (Panel);

//==============================================================================
// The buttons in a panel's top right corner, which run its commands: in the lower panel's, as in the corner of VS Code's
// panel, Maximize (or Restore the Panels), a window of its own, and Hide, an X; in the inspector's, the X alone (the owner,
// 2026-11-07). The left panel and the upper one have none: the activity bar, the title bar's switches and their edges,
// dragged shut, hide them.
class PanelButtons : public juce::Component
{
public:
    PanelButtons (CommandBridge&, Panel); // the lower panel's or the inspector's

    void update (const PanelLayout&); // the first button maximizes the panel, or restores the others
    void refreshTooltips();           // with the commands' keys, after the keymap changed

    int getPreferredWidth() const noexcept;
    int getButtonSize() const noexcept; // and how tall the buttons are
    void resized() override;

    // Where its row sits in its panel's card's top right corner, so far in from the card's edges, as its place sets it: its
    // buttons' washes and focus rings concentric with the card's corner (ui::setCardCornerGaps()).
    void setCornerGaps (juce::Point<float> gaps);

private:
    CommandBridge& commands;
    Panel panel;
    bool maximized = false;
    IconButton maximizeButton, detachButton, hideButton;
    juce::Array<IconButton*> getButtons();
};

//==============================================================================
// The line between two panels, which a drag moves: across the window for one between columns, up and down for the one
// over the editor dock. It lights while the pointer is on it. A double-click puts the panel beside it back at the size it
// starts at, as VS Code's sashes do.
class PanelDivider : public juce::Component
{
public:
    PanelDivider (const juce::String& title, bool betweenColumns);

    // Puts it over the gap between two cards, taking drags as far again into each card's edge (Shell::dividerGrab), so that it
    // is easier to take than the gap alone (the owner's UX audit, 2026-11-12: WCAG 2.2's target size), and lighting only the
    // gap. Over the cards beside it: in front of its siblings, or just behind one that goes over everything (the cards' edges).
    void place (juce::Rectangle<int> gap, juce::Component* keepBehind = nullptr);

    std::function<void()> onDragStart;
    std::function<void (int distance)> onDrag; // from where the drag began, right or down
    std::function<void()> onDragEnd;
    std::function<void()> onDoubleClick;

    void paint (juce::Graphics&) override;
    void mouseEnter (const juce::MouseEvent&) override { repaint(); }
    void mouseExit (const juce::MouseEvent&) override { repaint(); }
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;

private:
    bool betweenColumns;
};

//==============================================================================
// The panels as VS Code's Modern UI shows its parts, each a card (Shell::cardGap apart on the window's frame): over the panels,
// it rounds off their corners in the frame's colour and outlines each in the border colour: each card's rim, a plate
// (ui/theme/Materials.h). It takes no clicks, and paints only the cards where something under it repaints.
class PanelCards : public juce::Component
{
public:
    PanelCards();

    // Where the cards are now, in this component's coordinates.
    void setCards (const juce::Array<juce::Rectangle<int>>&);
    const juce::Array<juce::Rectangle<int>>& getCards() const noexcept { return cards; }

    void paint (juce::Graphics&) override;
    void lookAndFeelChanged() override { repaint(); }

private:
    juce::Array<juce::Rectangle<int>> cards;
    std::vector<PlatePaths> paths; // a card's rim's, made again only when it moves or the look changes
};
} // namespace phazite::ui
