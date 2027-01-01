// SPDX-License-Identifier: AGPL-3.0-or-later
#include "ShellLayout.h"
#include "ui/components/WindowFrame.h"
#include "ui/components/WindowServices.h"
#include "ui/input/WindowKeys.h"
#include "ui/theme/LookAndFeel.h"

#include <PhaziteText/model-commands.h>
#include <PhaziteText/ui-shell.h>
#include <utility>

namespace phazite::ui
{
namespace words = ::phazite::text::ui::shell;
namespace categories = ::phazite::text::model::commands::categories;

namespace
{
    constexpr std::array<Panel, 4> allPanels { Panel::left, Panel::song, Panel::editor, Panel::inspector };

    // Where a panel's own window goes: on another monitor if there is one, otherwise over the main window.
    juce::Rectangle<int> choosePanelWindowBounds (const juce::Component& mainWindowContent, juce::Point<int> size)
    {
        const auto& displays = juce::Desktop::getInstance().getDisplays();
        const auto mainCentre = mainWindowContent.getScreenBounds().getCentre();
        const auto bounds = juce::Rectangle<int> (size.x, size.y);

        for (const auto& display : displays.displays)
            if (! display.userBounds.contains (mainCentre.toFloat()))
                return bounds.withCentre (display.userBounds.getCentre().roundToInt());

        if (const auto* display = displays.getDisplayForPoint (mainCentre.toFloat()))
            return bounds.withCentre (mainCentre).constrainedWithin (display->userBounds.getSmallestIntegerContainer());

        return bounds.withCentre (mainCentre);
    }

    // A command of the "View" category that names what it does in its own name alone.
    void addViewCommand (CommandRegistry& registry, const char* id, text::Text name, text::Text description, juce::StringArray synonyms,
                         std::function<void()> perform)
    {
        registry.add ({ .id = id,
                        .name = name,
                        .category = categories::view,
                        .description = description,
                        .synonyms = std::move (synonyms),
                        .perform = std::move (perform) });
    }
} // namespace

//==============================================================================
// A panel in a window of its own. Its keys are the main window's (ui/input/WindowKeys.h): the computer keyboard plays notes
// there first, then the shortcuts run, and while it plays them Shift and a letter run that letter's shortcut; and the notes
// held end as the window loses the keyboard. Its controls have the main window's services (WindowServices.h), as they have in it.
// Closing the window puts the panel back into the main window.
struct ShellLayout::PanelWindow : public FramedWindow<juce::DocumentWindow>,
                                  public WindowServicesOwner
{
    PanelWindow (juce::Component& panel, const juce::Component& mainWindowContent, juce::Rectangle<int> bounds, KeyDispatcher& shortcuts,
                 ComputerKeyboard& keyboard, std::function<void()> onClose)
        : FramedWindow (words::shellLayout::windowTitle (panel.getTitle()), getPalette (panel).background,
                        juce::DocumentWindow::allButtons),
          mainContent (mainWindowContent),
          close (std::move (onClose))
    {
        setWithoutCards (*this); // its panel fills it: no card, whose corners the pills in its rows would follow
        setContentNonOwned (&panel, false);
        setResizable (true, false);
        setContentLimits (240, 240, 16384, 16384);
        setContentBounds (bounds);
        keys = std::make_unique<WindowKeys> (*this, shortcuts, keyboard);
        setVisible (true);
    }

    ~PanelWindow() override
    {
        // Closed, or its panel docked again, before it heard that it lost the keyboard: the notes held here end now.
        if (keys != nullptr)
            keys->releaseKeys();

        keys = nullptr;
        clearContentComponent(); // the panel belongs to the main window
    }

    void closeButtonPressed() override { close(); }

    bool keyPressed (const juce::KeyPress& key) override
    {
        return (keys != nullptr && keys->keyPressedAfterListeners (key)) || FramedWindow::keyPressed (key);
    }

    void activeWindowStatusChanged() override
    {
        FramedWindow::activeWindowStatusChanged();

        // Keys let go in another window would never reach this one.
        if (! isActiveWindow() && keys != nullptr)
            keys->releaseKeys();
    }

    const WindowServices& getWindowServices() const override { return findWindowServices (mainContent); }

    const juce::Component& mainContent; // the shell, in the main window
    std::unique_ptr<WindowKeys> keys;
    std::function<void()> close;
};

//==============================================================================
LeftPanel::LeftPanel (juce::Component& browser, juce::Component& project, juce::Component& versions, juce::Component& assistant,
                      juce::Component& mixCheck)
    : browserView (browser),
      projectView (project),
      versionsView (versions),
      assistantView (assistant),
      mixCheckView (mixCheck)
{
    setTitle (words::shellLayout::titles::leftPanel);

    for (const auto each : leftViews)
        addChildComponent (getView (each));
}

void LeftPanel::show (LeftView view)
{
    for (const auto each : leftViews)
        getView (each).setVisible (view == each);
}

juce::Component& LeftPanel::getView (LeftView view) const noexcept
{
    switch (view)
    {
        case LeftView::project:
            return projectView;
        case LeftView::versions:
            return versionsView;
        case LeftView::assistant:
            return assistantView;
        case LeftView::mixCheck:
            return mixCheckView;
        case LeftView::browser:
        default:
            return browserView;
    }
}

void LeftPanel::resized()
{
    for (const auto each : leftViews)
        getView (each).setBounds (getLocalBounds());
}

//==============================================================================
ShellLayout::ShellLayout (Parts p, CommandBridge& bridge, Settings& s, KeyDispatcher& keys, ComputerKeyboard& keyboard)
    : parts (std::move (p)),
      commands (bridge),
      settings (s),
      shortcutKeys (keys),
      computerKeyboard (keyboard)
{
    // The views move between the areas by their tabs (Panels.h), and two areas side by side keep their shares of their row.
    for (auto* area : getAreas())
    {
        area->onMove = [this] (View view, ViewPlace to, int index) { moveView (view, to, index); };
        area->onPlaceBeside = [this] (View view, Panel row, bool left) { placeViewBeside (view, row, left); };
        area->onReset = [this] { commands.invoke ("view.resetViewPlaces"); };
    }

    for (auto* row : { &parts.upperRow, &parts.lowerRow })
    {
        row->onShareChanged = [this, row]
        {
            panels.rowShares[row == &parts.upperRow ? 0 : 1] = row->share;
            savePanels();
        };
        row->onLayout = [this] { updateCards(); };
    }

    parts.centre.onResize = [this] { layOutCentre(); };

    // Dragged, the dividers size the panels beside them, or close them; double-clicked, they put them back at their sizes.
    for (const auto& [divider, panel] :
         { std::pair { &parts.leftDivider, Panel::left }, std::pair { &parts.inspectorDivider, Panel::inspector },
           std::pair { &parts.editorDivider, Panel::editor } })
    {
        divider->onDragStart = [this, which = panel] { startDividerDrag (which); };
        divider->onDrag = [this, which = panel] (int distance) { dragDivider (which, distance); };
        divider->onDragEnd = [this] { endDividerDrag(); };
        divider->onDoubleClick = [this, which = panel] { resetPanelSize (which); };
    }
}

ShellLayout::~ShellLayout() // here, where PanelWindow is complete
{
    // The parts outlive this: none of them calls into it once it is gone.
    for (auto* area : getAreas())
    {
        area->onMove = nullptr;
        area->onPlaceBeside = nullptr;
        area->onReset = nullptr;
    }

    for (auto* row : { &parts.upperRow, &parts.lowerRow })
    {
        row->onShareChanged = nullptr;
        row->onLayout = nullptr;
    }

    parts.centre.onResize = nullptr;

    for (auto* divider : { &parts.leftDivider, &parts.inspectorDivider, &parts.editorDivider })
    {
        divider->onDragStart = nullptr;
        divider->onDrag = nullptr;
        divider->onDragEnd = nullptr;
        divider->onDoubleClick = nullptr;
    }
}

void ShellLayout::restoreSaved()
{
    // The panels as they were left, or every panel, and the views where they were left.
    panels.setFromText (settings.get (Settings::panelLayout));
    parts.upperRow.share = panels.rowShares[0];
    parts.lowerRow.share = panels.rowShares[1];
    viewPlaces = ViewPlaces::fromString (settings.get (Settings::viewPlaces));
    placeViews();
    update();
}

void ShellLayout::savePanels()
{
    settings.set (Settings::panelLayout, panels.toText());
}

void ShellLayout::savePlaces()
{
    settings.set (Settings::viewPlaces, viewPlaces.toString());
}

void ShellLayout::focusMoved (juce::Component* focused)
{
    for (const auto panel : allPanels)
        if (focused != nullptr && getPanel (panel).isParentOf (focused))
            panelInUse = panel;
}

//==============================================================================
void ShellLayout::arrange (PanelLayout::Arrangement arrangement)
{
    panels.arrange (arrangement);

    // The layout's views, wherever they are: its main one last, so that it shows where both are in one area.
    const auto tabs = arrangement == PanelLayout::Arrangement::mix ? std::array { View::devices, View::mixer }
                                                                   : std::array { View::clipEditor, View::playlist };

    for (const auto tab : tabs)
        getAreaOf (tab).showTab (tab);

    update();
}

ViewArea& ShellLayout::getAreaOf (View tab)
{
    return parts.upperRow.holds (tab) ? parts.upperRow.getAreaOf (tab) : parts.lowerRow.getAreaOf (tab);
}

std::array<ViewArea*, 4> ShellLayout::getAreas()
{
    return { &parts.upperRow.getArea (0), &parts.upperRow.getArea (1), &parts.lowerRow.getArea (0), &parts.lowerRow.getArea (1) };
}

bool ShellLayout::takesRoom (Panel panel) const
{
    // A row without views takes none, as if it were hidden.
    if ((panel == Panel::song && parts.upperRow.isEmpty()) || (panel == Panel::editor && parts.lowerRow.isEmpty()))
        return false;

    return panels.takesRoom (panel);
}

void ShellLayout::updateTabsShown()
{
    // And the track each area names after its tabs, once the views have followed what is selected.
    for (auto* area : getAreas())
        area->refreshTrackTagSoon();

    if (parts.viewApplies == nullptr)
        return;

    for (auto* area : getAreas())
        for (const auto view : { View::playlist, View::mixer, View::clipEditor, View::devices })
            area->setApplies (view, parts.viewApplies (view));
}

void ShellLayout::followClick (View toShow, View clickedIn)
{
    updateTabsShown();
    auto& area = getAreaOf (toShow);

    if (&area == &getAreaOf (clickedIn) || ! area.offers (toShow))
        return;

    // In the lower panel's own window, or a panel that shows. The keys stay in the view clicked in: Delete after a click on
    // a clip deletes the clip.
    if ((area.getArea() == Panel::editor && editorWindow != nullptr) || takesRoom (area.getArea()))
        area.showTab (toShow, true);
}

void ShellLayout::showView (View tab)
{
    updateTabsShown();
    auto& area = getAreaOf (tab);
    const auto lower = area.getArea() == Panel::editor;

    // A view that doesn't apply to what is selected has no tab to show (the clip editor's, with a folder selected).
    if (! area.offers (tab))
        return;

    // In its own window, the lower panel just shows that tab.
    if (lower && editorWindow != nullptr)
    {
        area.showTab (tab);
        editorWindow->toFront (true);
        return;
    }

    // In the lower panel, like FL Studio's F7: shows that view, or hides the panel if it shows it already.
    if (lower && takesRoom (Panel::editor) && area.getShownTab() == tab)
    {
        panels.hide (Panel::editor);
    }
    else
    {
        panels.show (area.getArea());
        area.showTab (tab);
    }

    update();
    focusView (tab);
}

void ShellLayout::showPlaylist()
{
    revealView (View::playlist);
    focusView (View::playlist);
}

void ShellLayout::focusView (View tab)
{
    // The keys go where the command took the eyes, and a screen reader says the view's name; Tab goes on into its controls.
    // A time line's view is also the editor the time line's commands act on.
    juce::Component* view = nullptr;
    TimelineEditor* editor = nullptr;

    switch (tab)
    {
        case View::playlist:
            view = editor = &parts.playlist;
            break;
        case View::mixer:
            view = &parts.mixer;
            break;
        case View::clipEditor:
            view = editor = &parts.clipEditor.getEditor();
            break;
        case View::devices:
            view = &parts.devices;
            break;
    }

    if (view == nullptr || ! view->isShowing())
        return;

    view->grabKeyboardFocus();

    if (editor != nullptr && parts.onEditorFocused != nullptr)
        parts.onEditorFocused (editor);
}

void ShellLayout::revealView (View tab)
{
    updateTabsShown();
    auto& area = getAreaOf (tab);
    area.showTab (tab);

    if (area.getArea() == Panel::editor && editorWindow != nullptr)
    {
        editorWindow->toFront (true);
        return;
    }

    panels.show (area.getArea());
    update();
}

void ShellLayout::placeViews()
{
    parts.upperRow.setViews (viewPlaces.upper);
    parts.lowerRow.setViews (viewPlaces.lower);

    // Where a view dragged over an area can go besides its tabs: beside it while its row has room, and into a row without
    // views (so that a row emptied can be filled again).
    for (auto* area : getAreas())
    {
        const auto row = area->getArea();
        area->setDropSides (viewPlaces.hasRoomBeside (row), viewPlaces.isEmpty (row == Panel::song ? Panel::editor : Panel::song));
    }
}

void ShellLayout::moveView (View view, ViewPlace place, int index)
{
    viewPlaces.move (view, place, index);
    savePlaces();
    placeViews();
    revealView (view); // it shows where it went
}

void ShellLayout::placeViewBeside (View view, Panel row, bool left)
{
    viewPlaces.placeBeside (view, row, left);
    savePlaces();
    placeViews();
    revealView (view); // it shows where it went
}

void ShellLayout::resetViewPlaces()
{
    viewPlaces = {};
    savePlaces();
    placeViews();
    update();
}

void ShellLayout::showSelectedDevice (ProjectContext& context)
{
    if (const auto selected = context.getSongSelection().getDevices(); ! selected.empty())
        parts.devices.showDevice (selected.front());

    revealView (View::devices);
}

void ShellLayout::showLeftView (LeftView view)
{
    // As VS Code's activity bar: the view that shows hides the panel; another one, or any while the panel is hidden, shows
    // there. In its own window, the panel just shows it.
    panels.pickLeftView (view, leftWindow != nullptr);

    if (leftWindow != nullptr)
        leftWindow->toFront (true);

    update();

    // Showing a view gives it the keys, as the views in the centre get them: the view itself, never a text field in it, so that
    // the shortcuts work on (Space plays) until a field is clicked, or Search the Browser puts the cursor in the browser's
    // search (the owner, 2026-11-07).
    if (parts.leftPanel.isShowing())
        parts.leftPanel.getView (view).grabKeyboardFocus();
}

void ShellLayout::revealLeftView (LeftView view)
{
    // Shown, never hidden, as what a command shows its result in.
    if (leftWindow != nullptr || ! panels.takesRoom (Panel::left) || panels.leftView != view)
        showLeftView (view);
}

void ShellLayout::revealBrowser()
{
    panels.leftView = LeftView::browser;

    if (leftWindow != nullptr)
        leftWindow->toFront (true);
    else if (! panels.takesRoom (Panel::left))
        panels.show (Panel::left);

    update();
}

//==============================================================================
void ShellLayout::setDetached (Panel which, bool detached)
{
    if (which == Panel::song)
        return; // the song's views stay in the main window

    auto& window = getWindow (which);

    if (detached == (window != nullptr))
    {
        if (window != nullptr)
            window->toFront (true);

        return;
    }

    auto& panel = getPanel (which);

    if (detached)
    {
        // As large as it shows here, or as it would beside the others while it fills the window.
        const auto width = ! panels.isMaximized (which) ? panel.getWidth()
                           : which == Panel::left       ? panels.leftWidth
                           : which == Panel::inspector  ? panels.inspectorWidth
                                                        : parts.centre.getWidth();
        const auto height =
            panels.isMaximized (which) && which == Panel::editor ? panels.getEditorHeight (parts.centre.getHeight()) : panel.getHeight();
        const juce::Point<int> size (juce::jmax (width, 360), juce::jmax (height, 400));

        window =
            std::make_unique<PanelWindow> (panel, parts.shell, choosePanelWindowBounds (parts.shell, size), shortcutKeys, computerKeyboard,
                                           [safeShell = juce::Component::SafePointer<juce::Component> (&parts.shell), this, which]
                                           {
                                               // Closing deletes the window, so dock the panel once the click is over.
                                               juce::MessageManager::callAsync (
                                                   [safeShell, this, which]
                                                   {
                                                       if (safeShell != nullptr)
                                                           setDetached (which, false);
                                                   });
                                           });
        panel.setVisible (true);
    }
    else
    {
        window = nullptr; // gives the panel back
        auto& parent = which == Panel::editor ? static_cast<juce::Component&> (parts.centre) : parts.shell;
        parent.addChildComponent (panel);
        parts.editorButtons.toFront (false);
        parts.inspectorButtons.toFront (false);

        if (parts.keepOverlaysInFront != nullptr)
            parts.keepOverlaysInFront();
    }

    panels.setDetached (which, detached);
    update();
}

bool ShellLayout::isDetached (Panel which) const
{
    return panels.isDetached (which);
}

juce::Component& ShellLayout::getPanel (Panel which)
{
    switch (which)
    {
        case Panel::left:
            return parts.leftPanel;
        case Panel::song:
            return parts.upperRow;
        case Panel::inspector:
            return parts.inspector;
        case Panel::editor:
        default:
            return parts.lowerRow;
    }
}

std::array<juce::Component*, 3> ShellLayout::getPanelWindows() const
{
    return { leftWindow.get(), inspectorWindow.get(), editorWindow.get() };
}

std::unique_ptr<ShellLayout::PanelWindow>& ShellLayout::getWindow (Panel which)
{
    jassert (which != Panel::song);

    switch (which)
    {
        case Panel::left:
            return leftWindow;
        case Panel::inspector:
            return inspectorWindow;
        case Panel::song:
        case Panel::editor:
        default:
            return editorWindow;
    }
}

void ShellLayout::togglePanel (Panel panel)
{
    // A row left without views shows with its own views brought back to it, rather than its switch doing nothing.
    if ((panel == Panel::song || panel == Panel::editor) && viewPlaces.bringViewsBack (panel))
    {
        savePlaces();
        placeViews();
        panels.show (panel);
    }
    else
    {
        panels.toggle (panel);
    }

    update();
}

void ShellLayout::toggleMaximized (Panel panel)
{
    panels.toggleMaximized (panel);
    update();
}

void ShellLayout::maximizePanelInUse()
{
    // The one the keyboard focus was in last, if it still shows here; or the song's views.
    if (panels.getMaximized().has_value())
        panels.restore();
    else
        panels.maximize (takesRoom (panelInUse) ? panelInUse : Panel::song);

    update();
}

void ShellLayout::toggleMixer()
{
    // F9, as in FL Studio: the mixer, or the playlist again while the mixer shows in the area that holds both; in the lower
    // panel, as F7 there, the mixer or the panel hidden.
    auto& area = getAreaOf (View::mixer);

    if (area.holds (View::playlist) && takesRoom (area.getArea()) && area.getShownTab() == View::mixer)
        revealView (View::playlist);
    else if (area.getArea() == Panel::editor)
        showView (View::mixer);
    else
        revealView (View::mixer);

    if (const auto shown = area.getShownTab())
        focusView (*shown);
}

//==============================================================================
void ShellLayout::update()
{
    // A panel in its own window, or behind a maximized one, takes no room here; panels in their own windows stay visible
    // there.
    const auto leftDocked = panels.takesRoom (Panel::left), songDocked = takesRoom (Panel::song);
    const auto editorDocked = takesRoom (Panel::editor), inspectorDocked = panels.takesRoom (Panel::inspector);
    const auto centreDocked = songDocked || editorDocked;

    if (leftWindow == nullptr)
        parts.leftPanel.setVisible (leftDocked);

    // The left panel's view, and its icon marked while it shows, here or in its own window.
    parts.leftPanel.show (panels.leftView);
    parts.activityBar.showLeftPanel (leftDocked || leftWindow != nullptr, panels.leftView);

    if (inspectorWindow == nullptr)
        parts.inspector.setVisible (inspectorDocked);

    if (editorWindow == nullptr)
        parts.lowerRow.setVisible (editorDocked);

    parts.upperRow.setVisible (songDocked);
    parts.centre.setVisible (centreDocked);

    // A divider whose drag closed its panel stays until the drag ends, to open it again.
    parts.leftDivider.setVisible ((leftDocked || dividerDragged == Panel::left) && centreDocked);
    parts.inspectorDivider.setVisible ((inspectorDocked || dividerDragged == Panel::inspector) && centreDocked);
    parts.editorDivider.setVisible ((songDocked && editorDocked) || (centreDocked && dividerDragged == Panel::editor));
    parts.editorButtons.setVisible (editorDocked);
    parts.editorButtons.update (panels);
    parts.inspectorButtons.setVisible (inspectorDocked);
    parts.inspectorButtons.update (panels);
    parts.titleBar.showPanels (panels);

    // (A sound the browser previews stops as the browser goes out of sight: Browser::sightChanged().)
    parts.shell.resized();
    layOutCentre();
    savePanels();
}

void ShellLayout::startDividerDrag (Panel panel)
{
    dividerDragged = panel;
    dividerDrag = { panel, panels,
                    panel == Panel::left        ? parts.leftPanel.getWidth()
                    : panel == Panel::inspector ? parts.inspector.getWidth()
                                                : parts.lowerRow.getHeight() };
}

void ShellLayout::dragDivider (Panel panel, int distance)
{
    // The rules are the layout's (PanelLayout::withDividerDragged()); the window gives the room as it is now.
    const auto other = panel == Panel::left ? Panel::inspector : Panel::left;
    const auto next = panels.withDividerDragged (dividerDrag, distance,
                                                 { parts.shell.getWidth(), getPanel (other).getWidth(), parts.centre.getHeight() });
    const auto closedOrOpened = ! next.showsSamePanels (panels);
    panels = next;

    if (closedOrOpened)
    {
        update();
        return;
    }

    parts.shell.resized();
    layOutCentre();
    savePanels();
}

void ShellLayout::endDividerDrag()
{
    // The divider of a panel the drag closed goes with it.
    dividerDragged.reset();
    update();
}

void ShellLayout::resetPanelSize (Panel panel)
{
    panels.resetSize (panel);
    update();
}

void ShellLayout::layOut (juce::Rectangle<int> area)
{
    // The side panels at the widths they keep, as far as the window has room, and the centre between them. A panel in its
    // own window is that window's to lay out.
    const auto sides = panels.getSideWidths (area.getWidth());
    const auto centreDocked = takesRoom (Panel::song) || takesRoom (Panel::editor);

    if (panels.takesRoom (Panel::left))
    {
        parts.leftPanel.setBounds (area.removeFromLeft (sides.left));

        if (centreDocked)
            parts.leftDivider.place (area.removeFromLeft (Shell::dividerSize), &parts.cards);
    }
    else if (centreDocked)
    {
        // The activity bar's card apart from the centre's: the divider there while its drag has closed the panel.
        const auto gap = area.removeFromLeft (Shell::cardGap);

        if (dividerDragged == Panel::left)
            parts.leftDivider.place (gap.withWidth (Shell::dividerSize), &parts.cards);
    }

    if (panels.takesRoom (Panel::inspector))
    {
        parts.inspector.setBounds (area.removeFromRight (sides.inspector));

        if (centreDocked)
            parts.inspectorDivider.place (area.removeFromRight (Shell::dividerSize), &parts.cards);
    }
    else if (centreDocked && dividerDragged == Panel::inspector)
    {
        parts.inspectorDivider.place (area.removeFromRight (Shell::dividerSize), &parts.cards);
    }

    if (centreDocked)
        parts.centre.setBounds (area);

    placePanelButtons();
    updateCards();
}

void ShellLayout::layOutCentre()
{
    // The lower area under the upper one, at its share of the height, or either alone.
    auto area = parts.centre.getLocalBounds();
    const auto songDocked = takesRoom (Panel::song), editorDocked = takesRoom (Panel::editor);

    // The divider between them stays, at the edge, while its drag has closed either.
    const auto keepsDivider = dividerDragged == Panel::editor;

    if (songDocked && editorDocked)
    {
        parts.lowerRow.setBounds (area.removeFromBottom (panels.getEditorHeight (area.getHeight())));
        parts.editorDivider.place (area.removeFromBottom (Shell::dividerSize));
    }
    else if (editorDocked)
    {
        if (keepsDivider)
            parts.editorDivider.place (area.removeFromTop (Shell::dividerSize));

        parts.lowerRow.setBounds (area);
    }
    else if (songDocked && keepsDivider)
    {
        parts.editorDivider.place (area.removeFromBottom (Shell::dividerSize));
    }

    if (songDocked)
        parts.upperRow.setBounds (area);

    placePanelButtons();
    updateCards();
}

void ShellLayout::placePanelButtons()
{
    // In the lower panel's top right corner while it is docked, in the centre's coordinates.
    if (editorWindow == nullptr)
    {
        const auto bounds = parts.lowerRow.getBounds();
        const auto width = parts.editorButtons.getPreferredWidth();
        parts.editorButtons.setBounds (bounds.getRight() - width - Space::xs, bounds.getY() + Space::xs / 2, width, Shell::panelButtonSize);
        parts.editorButtons.setCornerGaps ({ (float) Space::xs, (float) (Space::xs / 2) });
    }

    // At the right end of the inspector's title while it is docked, where a side panel's view's title has its actions
    // (ViewTitle), the title short of it.
    if (inspectorWindow == nullptr)
    {
        const auto row = parts.inspector.getTitleRow() + parts.inspector.getPosition();
        const auto width = parts.inspectorButtons.getPreferredWidth();
        const auto size = parts.inspectorButtons.getButtonSize();
        parts.inspectorButtons.setBounds (row.getRight() - width - SideBar::titlePadding, row.getCentreY() - size / 2, width, size);
        parts.inspectorButtons.setCornerGaps ({ (float) SideBar::titlePadding, (float) (row.getCentreY() - size / 2 - row.getY()) });
    }

    parts.inspector.setTitleRoom (
        inspectorWindow == nullptr ? parts.inspectorButtons.getPreferredWidth() + SideBar::titlePadding + Space::xs : 0);
}

void ShellLayout::updateCards()
{
    // The activity bar and the left panel beside it as one card, as VS Code joins its activity bar to its side bar; the
    // inspector; and each area of views that shows here.
    auto& shell = parts.shell;
    juce::Array<juce::Rectangle<int>> shown;
    auto rail = parts.activityBar.getBounds();

    if (parts.leftPanel.isVisible() && parts.leftPanel.getParentComponent() == &shell)
        rail = rail.getUnion (parts.leftPanel.getBounds());

    shown.add (rail);

    if (parts.inspector.isVisible() && parts.inspector.getParentComponent() == &shell)
        shown.add (parts.inspector.getBounds());

    if (parts.centre.isVisible())
        for (auto* area : getAreas())
            if (area->isVisible() && area->getParentComponent() != nullptr && area->getParentComponent()->isVisible()
                && shell.isParentOf (area))
                shown.add (shell.getLocalArea (area, area->getLocalBounds()));

    parts.cards.setBounds (shell.getLocalBounds());
    parts.cards.setCards (shown);
}

//==============================================================================
void ShellLayout::addLeftViewCommands (CommandRegistry& registry)
{
    // The left panel's views, as the activity bar's icons show them (ActivityBar.h): each shows or hides it, as a view's
    // tab does in the lower panel.
    addViewCommand (registry, "view.browser", words::commands::view::browser::name, words::commands::view::browser::description,
                    phazite::splitSynonyms (words::commands::view::browser::synonyms), [this] { showLeftView (LeftView::browser); });

    addViewCommand (registry, "view.project", words::commands::view::project::name, words::commands::view::project::description,
                    phazite::splitSynonyms (words::commands::view::project::synonyms), [this] { showLeftView (LeftView::project); });

    addViewCommand (registry, "view.versions", words::commands::view::versions::name, words::commands::view::versions::description,
                    phazite::splitSynonyms (words::commands::view::versions::synonyms), [this] { showLeftView (LeftView::versions); });

    addViewCommand (registry, "view.assistant", words::commands::view::assistant::name, words::commands::view::assistant::description,
                    phazite::splitSynonyms (words::commands::view::assistant::synonyms), [this] { showLeftView (LeftView::assistant); });

    addViewCommand (registry, "view.mixCheck", words::commands::view::mixCheck::name, words::commands::view::mixCheck::description,
                    phazite::splitSynonyms (words::commands::view::mixCheck::synonyms), [this] { showLeftView (LeftView::mixCheck); });
}

void ShellLayout::addPanelCommands (CommandRegistry& registry, ProjectContext& context)
{
    // Each panel shows and hides, and fills the window until the others are restored (PanelLayout.h). Showing and hiding
    // apply to the main window; a panel in its own window is closed there.
    struct PanelCommands
    {
        Panel panel;
        text::Text description; // of showing or hiding it
        juce::StringArray synonyms;
    };

    for (const auto& command : { PanelCommands { Panel::left, words::commands::view::toggleLeftPanel::description,
                                                 phazite::splitSynonyms (words::commands::view::toggleLeftPanel::synonyms) },
                                 PanelCommands { Panel::song, words::commands::view::toggleSong::description,
                                                 phazite::splitSynonyms (words::commands::view::toggleSong::synonyms) },
                                 PanelCommands { Panel::editor, words::commands::view::toggleEditor::description,
                                                 phazite::splitSynonyms (words::commands::view::toggleEditor::synonyms) },
                                 PanelCommands { Panel::inspector, words::commands::view::toggleInspector::description,
                                                 phazite::splitSynonyms (words::commands::view::toggleInspector::synonyms) } })
    {
        const auto which = command.panel;
        registry.add ({ .id = getPanelCommandID ("toggle", which),
                        .name = words::commands::view::panels::toggle (getPanelName (which)),
                        .category = categories::view,
                        .description = command.description,
                        .synonyms = command.synonyms,
                        .perform = [this, which] { togglePanel (which); },
                        .isEnabled = [this, which] { return panels.canToggle (which); },
                        .currentName = [this, which] { return panels.getToggleName (which); } });

        registry.add ({ .id = getPanelCommandID ("maximize", which),
                        .name = words::commands::view::panels::maximize (getPanelName (which)),
                        .category = categories::view,
                        .description = words::commands::view::panels::maximizeDescription (describePanel (which)),
                        .synonyms = phazite::splitSynonyms (words::commands::view::panels::maximizeSynonyms),
                        .perform = [this, which] { toggleMaximized (which); },
                        .isEnabled = [this, which] { return panels.canMaximize (which); },
                        .currentName = [this, which] { return panels.getMaximizeName (which); } });
    }

    registry.add ({ .id = "view.maximizePanel",
                    .name = words::commands::view::maximizePanel::name,
                    .category = categories::view,
                    .description = words::commands::view::maximizePanel::description,
                    .synonyms = phazite::splitSynonyms (words::commands::view::maximizePanel::synonyms),
                    .perform = [this] { maximizePanelInUse(); },
                    .currentName = [this] { return panels.getMaximizeInUseName(); } });

    // The clip editor's tab, which edits the selected clip: named for the editor it shows. In the lower panel, these show a
    // view or hide the panel if it shows it, as FL Studio's F7 does; in the upper panel, they show it.
    registry.add (
        { .id = "view.pianoRoll",
          .name = words::commands::view::pianoRoll::name,
          .category = categories::view,
          .description = words::commands::view::pianoRoll::description,
          .synonyms = phazite::splitSynonyms (words::commands::view::pianoRoll::synonyms),
          .perform = [this] { showView (View::clipEditor); },
          .isEnabled = [this] { return parts.viewApplies == nullptr || parts.viewApplies (View::clipEditor); },
          .currentName = [this]
          { return parts.clipEditor.showsAudioClip() ? juce::String (words::commands::view::pianoRoll::audioClip) : juce::String(); } });

    addViewCommand (registry, "view.devices", words::commands::view::devices::name, words::commands::view::devices::description,
                    phazite::splitSynonyms (words::commands::view::devices::synonyms), [this] { showView (View::devices); });

    registry.add ({ .id = "device.show",
                    .name = words::commands::device::show::name,
                    .category = categories::device,
                    .description = words::commands::device::show::description,
                    .synonyms = phazite::splitSynonyms (words::commands::device::show::synonyms),
                    .perform = [this, &context] { showSelectedDevice (context); },
                    .isEnabled = [&context] { return ! context.getSongSelection().getDevices().empty(); } });

    addViewCommand (registry, "view.playlist", words::commands::view::playlist::name, words::commands::view::playlist::description,
                    phazite::splitSynonyms (words::commands::view::playlist::synonyms), [this] { showPlaylist(); });

    addViewCommand (registry, "view.mixer", words::commands::view::mixer::name, words::commands::view::mixer::description,
                    phazite::splitSynonyms (words::commands::view::mixer::synonyms), [this] { toggleMixer(); });

    addViewCommand (registry, "view.layoutBeat", words::commands::view::layoutBeat::name, words::commands::view::layoutBeat::description,
                    phazite::splitSynonyms (words::commands::view::layoutBeat::synonyms),
                    [this] { arrange (PanelLayout::Arrangement::beat); });

    addViewCommand (registry, "view.layoutMix", words::commands::view::layoutMix::name, words::commands::view::layoutMix::description,
                    phazite::splitSynonyms (words::commands::view::layoutMix::synonyms),
                    [this] { arrange (PanelLayout::Arrangement::mix); });

    addViewCommand (registry, "view.layoutFull", words::commands::view::layoutFull::name, words::commands::view::layoutFull::description,
                    phazite::splitSynonyms (words::commands::view::layoutFull::synonyms),
                    [this] { arrange (PanelLayout::Arrangement::full); });
}

void ShellLayout::addPlaceCommands (CommandRegistry& registry)
{
    // A view's tab drags to the other panel, or moves there from its menu (Panels.h); this puts them back.
    registry.add ({ .id = "view.resetViewPlaces",
                    .name = words::commands::view::resetViewPlaces::name,
                    .category = categories::view,
                    .description = words::commands::view::resetViewPlaces::description,
                    .synonyms = phazite::splitSynonyms (words::commands::view::resetViewPlaces::synonyms),
                    .perform = [this] { resetViewPlaces(); },
                    .isEnabled = [this] { return ! (viewPlaces == ViewPlaces()); } });

    struct DetachCommand
    {
        Panel panel;
        const char* id;
        text::Text name;
    };

    for (const auto& command : { DetachCommand { Panel::left, "view.detachLeftPanel", words::commands::view::detachLeftPanel::name },
                                 DetachCommand { Panel::inspector, "view.detachInspector", words::commands::view::detachInspector::name },
                                 DetachCommand { Panel::editor, "view.detachEditor", words::commands::view::detachEditor::name } })
    {
        const auto which = command.panel;
        registry.add ({ .id = command.id,
                        .name = command.name,
                        .category = categories::view,
                        .description = words::commands::view::panels::detachDescription,
                        .synonyms = phazite::splitSynonyms (words::commands::view::panels::detachSynonyms),
                        .perform = [this, which] { setDetached (which, ! isDetached (which)); },
                        .isTicked = [this, which] { return isDetached (which); } });
    }
}
} // namespace phazite::ui
