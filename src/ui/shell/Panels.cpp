// SPDX-License-Identifier: AGPL-3.0-or-later
#include "Panels.h"
#include "model/arrangement/AudioClipModel.h"
#include "model/project/ProjectContext.h"
#include "ui/audioclip/AudioClipEditor.h"
#include "ui/input/CommandUI.h"
#include "ui/mixer/DevicesView.h"
#include "ui/pianoroll/PianoRoll.h"
#include "ui/theme/LookAndFeel.h"
#include "ui/theme/Popups.h"

#include <algorithm>
#include <utility>

namespace phazite::ui
{
namespace
{
    constexpr int tabBarDepth = 32;
    constexpr int dragThreshold = 4; // how far a tab moves before it is dragged rather than clicked
    constexpr const char* dragPrefix = "phazite.view:";
    constexpr std::array allViews { View::playlist, View::mixer, View::clipEditor, View::devices };
    constexpr std::array viewNames { "playlist", "mixer", "clipEditor", "devices" };

    // A panel's tabs end before its buttons (PanelLayout.h), in the bar's top right corner; where they don't all fit, the
    // tab bar shows the rest in its menu.
    void leaveCorner (juce::TabbedComponent& tabs, int buttons)
    {
        auto& bar = tabs.getTabbedButtonBar();
        bar.setBounds (bar.getBounds().withTrimmedRight (buttons > 0 ? Shell::getPanelCornerWidth (buttons) + Space::xs : 0));
    }

    // The command that shows a tab, which lessons also name its button by (Lessons::Step::target).
    const char* getCommandID (ViewTab tab)
    {
        switch (tab)
        {
            case ViewTab::playlist:
                return "view.playlist";
            case ViewTab::mixer:
                return "view.mixer";
            case ViewTab::clipEditor:
                return "view.pianoRoll";
            case ViewTab::instrument:
                return "view.instrument";
            case ViewTab::effects:
            default:
                return "view.effects";
        }
    }

    juce::String getOtherAreaName (Panel area)
    {
        return area == Panel::song ? "the Lower Panel" : "the Upper Panel";
    }

    Panel getOtherRow (Panel row)
    {
        return row == Panel::song ? Panel::editor : Panel::song;
    }

    // A view by the name the settings and drags give it.
    std::optional<View> findView (const juce::String& name)
    {
        for (size_t i = 0; i < viewNames.size(); ++i)
            if (name == juce::String (viewNames[i]))
                return allViews[i];

        return {};
    }
} // namespace

View getView (ViewTab tab)
{
    switch (tab)
    {
        case ViewTab::playlist:
            return View::playlist;
        case ViewTab::mixer:
            return View::mixer;
        case ViewTab::clipEditor:
            return View::clipEditor;
        case ViewTab::instrument:
        case ViewTab::effects:
        default:
            return View::devices;
    }
}

//==============================================================================
ViewPlaces::Row& ViewPlaces::getRow (Panel row)
{
    return row == Panel::song ? upper : lower;
}

const ViewPlaces::Row& ViewPlaces::getRow (Panel row) const
{
    return row == Panel::song ? upper : lower;
}

ViewPlace ViewPlaces::getPlace (View view) const
{
    for (const auto row : { Panel::song, Panel::editor })
        for (int column = 0; column < 2; ++column)
            if (const auto& views = getRow (row)[(size_t) column]; std::find (views.begin(), views.end(), view) != views.end())
                return { row, column };

    return {};
}

const std::vector<View>& ViewPlaces::getViews (ViewPlace place) const
{
    return getRow (place.row)[(size_t) juce::jlimit (0, 1, place.column)];
}

bool ViewPlaces::isEmpty (Panel row) const
{
    return getRow (row)[0].empty() && getRow (row)[1].empty();
}

bool ViewPlaces::hasRoomBeside (Panel row) const
{
    return getRow (row)[0].empty() || getRow (row)[1].empty();
}

bool ViewPlaces::bringViewsBack (Panel row)
{
    if (! isEmpty (row))
        return false;

    const ViewPlaces start;

    for (const auto view : start.getViews ({ row, 0 }))
        move (view, { row, 0 });

    return true;
}

void ViewPlaces::tidy()
{
    for (auto* row : { &upper, &lower })
        if ((*row)[0].empty())
            std::swap ((*row)[0], (*row)[1]);
}

void ViewPlaces::move (View view, ViewPlace place, int index)
{
    auto& to = getRow (place.row)[(size_t) juce::jlimit (0, 1, place.column)];

    // Within an area, the index counts the views before the one moved.
    if (const auto at = std::find (to.begin(), to.end(), view); at != to.end() && index > (int) std::distance (to.begin(), at))
        --index;

    for (auto* row : { &upper, &lower })
        for (auto& views : *row)
            views.erase (std::remove (views.begin(), views.end(), view), views.end());

    to.insert (juce::isPositiveAndBelow (index, (int) to.size() + 1) ? to.begin() + index : to.end(), view);
    tidy();
}

void ViewPlaces::placeBeside (View view, Panel row, bool left)
{
    for (auto* each : { &upper, &lower })
        for (auto& views : *each)
            views.erase (std::remove (views.begin(), views.end(), view), views.end());

    tidy();
    auto& areas = getRow (row);

    // Into the row, if it has no views left; beside its one area; or into the area on that side, if it has two.
    if (areas[0].empty())
        areas[0] = { view };
    else if (! areas[1].empty())
        areas[left ? 0 : 1].push_back (view);
    else if (left)
        areas = { std::vector { view }, areas[0] };
    else
        areas[1] = { view };

    tidy();
}

juce::String ViewPlaces::toString() const
{
    const auto join = [] (const std::vector<View>& views)
    {
        juce::StringArray names;

        for (const auto view : views)
            names.add (viewNames[(size_t) view]);

        return names.joinIntoString (",");
    };

    // A row's second area only while it has views.
    const auto joinRow = [&join] (const Row& row) { return join (row[0]) + (row[1].empty() ? juce::String() : "|" + join (row[1])); };
    return joinRow (upper) + ";" + joinRow (lower);
}

ViewPlaces ViewPlaces::fromString (const juce::String& text)
{
    const auto rows = juce::StringArray::fromTokens (text, ";", {});

    if (rows.size() != 2)
        return {};

    ViewPlaces places;
    places.upper = {};
    places.lower = {};
    std::vector<View> seen;

    for (int i = 0; i < 2; ++i)
    {
        const auto areas = juce::StringArray::fromTokens (rows[i], "|", {});

        if (areas.size() > 2)
            return {};

        for (int column = 0; column < areas.size(); ++column)
        {
            for (const auto& name : juce::StringArray::fromTokens (areas[column], ",", {}))
            {
                const auto view = findView (name);

                if (! view.has_value())
                    return {};

                places.getRow (i == 0 ? Panel::song : Panel::editor)[(size_t) column].push_back (*view);
                seen.push_back (*view);
            }
        }
    }

    // Every view once.
    for (const auto view : allViews)
        if (std::count (seen.begin(), seen.end(), view) != 1)
            return {};

    places.tidy();
    return places;
}

juce::var makeViewDrag (View view)
{
    return juce::String (dragPrefix) + viewNames[(size_t) view];
}

std::optional<View> readViewDrag (const juce::var& description)
{
    const auto text = description.toString();

    if (! text.startsWith (dragPrefix))
        return {};

    return findView (text.fromFirstOccurrenceOf (dragPrefix, false, false));
}

//==============================================================================
ClipEditorView::ClipEditorView (ProjectContext& projectContext, PianoRoll& notes, AudioClipEditor& audio)
    : context (projectContext),
      pianoRoll (notes),
      audioClipEditor (audio)
{
    setTitle ("Clip editor");
    addAndMakeVisible (pianoRoll);
    addChildComponent (audioClipEditor);
    context.getSongSelection().addChangeListener (this);
}

ClipEditorView::~ClipEditorView()
{
    context.getSongSelection().removeChangeListener (this);
}

void ClipEditorView::openClip (ClipID clip)
{
    if (const auto info = getClip (context, clip))
    {
        if (info->kind == ClipType::audio)
            audioClipEditor.showClip (clip);
        else
            pianoRoll.showClip (clip);

        show (info->kind);
    }
}

TimelineEditor& ClipEditorView::getEditor() const noexcept
{
    if (showingAudio)
        return audioClipEditor;

    return pianoRoll;
}

void ClipEditorView::show (ClipType type)
{
    const auto audio = type == ClipType::audio;
    pianoRoll.setVisible (! audio);
    audioClipEditor.setVisible (audio);

    if (audio != showingAudio)
    {
        showingAudio = audio;

        if (onEditorChanged != nullptr)
            onEditorChanged();
    }
}

void ClipEditorView::changeListenerCallback (juce::ChangeBroadcaster*)
{
    if (const auto type = getClipTypeToEdit (context))
        show (*type);
}

void ClipEditorView::resized()
{
    for (auto* editor : getChildren())
        editor->setBounds (getLocalBounds());
}

//==============================================================================
// A tab, which a drag takes to the other area, or along its own.
class ViewArea::TabButton : public juce::TabBarButton
{
public:
    TabButton (const juce::String& name, juce::TabbedButtonBar& bar, ViewArea& area)
        : juce::TabBarButton (name, bar),
          viewArea (area)
    {
    }

    void mouseDrag (const juce::MouseEvent& e) override
    {
        juce::TabBarButton::mouseDrag (e);
        const auto index = getIndex();

        if (dragging || e.mods.isPopupMenu() || e.getDistanceFromDragStart() < dragThreshold
            || ! juce::isPositiveAndBelow (index, (int) viewArea.shownTabs.size()))
            return;

        if (auto* container = juce::DragAndDropContainer::findParentDragContainerFor (this))
        {
            dragging = true;
            container->startDragging (makeViewDrag (getView (viewArea.shownTabs[(size_t) index])), this,
                                      juce::ScaledImage (createComponentSnapshot (getLocalBounds())));
        }
    }

    void mouseUp (const juce::MouseEvent& e) override
    {
        dragging = false;
        juce::TabBarButton::mouseUp (e);
    }

    // A tab as VS Code's editor tabs, which the tools beside them don't look like (LookAndFeel::drawViewTab()).
    void paintButton (juce::Graphics& g, bool isMouseOver, bool isMouseDown) override
    {
        if (auto* look = dynamic_cast<LookAndFeel*> (&getLookAndFeel()))
            look->drawViewTab (*this, g, isMouseOver, isMouseDown);
        else
            juce::TabBarButton::paintButton (g, isMouseOver, isMouseDown);
    }

private:
    ViewArea& viewArea;
    bool dragging = false;
};

void ViewArea::Holder::resized()
{
    for (auto* view : getChildren())
        view->setBounds (getLocalBounds());
}

ViewArea::ViewArea (ViewPlace which, const Views& shown)
    : juce::TabbedComponent (juce::TabbedButtonBar::TabsAtTop),
      place (which),
      views (shown)
{
    setTitle (juce::String (place.row == Panel::song ? "Upper panel" : "Lower panel") + (place.column == 0 ? "" : ", right"));
    setTabBarDepth (tabBarDepth);
    setOutline (0);

    for (auto& holder : holders)
        holder.setTitle ("View");
}

ViewArea::~ViewArea() = default;

juce::Component& ViewArea::getViewComponent (ViewTab tab) const
{
    switch (getView (tab))
    {
        case View::playlist:
            return views.playlist;
        case View::mixer:
            return views.mixer;
        case View::clipEditor:
            return views.clipEditor;
        case View::devices:
        default:
            return views.devices;
    }
}

void ViewArea::setViews (const std::vector<View>& shown)
{
    std::vector<ViewTab> newTabs;

    for (const auto view : shown)
    {
        switch (view)
        {
            case View::playlist:
                newTabs.push_back (ViewTab::playlist);
                break;
            case View::mixer:
                newTabs.push_back (ViewTab::mixer);
                break;
            case View::clipEditor:
                newTabs.push_back (ViewTab::clipEditor);
                break;
            case View::devices:
            default:
                newTabs.insert (newTabs.end(), { ViewTab::instrument, ViewTab::effects });
                break;
        }
    }

    if (newTabs == shownTabs)
        return;

    const auto before = getShownTab();
    clearTabs();
    shownTabs = std::move (newTabs);

    for (const auto tab : shownTabs)
        addTab (describeTab (tab).name, juce::Colours::transparentBlack, &holders[(size_t) tab], false); // each view paints its own

    refreshTabs();

    if (before.has_value() && holds (*before))
        showTab (*before);
    else if (! shownTabs.empty())
        setCurrentTabIndex (0);

    resized();
}

bool ViewArea::holds (ViewTab tab) const
{
    return std::find (shownTabs.begin(), shownTabs.end(), tab) != shownTabs.end();
}

void ViewArea::showTab (ViewTab tab)
{
    if (const auto at = std::find (shownTabs.begin(), shownTabs.end(), tab); at != shownTabs.end())
        setCurrentTabIndex ((int) std::distance (shownTabs.begin(), at));
}

std::optional<ViewTab> ViewArea::getShownTab() const
{
    if (const auto index = getCurrentTabIndex(); juce::isPositiveAndBelow (index, (int) shownTabs.size()))
        return shownTabs[(size_t) index];

    return {};
}

void ViewArea::currentTabChanged (int index, const juce::String&)
{
    if (! juce::isPositiveAndBelow (index, (int) shownTabs.size()))
        return;

    // The tab's view moves into its holder here (from wherever it was), and the device tabs pick the Devices view's page.
    const auto tab = shownTabs[(size_t) index];
    auto& holder = holders[(size_t) tab];
    holder.addAndMakeVisible (getViewComponent (tab));
    holder.resized();

    if (tab == ViewTab::instrument || tab == ViewTab::effects)
        views.devices.showPage (tab == ViewTab::instrument ? DevicesView::Page::instrument : DevicesView::Page::effects);

    refreshTools();
}

TimelineEditor* ViewArea::getEditor (ViewTab tab) const
{
    switch (tab)
    {
        case ViewTab::playlist:
            return dynamic_cast<TimelineEditor*> (&views.playlist);
        case ViewTab::clipEditor:
            return &views.clipEditor.getEditor();
        case ViewTab::mixer:
        case ViewTab::instrument:
        case ViewTab::effects:
        default:
            return nullptr;
    }
}

void ViewArea::refreshTools()
{
    // The shown view's controls come here from wherever they were (the view's last area, or the other editor of the clip
    // editor's tab), and the controls of a view no longer shown here go.
    const auto shown = getShownTab();
    auto* editor = shown.has_value() ? getEditor (*shown) : nullptr;
    juce::Component* header = editor != nullptr ? &editor->getToolRow() : nullptr;

    if (shownTools != nullptr && shownTools != header && shownTools->getParentComponent() == this)
        removeChildComponent (shownTools);

    shownTools = header;

    if (header != nullptr && header->getParentComponent() != this)
        addAndMakeVisible (header);

    markEditorInUse();
    resized();
}

void ViewArea::markEditorInUse()
{
    auto& bar = getTabbedButtonBar();

    for (int i = 0; i < (int) shownTabs.size(); ++i)
    {
        if (auto* button = bar.getTabButton (i))
        {
            const auto* editor = getEditor (shownTabs[(size_t) i]);
            setTabInUse (*button, editor != nullptr && editor->isActive() && i == getCurrentTabIndex());
        }
    }
}

int ViewArea::getTabsLength() const
{
    // As juce::TabbedButtonBar adds up its tabs' best lengths, less what they overlap, which it keeps to itself.
    // JUCE workaround W29 (docs/juce-workarounds.md)
    auto& bar = getTabbedButtonBar();
    auto& lf = bar.getLookAndFeel();
    const auto depth = getTabBarDepth();
    const auto overlap = lf.getTabButtonOverlap (depth) + lf.getTabButtonSpaceAroundImage() * 2;
    auto length = std::max (0, overlap);

    for (int i = 0; i < bar.getNumTabs(); ++i)
        if (auto* button = bar.getTabButton (i))
            length += button->getBestTabLength (depth) - overlap;

    return length;
}

void ViewArea::refreshTooltips (const CommandBridge& commands)
{
    shortcuts = &commands;
    refreshTabs();
}

ViewArea::TabText ViewArea::describeTab (ViewTab tab) const
{
    switch (tab)
    {
        case ViewTab::playlist:
            return { "Playlist", "Playlist: the song's tracks and their clips, over time" };
        case ViewTab::mixer:
            return { "Mixer", "Mixer: a strip for each track, with its devices, sends, pan and fader" };
        case ViewTab::clipEditor:
            return views.clipEditor.showsAudioClip()
                       ? TabText { "Audio clip", "Audio clip: the selected audio clip's edges, fades, gain, pitch and tempo" }
                       : TabText { "Piano roll", "Piano roll: the notes of the selected clips" };
        case ViewTab::instrument:
            return { "Instrument", "Instrument: the selected track's instrument, with its modulators and macros" };
        case ViewTab::effects:
        default:
            return { "Effects", "Effects: the selected track's effects, as cards, one open at a time" };
    }
}

void ViewArea::refreshTabs()
{
    auto& bar = getTabbedButtonBar();

    for (int i = 0; i < (int) shownTabs.size(); ++i)
    {
        const auto tab = shownTabs[(size_t) i];
        const auto [name, about] = describeTab (tab);
        setTabName (i, name);

        if (auto* button = bar.getTabButton (i))
        {
            button->setComponentID (getCommandID (tab));
            const auto text = about + ". Drag the tab onto another panel to move it there, or onto a panel's side to put it beside";

            // The audio clip editor has no key of its own.
            const auto keyed = shortcuts != nullptr && ! (tab == ViewTab::clipEditor && views.clipEditor.showsAudioClip());
            button->setTooltip (keyed ? withShortcut (*shortcuts, text, getCommandID (tab)) : text);
        }
    }

    refreshTools(); // the clip editor's tab shows the other editor's controls once it shows the other editor
}

juce::TabBarButton* ViewArea::createTabButton (const juce::String& name, int)
{
    return new TabButton (name, getTabbedButtonBar(), *this);
}

void ViewArea::popupMenuClickOnTab (int index, const juce::String&)
{
    if (! juce::isPositiveAndBelow (index, (int) shownTabs.size()))
        return;

    const auto view = getView (shownTabs[(size_t) index]);
    const auto other = getOtherRow (place.row);
    const juce::Component::SafePointer<ViewArea> safeThis (this);
    juce::PopupMenu menu;
    menu.addItem ("Move to " + getOtherAreaName (place.row),
                  [safeThis, view, other]
                  {
                      if (safeThis != nullptr && safeThis->onMove != nullptr)
                          safeThis->onMove (view, { other, 0 }, -1);
                  });
    menu.addItem ("Reset View Places",
                  [safeThis]
                  {
                      if (safeThis != nullptr && safeThis->onReset != nullptr)
                          safeThis->onReset();
                  });
    if (auto* tab = getTabbedButtonBar().getTabButton (index))
        menu.showMenuAsync (getContextMenuOptions (*tab));
}

void ViewArea::resized()
{
    juce::TabbedComponent::resized();
    leaveCorner (*this, cornerButtons); // the lower row's maximize, own window and hide, in its right area

    // While the shown view has controls: the tabs as wide as they need, and after a gap, a hairline and another gap, the
    // controls in the rest of the row up to the corner, the tabs leaving room for the controls' More button at least.
    if (shownTools != nullptr && shownTools->getParentComponent() == this)
    {
        auto& bar = getTabbedButtonBar();
        const auto row = bar.getBounds();
        const auto tabsWidth = std::min (getTabsLength(), std::max (0, row.getWidth() - ToolRowTint::fromTabs - ToolRowTint::button));
        bar.setBounds (row.withWidth (tabsWidth));
        shownTools->setBounds (row.withTrimmedLeft (tabsWidth + ToolRowTint::fromTabs));
    }

    repaint (getLocalBounds().withHeight (getTabBarDepth())); // the line between them, which moves with the tabs

    for (auto& holder : holders)
        holder.resized();
}

juce::Rectangle<int> ViewArea::getToolsDivider() const
{
    if (shownTools == nullptr || shownTools->getParentComponent() != this || ! shownTools->isVisible())
        return {};

    // In the middle of the room between the last tab and the first control.
    const auto row = getTabbedButtonBar().getBounds();
    const auto x = row.getRight() + (ToolRowTint::fromTabs - ToolRowTint::divider) / 2;
    return { x, row.getY() + ToolRowTint::dividerInset, ToolRowTint::divider,
             std::max (0, row.getHeight() - 2 * ToolRowTint::dividerInset) };
}

void ViewArea::paint (juce::Graphics& g)
{
    {
        const juce::Graphics::ScopedSaveState state (g); // which keeps the clip JUCE's paint leaves to the views' area
        juce::TabbedComponent::paint (g);
    }

    if (const auto divider = getToolsDivider(); ! divider.isEmpty())
    {
        g.setColour (getPalette (*this).border);
        g.fillRect (divider);
    }
}

//==============================================================================
int ViewArea::getDropIndexAt (juce::Point<int> position) const
{
    auto& bar = getTabbedButtonBar();

    // Over the tabs: before the view whose tabs' middle is right of the pointer. Anywhere else: after the views.
    if (! bar.getBounds().contains (position))
        return -1;

    int index = 0;

    for (size_t i = 0; i < shownTabs.size(); ++i)
    {
        // Each view's tabs together: the devices' two are one view.
        auto last = i;

        while (last + 1 < shownTabs.size() && getView (shownTabs[last + 1]) == getView (shownTabs[i]))
            ++last;

        const auto* first = bar.getTabButton ((int) i);
        const auto* end = bar.getTabButton ((int) last);

        if (first != nullptr && end != nullptr && position.x - bar.getX() < (first->getX() + end->getRight()) / 2)
            return index;

        ++index;
        i = last;
    }

    return -1;
}

float ViewArea::getDropLineX (int index) const
{
    auto& bar = getTabbedButtonBar();
    int viewIndex = 0;

    for (size_t i = 0; i < shownTabs.size(); ++i)
    {
        if (i > 0 && getView (shownTabs[i]) == getView (shownTabs[i - 1]))
            continue;

        if (viewIndex++ == index)
            if (const auto* button = bar.getTabButton ((int) i))
                return (float) (bar.getX() + button->getX());
    }

    // After the views: past the last tab.
    if (const auto* last = shownTabs.empty() ? nullptr : bar.getTabButton ((int) shownTabs.size() - 1))
        return (float) (bar.getX() + last->getRight());

    return (float) bar.getX();
}

void ViewArea::setDropSides (bool beside, bool otherRow)
{
    canGoBeside = beside;
    canMakeRow = otherRow;
}

void ViewArea::setCornerButtons (int buttons)
{
    if (std::exchange (cornerButtons, buttons) != buttons)
        resized();
}

ViewArea::Drop ViewArea::getDropAt (juce::Point<int> position) const
{
    // Over the tab row (the tabs, or the shown view's controls beside them), among the tabs; on the views, a quarter of the way
    // in from their left or right edge, beside this area, while its row has room, and from its edge toward a row without
    // views, into that row; anywhere else, among the tabs too.
    if (getTabbedButtonBar().getBounds().contains (position) || position.y < getTabBarDepth())
        return Drop::tabs;

    const auto content = getLocalBounds().withTrimmedTop (getTabBarDepth());

    if (canGoBeside && position.x < content.getX() + content.getWidth() / 4)
        return Drop::left;

    if (canGoBeside && position.x >= content.getRight() - content.getWidth() / 4)
        return Drop::right;

    const auto towardOtherRow = place.row == Panel::song ? position.y >= content.getBottom() - content.getHeight() / 4
                                                         : position.y < content.getY() + content.getHeight() / 4;
    return canMakeRow && towardOtherRow ? Drop::otherRow : Drop::tabs;
}

void ViewArea::paintOverChildren (juce::Graphics& g)
{
    if (! drop.has_value())
        return;

    const auto accent = getPalette (*this).accent;
    const auto content = getLocalBounds().withTrimmedTop (getTabBarDepth());
    g.setColour (accent.withAlpha (ViewDropTint::wash));

    // Beside it, or in the other row: the half of it where the view would go, tinted, with a line along its edge.
    if (drop != Drop::tabs)
    {
        const auto half = drop == Drop::left         ? content.withWidth (content.getWidth() / 2)
                          : drop == Drop::right      ? content.withTrimmedLeft (content.getWidth() / 2)
                          : place.row == Panel::song ? content.withTrimmedTop (content.getHeight() / 2)
                                                     : content.withHeight (content.getHeight() / 2);
        g.fillRect (half);
        g.setColour (accent);
        g.drawRect (half.toFloat(), ViewDropTint::line);
        return;
    }

    // Among the tabs: the whole area tinted, and a line in the tab bar where the tab would go.
    g.fillRect (getLocalBounds());
    g.setColour (accent);
    const auto bar = getTabbedButtonBar().getBounds().toFloat();
    g.fillRect (juce::Rectangle<float> (getDropLineX (dropIndex.value_or (-1)) - ViewDropTint::line / 2.0f, bar.getY(), ViewDropTint::line,
                                        bar.getHeight()));
}

bool ViewArea::isInterestedInDragSource (const SourceDetails& details)
{
    return readViewDrag (details.description).has_value();
}

void ViewArea::itemDragEnter (const SourceDetails& details)
{
    itemDragMove (details);
}

void ViewArea::itemDragMove (const SourceDetails& details)
{
    const auto at = getDropAt (details.localPosition);
    const auto index = at == Drop::tabs ? std::optional (getDropIndexAt (details.localPosition)) : std::nullopt;

    if (at != drop || index != dropIndex)
    {
        drop = at;
        dropIndex = index;
        repaint();
    }
}

void ViewArea::itemDragExit (const SourceDetails&)
{
    drop.reset();
    dropIndex.reset();
    repaint();
}

void ViewArea::itemDropped (const SourceDetails& details)
{
    const auto at = drop.value_or (getDropAt (details.localPosition));
    const auto index = dropIndex.value_or (getDropIndexAt (details.localPosition));
    drop.reset();
    dropIndex.reset();
    repaint();

    const auto view = readViewDrag (details.description);

    if (! view.has_value())
        return;

    if ((at == Drop::left || at == Drop::right) && onPlaceBeside != nullptr)
        onPlaceBeside (*view, place.row, at == Drop::left);
    else if (at == Drop::otherRow && onMove != nullptr)
        onMove (*view, { getOtherRow (place.row), 0 }, -1);
    else if (onMove != nullptr)
        onMove (*view, place, index);
}

//==============================================================================
ViewRow::ViewRow (Panel which, const ViewArea::Views& views)
    : row (which),
      divider (which == Panel::song ? "Line between the upper areas" : "Line between the lower areas", true)
{
    setTitle (row == Panel::song ? "Upper row" : "Lower row");

    for (int column = 0; column < 2; ++column)
    {
        areas[(size_t) column] = std::make_unique<ViewArea> (ViewPlace { row, column }, views);
        addChildComponent (*areas[(size_t) column]);
    }

    // Dragged, the line gives one area more of the row and the other less, each keeping its least; double-clicked, each
    // area has half again.
    divider.onDragStart = [this] { shareAtDragStart = share; };
    divider.onDrag = [this] (int distance)
    {
        const auto room = std::max (1, getWidth() - Shell::dividerSize);
        const auto least = std::min (0.5, (double) Shell::minimumAreaWidth / room);
        share = juce::jlimit (least, 1.0 - least, shareAtDragStart + (double) distance / room);
        resized();

        if (onShareChanged != nullptr)
            onShareChanged();
    };
    divider.onDoubleClick = [this]
    {
        share = 0.5;
        resized();

        if (onShareChanged != nullptr)
            onShareChanged();
    };

    addChildComponent (divider);
}

void ViewRow::setViews (const ViewPlaces::Row& views)
{
    for (size_t column = 0; column < 2; ++column)
    {
        areas[column]->setViews (views[column]);
        areas[column]->setVisible (! views[column].empty());
    }

    resized();
}

bool ViewRow::isEmpty() const noexcept
{
    return areas[0]->isEmpty() && areas[1]->isEmpty();
}

bool ViewRow::holds (ViewTab tab) const
{
    return areas[0]->holds (tab) || areas[1]->holds (tab);
}

ViewArea& ViewRow::getAreaOf (ViewTab tab)
{
    return areas[1]->holds (tab) ? *areas[1] : *areas[0];
}

void ViewRow::resized()
{
    // Two areas side by side at their shares, with the line between them; or one, the whole row. The lower row's panel
    // buttons are in the right one's corner; the upper row has none.
    const auto both = ! areas[0]->isEmpty() && ! areas[1]->isEmpty();
    const auto buttons = row == Panel::song ? 0 : Shell::panelCornerButtons;
    auto area = getLocalBounds();
    divider.setVisible (both);

    if (both)
    {
        const auto room = std::max (0, area.getWidth() - Shell::dividerSize);
        areas[0]->setBounds (area.removeFromLeft (juce::roundToInt (share * room)));
        divider.place (area.removeFromLeft (Shell::dividerSize));
        areas[1]->setBounds (area);
        areas[0]->setCornerButtons (0);
        areas[1]->setCornerButtons (buttons);
    }
    else
    {
        for (auto& each : areas)
        {
            each->setBounds (area);
            each->setCornerButtons (buttons);
        }
    }

    if (onLayout != nullptr)
        onLayout();
}
} // namespace phazite::ui
