// SPDX-License-Identifier: AGPL-3.0-or-later
#include "Panels.h"
#include "model/arrangement/AudioClipModel.h"
#include "model/mixer/MixerModel.h"
#include "model/notes/NotesModel.h"
#include "model/project/ProjectContext.h"
#include "ui/audioclip/AudioClipEditor.h"
#include "ui/components/ToolRow.h"
#include "ui/input/CommandUI.h"
#include "ui/mixer/DevicesView.h"
#include "ui/pianoroll/PianoRoll.h"
#include "ui/theme/LookAndFeel.h"
#include "ui/theme/Materials.h"
#include "ui/theme/Popups.h"
#include "ui/theme/TrackHue.h"

#include <PhaziteText/ui-mixer.h>
#include <PhaziteText/ui-shell.h>
#include <algorithm>
#include <cmath>
#include <optional>
#include <utility>

namespace phazite::ui
{
namespace words = ::phazite::text::ui::shell;
namespace mixerWords = ::phazite::text::ui::mixer;

namespace
{
    constexpr int tabBarDepth = 32;
    constexpr int dragThreshold = 4;                    // how far a tab moves before it is dragged rather than clicked
    constexpr const char* dragPrefix = "phazite.view:"; // not user text: the start of a dragged view's description, by its key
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
    const char* getCommandID (View tab)
    {
        switch (tab)
        {
            case View::playlist:
                return "view.playlist";
            case View::mixer:
                return "view.mixer";
            case View::clipEditor:
                return "view.pianoRoll";
            case View::devices:
            default:
                return "view.devices";
        }
    }

    juce::String getMoveToOtherArea (Panel area)
    {
        return area == Panel::song ? words::viewAreas::moveTo::lower : words::viewAreas::moveTo::upper;
    }

    Panel getOtherRow (Panel row)
    {
        return row == Panel::song ? Panel::editor : Panel::song;
    }

    // Hands a grab of the keys to whatever has them, which changes nothing (ViewArea::Holder). JUCE workaround W69
    // (docs/juce-workarounds.md)
    struct KeysStayTraverser : public juce::KeyboardFocusTraverser
    {
        juce::Component* getDefaultComponent (juce::Component*) override { return juce::Component::getCurrentlyFocusedComponent(); }
    };

    // While a tab shows that nobody asked for: the keys stay where they are. Where nothing had them, JUCE's grab goes on up
    // the area's parents and finds something: that lets go of them again.
    struct KeysKept
    {
        KeysKept (bool& flag, juce::Component& in, bool keep)
            : setter (flag, keep || flag),
              area (in),
              hadKeys (juce::Component::getCurrentlyFocusedComponent() != nullptr),
              keeping (keep || flag)
        {
        }

        ~KeysKept()
        {
            if (auto* now = juce::Component::getCurrentlyFocusedComponent(); keeping && ! hadKeys && now != nullptr)
                if (area.getTopLevelComponent()->isParentOf (now))
                    now->giveAwayKeyboardFocus();
        }

        const juce::ScopedValueSetter<bool> setter;
        juce::Component& area;
        const bool hadKeys, keeping;
    };

    // A view by the name the settings and drags give it.
    std::optional<View> findView (const juce::String& name)
    {
        for (size_t i = 0; i < viewNames.size(); ++i)
            if (name == juce::String (viewNames[i]))
                return allViews[i];

        return {};
    }
} // namespace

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
    setTitle (words::viewAreas::titles::clipEditor);
    addAndMakeVisible (pianoRoll);
    addChildComponent (audioClipEditor);
    context.getSongSelection().addChangeListener (this);
    context.addListener (this);
}

ClipEditorView::~ClipEditorView()
{
    context.removeListener (this);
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
        followClipEditor (context, clip); // the lower panel shows its track (model/mixer/MixerModel.h)
    }
}

void ClipEditorView::openClipAtPlayhead (TrackID track)
{
    const auto playhead = getEditor().getPlayheadBeat();
    auto clip = getMidiClipNearest (context, track, playhead);

    if (! clip.has_value())
        clip = getAudioClipNearest (context, track, playhead);

    if (! clip.has_value())
        return;

    openClip (*clip);

    // It opened at its start, or as it was left. Looked for a thousandth of a beat on: a copy of a loop may start a hair after its
    // bar.
    if (const auto info = getClip (context, *clip); info.has_value() && info->range.contains (playhead + BeatDuration::fromBeats (1.0e-3)))
        getEditor().turnPageToPlayhead();
}

TimelineEditor& ClipEditorView::getEditor() const noexcept
{
    if (showingAudio)
        return audioClipEditor;

    return pianoRoll;
}

std::optional<TrackID> ClipEditorView::getShownTrack() const
{
    if (showingAudio)
    {
        if (const auto clip = getClip (context, audioClipEditor.getClip()))
            return clip->track;

        return {};
    }

    if (const auto track = pianoRoll.getTrack(); track.isValid())
        return track;

    return {};
}

void ClipEditorView::show (ClipType type)
{
    const auto audio = type == ClipType::audio;
    pianoRoll.setVisible (! audio);
    audioClipEditor.setVisible (audio);

    if (audio != showingAudio)
    {
        showingAudio = audio;

        // The editor that shows now heard of the selection before this did, hidden, and told the lower panel nothing of the clip
        // it took: where the selection asks for it by its clips (or notes), it tells it now (model/mixer/MixerModel.h:
        // followClipEditor()); where it shows for anything else (a song's change, a track or a device selected), what it held
        // while hidden may be another track's, so it shows the panel's track instead and tells the panel nothing new.
        const auto asked = isClipEditorAskedFor (context, type);

        if (audio)
            asked ? audioClipEditor.tellLowerPanel() : audioClipEditor.followLowerPanel();
        else
            asked ? pianoRoll.tellLowerPanel() : pianoRoll.followLowerPanel();

        if (onEditorChanged != nullptr)
            onEditorChanged();
    }
}

void ClipEditorView::changeListenerCallback (juce::ChangeBroadcaster*)
{
    if (const auto type = getClipTypeToEdit (context))
        show (*type);
}

void ClipEditorView::songChanged (const SongChanges& changes)
{
    // Tracks come or go (an Undo, a Redo), or the clip it shows went: the editor for what the lower panel's track holds.
    if (changes.tracks || (changes.clips && ! getShownTrack().has_value()))
        if (const auto type = getClipTypeToEdit (context))
            show (*type);
}

void ClipEditorView::resized()
{
    for (auto* editor : getChildren())
        editor->setBounds (getLocalBounds());
}

//==============================================================================
TrackTag::TrackTag()
{
    setInterceptsMouseClicks (false, false); // a click there is the tab row's
}

void TrackTag::show (std::optional<Shown> track)
{
    if (track == shown)
        return;

    shown = std::move (track);
    setTitle (shown.has_value() ? juce::String (words::viewAreas::shownTrack::title (shown->name)) : juce::String());
    repaint();
}

int TrackTag::getIdealWidth() const
{
    if (! shown.has_value())
        return 0;

    const auto mark = shown->colour.has_value() ? TrackStrip::width + Space::s : 0;
    return mark + (int) std::ceil (juce::GlyphArrangement::getStringWidth (juce::FontOptions (TextSize::body), shown->name));
}

void TrackTag::paint (juce::Graphics& g)
{
    if (! shown.has_value())
        return;

    // Its mark as tall as its name's text, then the name.
    auto area = getLocalBounds();
    const auto& p = getPalette (*this);

    if (shown->colour.has_value())
    {
        const auto mark = area.removeFromLeft (TrackStrip::width).toFloat();
        drawTrackMark (g, getLook (*this), p,
                       { .area = mark.withSizeKeepingCentre (mark.getWidth(), std::min (mark.getHeight(), TextSize::body)),
                         .colour = getTrackHue (*shown->colour, *this),
                         .ground = p.surface }); // the tab row's
        area.removeFromLeft (Space::s);
    }

    g.setColour (p.textMuted);
    g.setFont (juce::FontOptions (TextSize::body));
    g.drawText (shown->name, area, juce::Justification::centredLeft, true);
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
            container->startDragging (makeViewDrag (viewArea.shownTabs[(size_t) index]), this,
                                      juce::ScaledImage (createComponentSnapshot (getLocalBounds())));
        }
    }

    void mouseUp (const juce::MouseEvent& e) override
    {
        // A click on the tab that shows already changes no tab, and is still the user's choice of it: the tab that the
        // selection brings back doesn't take its place. (Taken here, not in clicked(): JUCE's tab button keeps Button's
        // other clicked() to itself, so GCC lets no class derived from it override either.)
        if (! dragging && ! e.mods.isPopupMenu() && e.mouseWasClicked() && contains (e.getPosition()))
            if (const auto index = getIndex(); juce::isPositiveAndBelow (index, (int) viewArea.shownTabs.size()))
                viewArea.chosen = viewArea.shownTabs[(size_t) index];

        dragging = false;
        juce::TabBarButton::mouseUp (e);
    }

    // A view tab, its name bare, the one in front with its line under it (LookAndFeel::drawViewTab()).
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

std::unique_ptr<juce::ComponentTraverser> ViewArea::Holder::createKeyboardFocusTraverser()
{
    if (keysStay != nullptr && *keysStay)
        return std::make_unique<KeysStayTraverser>();

    return juce::Component::createKeyboardFocusTraverser();
}

ViewArea::ViewArea (ViewPlace which, const Views& shown)
    : juce::TabbedComponent (juce::TabbedButtonBar::TabsAtTop),
      place (which),
      views (shown)
{
    namespace areas = words::viewAreas::areas;
    setTitle (place.row == Panel::song ? (place.column == 0 ? areas::upper : areas::upperRight)
                                       : (place.column == 0 ? areas::lower : areas::lowerRight));
    setTabBarDepth (tabBarDepth);
    setOutline (0);

    for (auto& holder : holders)
    {
        holder.setTitle (words::viewAreas::titles::view);
        holder.keysStay = &keysStay;
    }

    addChildComponent (trackTag);
}

ViewArea::~ViewArea() = default;

juce::Component& ViewArea::getViewComponent (View tab) const
{
    switch (tab)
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

void ViewArea::setViews (const std::vector<View>& held)
{
    if (held == heldViews)
        return;

    heldViews = held;

    if (chosen.has_value() && ! holds (*chosen))
        chosen.reset();

    updateTabs();
}

void ViewArea::setApplies (View view, bool doesApply)
{
    if (std::exchange (applies[(size_t) view], doesApply) != doesApply)
        updateTabs();
}

void ViewArea::updateTabs()
{
    std::vector<View> applying;

    for (const auto view : heldViews)
        if (applies[(size_t) view])
            applying.push_back (view);

    if (applying == shownTabs)
        return;

    // The tab that shows counts as chosen where none was: it shows again when its tab is back.
    const auto before = getShownTab();

    if (! chosen.has_value())
        chosen = before;

    // The tabs follow the selection here, or the views' places: no key or click asked for the tab that shows.
    const juce::ScopedValueSetter<bool> setting (settingTabs, true);
    const KeysKept keys (keysStay, *this, true);

    // What has the keys here, which clearing the tabs hides, and JUCE then gives them to something else: they come back to it
    // below. JUCE workaround W69 (docs/juce-workarounds.md)
    auto* focused = juce::Component::getCurrentlyFocusedComponent();
    const auto hadKeys = isParentOf (focused);
    const juce::Component::SafePointer<juce::Component> keysWere (hadKeys ? focused : nullptr);
    clearTabs();
    shownTabs = std::move (applying);

    for (const auto tab : shownTabs)
        addTab (describeTab (tab).name, juce::Colours::transparentBlack, &holders[(size_t) tab], false); // each view paints its own

    refreshTabs();

    // The view chosen last here, if its tab is there (back, perhaps); else the one that showed; else the first.
    const auto indexOf = [this] (std::optional<View> view)
    {
        const auto at = view.has_value() ? std::find (shownTabs.begin(), shownTabs.end(), *view) : shownTabs.end();
        return at != shownTabs.end() ? (int) std::distance (shownTabs.begin(), at) : -1;
    };

    if (! shownTabs.empty())
        setCurrentTabIndex (std::max (0, indexOf (chosen) >= 0 ? indexOf (chosen) : indexOf (before)));

    resized();
    repaint(); // the word in the tabs' place, where none is left

    // Back to what had them, or, where that went with its tab, to the view that shows now, as its key would give them to it.
    if (const auto shown = getShownTab(); hadKeys)
    {
        if (keysWere != nullptr && keysWere->isShowing())
            keysWere->grabKeyboardFocus();
        else if (shown.has_value() && getViewComponent (*shown).isShowing())
            getViewComponent (*shown).grabKeyboardFocus();
    }
}

bool ViewArea::holds (View view) const
{
    return std::find (heldViews.begin(), heldViews.end(), view) != heldViews.end();
}

bool ViewArea::offers (View view) const
{
    return std::find (shownTabs.begin(), shownTabs.end(), view) != shownTabs.end();
}

void ViewArea::showTab (View tab, bool keepKeys)
{
    if (holds (tab))
        chosen = tab; // which shows once its tab is back, where it has none now

    const KeysKept keys (keysStay, *this, keepKeys);

    if (const auto at = std::find (shownTabs.begin(), shownTabs.end(), tab); at != shownTabs.end())
        setCurrentTabIndex ((int) std::distance (shownTabs.begin(), at));
}

std::optional<View> ViewArea::getShownTab() const
{
    if (const auto index = getCurrentTabIndex(); juce::isPositiveAndBelow (index, (int) shownTabs.size()))
        return shownTabs[(size_t) index];

    return {};
}

void ViewArea::currentTabChanged (int index, const juce::String&)
{
    if (! juce::isPositiveAndBelow (index, (int) shownTabs.size()))
        return;

    // The tab's view moves into its holder here (from wherever it was). A tab clicked is the one chosen here.
    const auto tab = shownTabs[(size_t) index];

    if (! settingTabs)
        chosen = tab;

    auto& holder = holders[(size_t) tab];
    holder.addAndMakeVisible (getViewComponent (tab));
    holder.resized();
    refreshTools();
    refreshTrackTag();
}

TimelineEditor* ViewArea::getEditor (View tab) const
{
    switch (tab)
    {
        case View::playlist:
            return dynamic_cast<TimelineEditor*> (&views.playlist);
        case View::clipEditor:
            return &views.clipEditor.getEditor();
        case View::mixer:
        case View::devices:
        default:
            return nullptr;
    }
}

juce::Component* ViewArea::getToolsOf (View tab) const
{
    if (tab == View::devices)
        return views.devices.getHeaderRow();

    auto* editor = getEditor (tab);
    return editor != nullptr ? &editor->getToolRow() : nullptr;
}

DevicesView* ViewArea::getShownDevices() const
{
    return getShownTab() == View::devices && isParentOf (&views.devices) ? &views.devices : nullptr;
}

void ViewArea::refreshTools()
{
    // The shown view's controls come here from wherever they were (the view's last area, the other editor of the clip
    // editor's tab, the Devices view's device shown before), and the controls of a view no longer shown here go.
    const auto shown = getShownTab();
    auto* header = shown.has_value() ? getToolsOf (*shown) : nullptr;

    if (shownTools != nullptr && shownTools != header && shownTools->getParentComponent() == this)
    {
        if (auto* row = dynamic_cast<ToolRow*> (shownTools.getComponent()))
            row->onIdealWidthChanged = nullptr;

        removeChildComponent (shownTools);
    }

    shownTools = header;

    if (header != nullptr && header->getParentComponent() != this)
        addAndMakeVisible (header);

    // As its controls' widths change (a device's mode switched, its More shown, an editor's grid named otherwise), the row is
    // laid out again with the track's name beside it, which gives way first and comes back where there is room.
    if (auto* row = dynamic_cast<ToolRow*> (header))
        row->onIdealWidthChanged = [safe = juce::Component::SafePointer<ViewArea> (this)]
        {
            if (safe != nullptr)
                safe->resized();
        };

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

ViewArea::TabText ViewArea::describeTab (View tab) const
{
    switch (tab)
    {
        case View::playlist:
            return { words::commands::view::playlist::name, words::viewAreas::texts::playlistTheSongsTracks };
        case View::mixer:
            return { words::commands::view::mixer::name, words::viewAreas::texts::mixerAStripFor };
        case View::clipEditor:
            return views.clipEditor.showsAudioClip()
                       ? TabText { words::viewAreas::texts::audioClip, words::viewAreas::texts::audioClipTheSelected }
                       : TabText { words::viewAreas::texts::pianoRoll, words::viewAreas::texts::pianoRollTheNotes };
        case View::devices:
        default:
            return { words::commands::view::devices::name, words::viewAreas::texts::devicesTheSelectedTracks };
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
            const juce::String text (words::viewAreas::tabTip (about));

            // The audio clip editor has no key of its own.
            const auto keyed = shortcuts != nullptr && ! (tab == View::clipEditor && views.clipEditor.showsAudioClip());
            button->setTooltip (keyed ? withShortcut (*shortcuts, text, getCommandID (tab)) : text);
        }
    }

    refreshTools(); // the clip editor's tab shows the other editor's controls once it shows the other editor
    refreshTrackTag();
}

std::optional<TrackTag::Shown> ViewArea::findShownTrack() const
{
    const auto shown = getShownTab();

    if (! shown.has_value() || (*shown != View::clipEditor && *shown != View::devices))
        return {};

    const auto track = *shown == View::clipEditor ? views.clipEditor.getShownTrack() : views.devices.getChannel();

    if (! track.has_value())
        return {};

    if (! track->isValid())
        return TrackTag::Shown { .name = mixerWords::masterStrip::master }; // the master's channel is an empty ID

    if (const auto channel = getChannel (views.context, *track))
        return TrackTag::Shown { .name = channel->name, .colour = channel->colour };

    return {};
}

void ViewArea::refreshTrackTag()
{
    cancelPendingUpdate();
    const auto before = trackTag.getShown();
    trackTag.show (findShownTrack());

    if (trackTag.getShown() != before)
        resized();
}

juce::TabBarButton* ViewArea::createTabButton (const juce::String& name, int)
{
    return new TabButton (name, getTabbedButtonBar(), *this);
}

void ViewArea::popupMenuClickOnTab (int index, const juce::String&)
{
    if (! juce::isPositiveAndBelow (index, (int) shownTabs.size()))
        return;

    const auto view = shownTabs[(size_t) index];
    const auto other = getOtherRow (place.row);
    const juce::Component::SafePointer<ViewArea> safeThis (this);
    juce::PopupMenu menu;
    menu.addItem (getMoveToOtherArea (place.row),
                  [safeThis, view, other]
                  {
                      if (safeThis != nullptr && safeThis->onMove != nullptr)
                          safeThis->onMove (view, { other, 0 }, -1);
                  });
    menu.addItem (words::viewAreas::menu::resetViewPlaces,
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
    // Laid out once more where laying it out changed what it lays out (the Devices view's column, widened under the tabs, moved
    // the editor and so its header; a tool row's ideal width changed with its editor's), rather than within itself.
    if (layingOut)
    {
        layOutAgain = true;
        return;
    }

    const juce::ScopedValueSetter<bool> busy (layingOut, true);

    for (int round = 0; round < 3; ++round)
    {
        layOutAgain = false;
        layOut();

        if (! layOutAgain)
            break;
    }
}

void ViewArea::layOut()
{
    juce::TabbedComponent::resized();
    leaveCorner (*this, cornerButtons); // the lower row's maximize, own window and hide, in its right area

    // The tabs as wide as they need, leaving room for the controls' More button at least. After them, a gap with a hairline in
    // its middle, then the shown view's controls; in the Devices view, the column's line instead, which runs on up through the
    // row (the column at least as wide as the tabs over it), and the shown editor's header from the editor's content's left
    // edge. At the row's right end, before the corner's buttons with a gap before them, the track whose content the shown tab
    // shows: it takes only what the controls leave of their whole width, cut short, and goes where too little is left for its
    // mark and a few letters, before the controls give any of theirs up. The controls run on to the track's name, or where
    // there is none, to the corner.
    auto& bar = getTabbedButtonBar();
    const auto row = bar.getBounds();
    const auto hasTools = shownTools != nullptr && shownTools->getParentComponent() == this;
    const auto* tools = hasTools ? dynamic_cast<const ToolRow*> (shownTools.getComponent()) : nullptr;
    const auto tabsWidth =
        std::min (getTabsLength(), std::max (0, row.getWidth() - (hasTools ? ToolRowTint::fromTabs + ToolRowTint::button : 0)));
    const auto tabsRight = row.getX() + tabsWidth;
    auto toolsLeft = tabsRight + ToolRowTint::fromTabs;

    if (auto* devices = getShownDevices())
    {
        const auto origin = getLocalPoint (devices, juce::Point<int>());
        devices->setLeastColumnWidth (tabsRight + Space::xs - origin.x);

        if (const auto left = devices->getHeaderLeft())
            toolsLeft = origin.x + std::max (devices->getColumnWidth(), *left);
    }

    const auto toolsWidth = hasTools ? (tools != nullptr ? tools->getIdealWidth() : ToolRowTint::button) : 0;
    const auto cornerLeft = getWidth() - (cornerButtons > 0 ? Shell::getPanelCornerWidth (cornerButtons) : 0);
    const auto tagRight = cornerLeft - ToolRowTint::fromTabs;
    const auto tagIdeal = trackTag.getIdealWidth();
    const auto tagWidth = std::min (tagIdeal, tagRight - ToolRowTint::fromTabs - (hasTools ? toolsLeft + toolsWidth : tabsRight));
    const auto tagShows = trackTag.getShown().has_value() && tagWidth >= std::min (tagIdeal, ToolRowTint::nameLeast);
    trackTag.setVisible (tagShows);

    if (hasTools || tagShows)
        bar.setBounds (row.withWidth (tabsWidth));

    if (tagShows)
        trackTag.setBounds (tagRight - tagWidth, row.getY(), tagWidth, row.getHeight());

    if (hasTools)
    {
        const auto toolsRight = tagShows ? trackTag.getX() - ToolRowTint::fromTabs : row.getRight();
        shownTools->setBounds (std::min (toolsLeft, toolsRight), row.getY(), std::max (0, toolsRight - toolsLeft), row.getHeight());
    }

    // The tools run on to the card's top right corner where nothing comes after them (no corner buttons, no track's name): the
    // one at their end, as the row fills, takes a corner concentric with the card's.
    if (auto* toolRow = hasTools ? dynamic_cast<ToolRow*> (shownTools.getComponent()) : nullptr)
        toolRow->setCardCorner (cornerButtons == 0 && ! tagShows ? std::optional (juce::Point<float> (
                                                                       (float) (getWidth() - toolRow->getRight()), (float) toolRow->getY()))
                                                                 : std::nullopt);

    // The area is a panel's card (PanelCards), and its first tab's wash and focus ring sit in the card's top left corner, so
    // far in as the bar's place and a view tab's pill leave them (LookAndFeel::drawViewTab()): their corners concentric with
    // the card's, every tab's the row's.
    const auto depth = (float) getTabBarDepth();
    const juce::Point<float> gaps { (float) row.getX() + TabTint::pillInset,
                                    (float) row.getY() + (depth - std::min (TabTint::pillHeight, depth)) / 2.0f };

    for (int i = 0; i < bar.getNumTabs(); ++i)
        if (auto* tab = bar.getTabButton (i))
            setCardCornerGaps (*tab, gaps);

    repaint (getLocalBounds().withHeight (getTabBarDepth())); // the line between them, which moves with the tabs

    for (auto& holder : holders)
        holder.resized();
}

juce::Rectangle<int> ViewArea::getToolsDivider() const
{
    if (shownTools == nullptr || shownTools->getParentComponent() != this || ! shownTools->isVisible() || getShownDevices() != nullptr)
        return {};

    // In the middle of the room between the last tab and the first control.
    const auto row = getTabbedButtonBar().getBounds();
    const auto x = row.getRight() + (ToolRowTint::fromTabs - ToolRowTint::divider) / 2;
    return { x, row.getY() + ToolRowTint::dividerInset, ToolRowTint::divider,
             std::max (0, row.getHeight() - 2 * ToolRowTint::dividerInset) };
}

juce::Rectangle<int> ViewArea::getColumnLine() const
{
    auto* devices = getShownDevices();

    if (devices == nullptr)
        return {};

    const auto line = getLocalArea (devices, devices->getColumnLine());
    return { line.getX(), 0, line.getWidth(), std::max (0, line.getY()) };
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

    // The Devices view's column's line, through the tab row, as the view draws it below (ui/theme/Materials.h).
    if (const auto line = getColumnLine(); ! line.isEmpty())
        drawPlate (g, getLook (*this), getPalette (*this), { .kind = PlateKind::column, .area = line.toFloat(), .divider = line });

    // None of its views applies to what is selected (the clip editor alone here, and a folder or the master
    // selected): a word in their place.
    if (shownTabs.empty() && ! heldViews.empty())
    {
        const auto& p = getPalette (*this);
        g.fillAll (p.surface);
        g.setColour (p.textMuted);
        g.setFont (juce::FontOptions (TextSize::body));
        static const juce::String noClips (words::viewAreas::noClips);
        g.drawFittedText (noClips, getLocalBounds().reduced (Space::l), juce::Justification::centred, 3);
    }
}

//==============================================================================
int ViewArea::getDropIndexAt (juce::Point<int> position) const
{
    auto& bar = getTabbedButtonBar();

    // Over the tabs: before the view whose tabs' middle is right of the pointer. Anywhere else: after the views.
    if (! bar.getBounds().contains (position))
        return -1;

    for (int i = 0; i < (int) shownTabs.size(); ++i)
        if (const auto* tab = bar.getTabButton (i); tab != nullptr && position.x - bar.getX() < tab->getBounds().getCentreX())
            return i;

    return -1;
}

float ViewArea::getDropLineX (int index) const
{
    auto& bar = getTabbedButtonBar();

    if (juce::isPositiveAndBelow (index, (int) shownTabs.size()))
        if (const auto* button = bar.getTabButton (index))
            return (float) (bar.getX() + button->getX());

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
    {
        // Before the view whose tab it was dropped before, among the views held (one of them may have no tab now).
        const auto before = juce::isPositiveAndBelow (index, (int) shownTabs.size())
                                ? std::find (heldViews.begin(), heldViews.end(), shownTabs[(size_t) index])
                                : heldViews.end();
        onMove (*view, place, before != heldViews.end() ? (int) std::distance (heldViews.begin(), before) : -1);
    }
}

//==============================================================================
ViewRow::ViewRow (Panel which, const ViewArea::Views& views)
    : row (which),
      divider (which == Panel::song ? words::viewAreas::texts::lineBetweenTheUpper : words::viewAreas::texts::lineBetweenTheLower, true)
{
    setTitle (row == Panel::song ? words::viewAreas::titles::upperRow : words::viewAreas::titles::lowerRow);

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

bool ViewRow::holds (View tab) const
{
    return areas[0]->holds (tab) || areas[1]->holds (tab);
}

ViewArea& ViewRow::getAreaOf (View tab)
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
