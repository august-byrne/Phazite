// SPDX-License-Identifier: AGPL-3.0-or-later
// The rules by which the main window's panels hide, show and fill the window (ui/shell/PanelLayout.h), without a window.
#include "TestHelpers.h"
#include "ui/shell/PanelLayout.h"

using phazite::ui::Panel;
using phazite::ui::PanelLayout;

TEST_CASE ("Panels hide and show, and the centre keeps the song's views or the editor")
{
    PanelLayout layout;

    for (const auto panel : { Panel::left, Panel::song, Panel::editor, Panel::inspector })
        CHECK (layout.takesRoom (panel));

    layout.hide (Panel::left);
    CHECK_FALSE (layout.isShown (Panel::left));
    CHECK_FALSE (layout.takesRoom (Panel::left));
    layout.toggle (Panel::left);
    CHECK (layout.takesRoom (Panel::left));

    // Hiding the song's views while the editor is hidden shows the editor, and the other way round.
    layout.hide (Panel::editor);
    layout.hide (Panel::song);
    CHECK (layout.isShown (Panel::editor));
    CHECK_FALSE (layout.isShown (Panel::song));
    layout.hide (Panel::editor);
    CHECK (layout.isShown (Panel::song));
    CHECK_FALSE (layout.isShown (Panel::editor));

    // The song's views stay while the editor is in a window of its own, whose Show or Hide does nothing then.
    layout.show (Panel::editor);
    layout.setDetached (Panel::editor, true);
    CHECK_FALSE (layout.canHide (Panel::song));
    CHECK_FALSE (layout.canToggle (Panel::song));
    layout.hide (Panel::song);
    CHECK (layout.takesRoom (Panel::song));
    CHECK_FALSE (layout.canToggle (Panel::editor));
    CHECK_FALSE (layout.takesRoom (Panel::editor));

    // The song's views never leave the main window.
    layout.setDetached (Panel::song, true);
    CHECK_FALSE (layout.isDetached (Panel::song));
}

TEST_CASE ("One panel at a time fills the window, and the others come back as they were")
{
    PanelLayout layout;
    layout.hide (Panel::inspector);
    layout.maximize (Panel::song);
    CHECK (layout.isMaximized (Panel::song));
    CHECK (layout.takesRoom (Panel::song));
    CHECK_FALSE (layout.takesRoom (Panel::left));
    CHECK_FALSE (layout.takesRoom (Panel::editor));
    CHECK (layout.isShown (Panel::left)); // only out of sight

    // Another one in its place; then restored, the inspector still hidden.
    layout.maximize (Panel::editor);
    CHECK_FALSE (layout.takesRoom (Panel::song));
    layout.toggleMaximized (Panel::editor);
    CHECK_FALSE (layout.getMaximized().has_value());
    CHECK (layout.takesRoom (Panel::left));
    CHECK (layout.takesRoom (Panel::song));
    CHECK_FALSE (layout.takesRoom (Panel::inspector));

    // Asking to see another panel restores the window, and so does hiding the maximized one.
    layout.maximize (Panel::song);
    layout.toggle (Panel::left); // shown, but out of sight: it comes back
    CHECK_FALSE (layout.getMaximized().has_value());
    CHECK (layout.takesRoom (Panel::left));
    layout.maximize (Panel::left);
    layout.hide (Panel::left);
    CHECK_FALSE (layout.getMaximized().has_value());
    CHECK_FALSE (layout.isShown (Panel::left));

    // Maximizing a hidden panel shows it.
    layout.maximize (Panel::inspector);
    CHECK (layout.takesRoom (Panel::inspector));
    layout.restore();
    CHECK (layout.isShown (Panel::inspector));

    // A panel in a window of its own isn't maximized, and a maximized one that leaves restores the window; one that leaves
    // while another fills the window leaves it so, and shows in its own.
    layout.maximize (Panel::song);
    layout.hide (Panel::inspector);
    layout.setDetached (Panel::inspector, true);
    CHECK (layout.isMaximized (Panel::song));
    CHECK (layout.isShown (Panel::inspector));
    layout.restore();
    CHECK_FALSE (layout.canMaximize (Panel::inspector));
    layout.maximize (Panel::inspector);
    CHECK_FALSE (layout.getMaximized().has_value());
    layout.maximize (Panel::editor);
    layout.setDetached (Panel::editor, true);
    CHECK_FALSE (layout.getMaximized().has_value());
    CHECK (layout.takesRoom (Panel::song));
}

TEST_CASE ("The panels' commands say what they do now")
{
    PanelLayout layout;
    CHECK (layout.getToggleName (Panel::left) == juce::String ("Hide the Left Panel"));
    CHECK (layout.getMaximizeName (Panel::song).isEmpty());
    CHECK (layout.getMaximizeInUseName().isEmpty());

    layout.maximize (Panel::song);
    CHECK (layout.getToggleName (Panel::left) == juce::String ("Show the Left Panel")); // out of sight
    CHECK (layout.getToggleName (Panel::song) == juce::String ("Hide the Upper Panel"));
    CHECK (layout.getMaximizeName (Panel::song) == juce::String ("Restore the Panels"));
    CHECK (layout.getMaximizeName (Panel::editor).isEmpty());
    CHECK (layout.getMaximizeInUseName() == juce::String ("Restore the Panels"));
}

TEST_CASE ("The panels' layout goes into the settings as text, and back")
{
    PanelLayout layout;
    layout.hide (Panel::left);
    layout.maximize (Panel::editor);
    layout.leftWidth = 300;
    layout.leftView = phazite::ui::LeftView::versions;
    layout.inspectorWidth = 200;
    layout.editorShare = 0.6;
    layout.rowShares = { 0.3, 0.5 };
    const auto text = layout.toText();
    CHECK (text
           == juce::String ("shown=song,editor,inspector maximized=editor left=300 leftView=versions inspector=200 editor=0.600 "
                            "upperSplit=0.300 lowerSplit=0.500"));

    PanelLayout read;
    read.setFromText (text);
    CHECK (read.toText() == text);
    CHECK (read.isMaximized (Panel::editor));
    CHECK_FALSE (read.isShown (Panel::left));
    CHECK (read.leftView == phazite::ui::LeftView::versions);

    // Each of the left panel's views, by its name.
    for (const auto view : { phazite::ui::LeftView::browser, phazite::ui::LeftView::project, phazite::ui::LeftView::versions })
    {
        PanelLayout shown;
        shown.setFromText ("leftView=" + phazite::ui::getLeftViewKey (view));
        CHECK (shown.leftView == view);
    }

    // What a text doesn't say, or says wrongly, stays as it was; the centre keeps one of its panels.
    PanelLayout odd;
    odd.setFromText ("shown=leftPanel left=9999 leftView=elsewhere editor=7 maximized=nothing nonsense");
    CHECK (odd.isShown (Panel::song));
    CHECK (odd.isShown (Panel::editor));
    CHECK (odd.leftWidth == phazite::ui::Shell::maximumLeftPanelWidth);
    CHECK (odd.leftView == phazite::ui::LeftView::browser);
    CHECK (odd.editorShare == doctest::Approx (phazite::ui::Shell::editorShare));
    CHECK_FALSE (odd.getMaximized().has_value());
}

TEST_CASE ("The side panels keep their widths while the window has room, and give way before the centre does")
{
    using phazite::ui::Shell::dividerSize, phazite::ui::Shell::minimumCentreWidth;
    PanelLayout layout;
    auto widths = layout.getSideWidths (1280);
    CHECK (widths.left == phazite::ui::Shell::leftPanelWidth);
    CHECK (widths.inspector == phazite::ui::Shell::inspectorWidth);

    // 800 wide, as short of both and the centre at its least as two dividers are wide: each gives way in proportion to what
    // it has above its least, the same here.
    widths = layout.getSideWidths (800);
    CHECK (widths.left + widths.inspector + 2 * dividerSize + minimumCentreWidth == 800);
    CHECK (widths.left == phazite::ui::Shell::leftPanelWidth - dividerSize);

    // Never below their least.
    widths = layout.getSideWidths (400);
    CHECK (widths.left == phazite::ui::Shell::minimumLeftPanelWidth);
    CHECK (widths.inspector == phazite::ui::Shell::minimumInspectorWidth);

    // A hidden one takes none, and a maximized one all.
    layout.hide (Panel::inspector);
    CHECK (layout.getSideWidths (1280).inspector == 0);
    layout.maximize (Panel::left);
    CHECK (layout.getSideWidths (1280).left == 1280);

    // The editor dock: its share of the centre, leaving the song's views their least.
    PanelLayout dock;
    CHECK (dock.getEditorHeight (600) == juce::roundToInt (600 * phazite::ui::Shell::editorShare));
    dock.editorShare = phazite::ui::Shell::maximumEditorShare;
    CHECK (dock.getEditorHeight (200) == phazite::ui::Shell::minimumCentreHeight);
}

TEST_CASE ("A side panel's divider sizes it within its least, its most and the window's room, and closes it past half its least")
{
    using phazite::ui::DividerDrag, phazite::ui::DividerRoom;
    using phazite::ui::Shell::dividerSize, phazite::ui::Shell::dividerSnap, phazite::ui::Shell::minimumCentreWidth;
    using phazite::ui::Shell::inspectorWidth, phazite::ui::Shell::minimumInspectorWidth, phazite::ui::Shell::maximumInspectorWidth;
    using phazite::ui::Shell::leftPanelWidth, phazite::ui::Shell::minimumLeftPanelWidth, phazite::ui::Shell::maximumLeftPanelWidth;
    const PanelLayout layout;
    const DividerDrag left { Panel::left, layout, leftPanelWidth };
    const DividerRoom room { 1600, inspectorWidth, 0 };

    // It follows the drag.
    auto next = layout.withDividerDragged (left, 40, room);
    CHECK (next.leftWidth == leftPanelWidth + 40);
    CHECK (next.showsSamePanels (layout));

    // Narrower than its least, it stays at its least down to half of it; under that it closes, keeping the width it had as
    // the drag began.
    const auto halfLeast = juce::roundToInt (minimumLeftPanelWidth * dividerSnap);
    next = layout.withDividerDragged (left, minimumLeftPanelWidth - 10 - leftPanelWidth, room);
    CHECK (next.leftWidth == minimumLeftPanelWidth);
    next = layout.withDividerDragged (left, halfLeast - leftPanelWidth, room);
    CHECK (next.takesRoom (Panel::left));
    CHECK (next.leftWidth == minimumLeftPanelWidth);
    next = layout.withDividerDragged (left, halfLeast - 1 - leftPanelWidth, room);
    CHECK_FALSE (next.isShown (Panel::left));
    CHECK (next.leftWidth == leftPanelWidth);
    CHECK_FALSE (next.showsSamePanels (layout));

    // Dragged back in the same drag, it opens again at the width the drag gives it.
    next = next.withDividerDragged (left, -20, room);
    CHECK (next.isShown (Panel::left));
    CHECK (next.leftWidth == leftPanelWidth - 20);
    CHECK (next.showsSamePanels (layout));

    // No wider than its most.
    CHECK (layout.withDividerDragged (left, 1000, room).leftWidth == maximumLeftPanelWidth);

    // No wider than leaves the inspector as it shows and the centre at its least, each beyond a divider; the room is the
    // window's alone without the inspector.
    const DividerRoom narrow { 800, inspectorWidth, 0 };
    CHECK (layout.withDividerDragged (left, 1000, narrow).leftWidth
           == 800 - (inspectorWidth + dividerSize) - dividerSize - minimumCentreWidth);
    auto alone = layout;
    alone.hide (Panel::inspector);
    CHECK (alone.withDividerDragged ({ Panel::left, alone, leftPanelWidth }, 1000, narrow).leftWidth
           == juce::jmin (maximumLeftPanelWidth, 800 - dividerSize - minimumCentreWidth));

    // A window too small for both side panels and the centre at its least: the panel keeps its least.
    CHECK (layout.withDividerDragged (left, 1000, { 600, inspectorWidth, 0 }).leftWidth == minimumLeftPanelWidth);

    // The inspector's divider is at its left: dragged left, it widens the inspector, up to its most; dragged right past half
    // its least, it closes it, which keeps its width.
    const DividerDrag right { Panel::inspector, layout, inspectorWidth };
    const DividerRoom besideLeft { 1600, leftPanelWidth, 0 };
    CHECK (layout.withDividerDragged (right, -40, besideLeft).inspectorWidth == inspectorWidth + 40);
    CHECK (layout.withDividerDragged (right, -1000, besideLeft).inspectorWidth == maximumInspectorWidth);
    CHECK (layout.withDividerDragged (right, inspectorWidth - minimumInspectorWidth + 10, besideLeft).inspectorWidth
           == minimumInspectorWidth);
    next = layout.withDividerDragged (right, inspectorWidth, besideLeft);
    CHECK_FALSE (next.isShown (Panel::inspector));
    CHECK (next.inspectorWidth == inspectorWidth);
    CHECK (next.isShown (Panel::left));
    CHECK (next.editorShare == doctest::Approx (layout.editorShare));
}

TEST_CASE ("The divider over the editor dock shares the centre between the panels, each at least its least, and closes either "
           "past half its least")
{
    using phazite::ui::DividerDrag, phazite::ui::DividerRoom;
    using phazite::ui::Shell::dividerSize, phazite::ui::Shell::dividerSnap, phazite::ui::Shell::minimumCentreHeight;
    const PanelLayout layout;
    constexpr int height = 600;
    const auto startHeight = layout.getEditorHeight (height);
    const DividerDrag drag { Panel::editor, layout, startHeight };
    const DividerRoom room { 1280, 0, height };

    // Dragged up, the editor dock is taller by as much.
    auto next = layout.withDividerDragged (drag, -30, room);
    CHECK (next.editorShare == doctest::Approx ((startHeight + 30) / (double) height));
    CHECK (next.showsSamePanels (layout));

    // Its least (here the centre's least height, more than its least share of this centre), down to half of it; under that
    // the editor dock closes, keeping the share it had as the drag began.
    const auto lowest = minimumCentreHeight;
    const auto highest = height - dividerSize - minimumCentreHeight;
    next = layout.withDividerDragged (drag, startHeight - (lowest - 10), room);
    CHECK (next.editorShare == doctest::Approx (lowest / (double) height));
    CHECK (next.takesRoom (Panel::editor));
    const auto halfLowest = juce::roundToInt (lowest * dividerSnap);
    next = layout.withDividerDragged (drag, startHeight - (halfLowest - 1), room);
    CHECK_FALSE (next.isShown (Panel::editor));
    CHECK (next.isShown (Panel::song));
    CHECK (next.editorShare == doctest::Approx (layout.editorShare));

    // Dragged on up, the song's views keep their least down to half of it, under which the editor dock opens again before
    // they close.
    next = next.withDividerDragged (drag, startHeight - (highest + 10), room);
    CHECK (next.isShown (Panel::editor));
    CHECK (next.isShown (Panel::song));
    CHECK (next.editorShare == doctest::Approx (highest / (double) height));
    const auto halfSongLeast = juce::roundToInt ((height - dividerSize - highest) * dividerSnap);
    next = next.withDividerDragged (drag, startHeight - (height - dividerSize - (halfSongLeast - 1)), room);
    CHECK (next.isShown (Panel::editor));
    CHECK_FALSE (next.isShown (Panel::song));
    CHECK (next.editorShare == doctest::Approx (layout.editorShare));

    // A centre too short for both panels at their least shares: the editor dock has its least whatever the drag.
    const DividerRoom shortRoom { 1280, 0, 200 };
    const DividerDrag shortDrag { Panel::editor, layout, layout.getEditorHeight (200) };
    CHECK (layout.withDividerDragged (shortDrag, -20, shortRoom).editorShare == doctest::Approx (minimumCentreHeight / 200.0));
    CHECK (layout.withDividerDragged (shortDrag, 20, shortRoom).editorShare == doctest::Approx (minimumCentreHeight / 200.0));

    // Without a centre to share, nothing changes.
    next = layout.withDividerDragged (drag, 100, { 1280, 0, 0 });
    CHECK (next.editorShare == doctest::Approx (layout.editorShare));
    CHECK (next.showsSamePanels (layout));
}
