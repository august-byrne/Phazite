// SPDX-License-Identifier: AGPL-3.0-or-later
#include "Inspector.h"
#include "InspectorPage.h"
#include "InspectorPages.h"
#include "model/arrangement/SongSelection.h"
#include "model/automation/AutomationModel.h"
#include "model/mixer/MixerModel.h"
#include "ui/theme/LookAndFeel.h"

#include <PhaziteText/ui-mixer.h>

#include <algorithm>
#include <utility>

namespace phazite::ui
{
namespace words = ::phazite::text::ui::mixer;

//==============================================================================
Inspector::Inspector (CommandBridge& bridge, ProjectContext& projectContext)
    : DisplayTicker::Display (static_cast<juce::Component&> (*this), 10.0),
      commands (bridge),
      context (projectContext)
{
    setOpaque (true); // it fills itself, so what is behind it needn't repaint with it
    setTitle (words::inspector::titles::inspector);
    view.setTitle (words::inspector::titles::properties); // what a screen reader says as the keys go to it, to scroll it
    view.setScrollBarsShown (true, false);
    view.setScrollBarThickness (6);
    addAndMakeVisible (view);
    context.addListener (this);
    context.getSongSelection().addChangeListener (this);
    showTarget();
}

Inspector::~Inspector()
{
    context.getSongSelection().removeChangeListener (this);
    context.removeListener (this);
}

juce::String Inspector::getShown() const
{
    return page != nullptr ? page->getKind() : juce::String();
}

Inspector::Target Inspector::getTarget() const
{
    if (! context.hasProject())
        return {};

    const auto& selection = context.getSongSelection();

    // Notes and automation points are selected on their own, with nothing else.
    if (auto notes = selection.getNotes(); ! notes.empty())
        return { .kind = Target::Kind::notes, .notes = std::move (notes) };

    if (auto points = selection.getSelectedAutomationPoints(); points.parameter.isValid() && ! points.indices.empty())
        return { .kind = Target::Kind::automation, .parameter = points.parameter, .points = std::move (points.indices) };

    if (auto clips = selection.getClips(); ! clips.empty())
        return { .kind = Target::Kind::clips, .clips = std::move (clips) };

    if (const auto sections = selection.getSections(); ! sections.empty())
        return { .kind = Target::Kind::section, .section = sections.front() };

    if (auto tracks = selection.getTracks(); tracks.size() > 1)
        return { .kind = Target::Kind::tracks, .tracks = std::move (tracks) };

    // A device's track, or the master, whose channel is an empty ID; else the track selected, the master among them.
    if (const auto channel = getSelectedChannel (context))
        return { .kind = Target::Kind::track, .track = channel->isValid() ? *channel : getMasterTrack (context) };

    return { .kind = Target::Kind::song };
}

void Inspector::showTarget()
{
    if (! isInSight (*this))
    {
        stale = true;
        return;
    }

    const auto wasStale = std::exchange (stale, false);
    const auto target = getTarget();

    if (target == shown && page != nullptr)
    {
        // The song may have changed while it couldn't be seen.
        if (wasStale)
        {
            page->refresh();
            layOutPage();
        }

        return;
    }

    // A page of the same kind takes what is selected now (another track, a rubber band's notes, clips or points, more at each
    // turn of the drag), rather than being made anew; but not while one of its controls is in the middle of an edit (a name
    // typed, a field dragged), which would go on to act on the items selected now.
    if (page != nullptr && ! page->isBeingEdited() && page->take (target))
    {
        // Another track or section at its top, as a page made for it shows it; clips, notes or points that a rubber band
        // selects more of at each turn of its drag stay where they were scrolled.
        if (target.kind == Target::Kind::track || target.kind == Target::Kind::section)
            view.setViewPosition (0, 0);

        shown = target;
        resized();
        return;
    }

    shown = target;
    view.setViewedComponent (nullptr, false);
    page = nullptr;

    page = makeInspectorPage (commands, context, shown);

    if (page != nullptr)
    {
        page->onHeightChanged = [this] { layOutPage(); };
        view.setViewedComponent (page.get(), false);
        addAndMakeVisible (page->title); // over the rows, which scroll under them
        addAndMakeVisible (page->about);
    }

    resized();
}

void Inspector::layOutPage()
{
    if (page != nullptr)
    {
        const auto width = std::max (1, view.getWidth() - view.getScrollBarThickness());
        page->setSize (width, std::max (view.getHeight(), page->getPreferredHeight (width)));
        page->resized(); // its rows, where its size stays
    }
}

void Inspector::paint (juce::Graphics& g)
{
    g.fillAll (getPalette (*this).surface);
}

void Inspector::resized()
{
    // The page's title and the line under it over its rows, which scroll under them: a title as the left panel's views have
    // (ViewTitle), as tall and in the same text, the panel's X where their actions are.
    auto area = getLocalBounds();
    area.removeFromTop (SideBar::titleHeight);
    const auto about = area.removeFromTop (InspectorPage::aboutHeight);
    area.removeFromTop (Space::m);

    if (page != nullptr)
    {
        page->title.setBounds (getTitleRow().withTrimmedRight (std::max (SideBar::titlePadding, titleRoom)));
        page->about.setBounds (about);
    }

    view.setBounds (area);
    layOutPage();
}

juce::Rectangle<int> Inspector::getTitleRow() const
{
    return getLocalBounds().withHeight (SideBar::titleHeight);
}

void Inspector::setTitleRoom (int room)
{
    if (std::exchange (titleRoom, room) != room)
        resized();
}

void Inspector::projectChanged()
{
    page = nullptr; // another project's items can have the same IDs
    showTarget();
}

void Inspector::songChanged (const SongChanges& changes)
{
    if (changes.isLoopAlone())
        return; // nothing it shows is of the loop

    // What it shows may be gone, or changed.
    showTarget();

    if (stale || page == nullptr)
        return;

    if (changes.tracks || changes.clips || changes.sections || changes.chords || changes.devices || changes.automation || changes.tempo)
    {
        page->refresh();
        layOutPage();
    }
    else if (changes.view)
    {
        page->viewChanged();
    }
}

void Inspector::changeListenerCallback (juce::ChangeBroadcaster*)
{
    showTarget();
}

void Inspector::showWhereStale()
{
    if (stale && isInSight (*this))
        showTarget();
}

void Inspector::tick()
{
    if (page != nullptr)
        page->updateValues();
}
} // namespace phazite::ui
