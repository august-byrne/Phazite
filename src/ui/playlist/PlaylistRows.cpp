// SPDX-License-Identifier: AGPL-3.0-or-later
// The playlist's tracks shown as rows, and their clips on them.
#include "PlaylistParts.h"
#include "TrackHeights.h"
#include "model/mixer/MixerModel.h"

#include <algorithm>
#include <array>
#include <functional>
#include <optional>
#include <utility>
#include <vector>

#include <PhaziteText/ui-playlist.h>

namespace phazite::ui
{
namespace words = ::phazite::text::ui::playlist::playlistRows;

namespace
{
    constexpr int shrunkHeight = 20; // a track Shrink Other Tracks makes small

    // Outside the playlist, whose base keeps its own timer to itself.
    void callAfter (int milliseconds, std::function<void()> action)
    {
        juce::Timer::callAfterDelay (milliseconds, std::move (action));
    }

    // A clip is kept as a picture (layOutClips()) only so wide and so large, in pixels: a picture takes the clip's width by its
    // height in memory, four bytes a pixel (four times as many on a display at 200 %), and the graphics card takes none wider
    // than 16,384 of its pixels.
    constexpr int widestClipPicture = 4096;
    constexpr int largestClipPicture = 4096 * 96;
} // namespace

std::vector<TrackRow> Playlist::getShownRows() const
{
    auto shown = getPlaylistRows (context);

    if (auto master = getMasterRow (context))
        shown.push_back (std::move (*master));

    // A track whose last clip a drag takes away turns thin once the mouse is up (lanesMouseUp()): the rows below it would move
    // up under the pointer, and the drag's next move take the clip a row further.
    if (gesture != nullptr)
        for (auto& row : shown)
            if (const auto held = rowOf.find (row.id); held != rowOf.end() && ! rows[(size_t) held->second].track.takesInOnly)
                row.takesInOnly = false;

    return shown;
}

void Playlist::rebuild()
{
    // Tracks in collapsed folders aren't shown. The master shows under them while it has automation lanes.
    const auto shown = getShownRows(); // before the rows it reads go
    rows.clear();
    rowOf.clear();

    for (const auto& track : shown)
    {
        rowOf[track.id] = (int) rows.size();
        rows.push_back ({ track });

        for (const auto& lane : getAutomationLanes (context, track.id))
            rows.back().lanes.push_back ({ lane });
    }

    // The headers of tracks that are still shown are kept; the hidden or deleted tracks' go. Those of the rows that come into
    // view are made as the rows are laid out (layOutHeaders()).
    headers.dropIf ([this] (TrackID track, const TrackHeader&) { return ! rowOf.contains (track); });

    // The rows change whatever a click holds (canRowsChange()): one of those kept tall may be gone.
    if (shrinksOthers && ! isMouseButtonDown (true))
        readTracksKeptTall();

    rebuildLanes();
    rebuildClips();
    layOutRows();
    updateHeaders();
    updateLanes();
    updateClips();
    updateCollapseAllButton();
    ruler.repaint();
    noteLanes();
}

void Playlist::layOutRows()
{
    // Pinned rows go in the band at the top; the rest follow each other below it.
    auto pinnedTop = 0, scrollingTop = 0;

    for (size_t i = 0; i < rows.size(); ++i)
    {
        auto& row = rows[i];
        auto& top = row.track.pinned ? pinnedTop : scrollingTop;
        const auto shrunk = isShrunk (row.track.id);
        row.top = top;
        // The master's, which holds no clips and shows for its lanes, is a thin row over them.
        row.height = row.track.kind == TrackType::master ? TrackHeight::collapsed : shrunk ? shrunkHeight : getShownTrackHeight (row.track);

        // Its lanes under it, unless it is shrunk: thin rows while it is one, or each that is collapsed, but never hidden, as
        // their automation plays (Shrink Other Tracks is a view of some tracks only). A folder collapses by hiding its tracks.
        const auto collapsesLanes = row.track.collapsed && row.track.kind != TrackType::folder;
        row.lanesHeight = 0;

        for (auto& lane : row.lanes)
        {
            lane.collapsed = collapsesLanes || lane.lane.collapsed;
            lane.top = row.height + row.lanesHeight;
            lane.height = shrunk ? 0 : lane.collapsed ? TrackHeight::collapsed : lane.lane.height;
            row.lanesHeight += lane.height;
        }

        top += row.getTotalHeight();
    }

    layOutStripRuns();
    pinnedHeight = std::min (pinnedTop, lanes->getHeight() / 2); // the band leaves room for the rest
    contentHeight = scrollingTop;

    pinnedHeaders.setBounds (0, 0, headerWidth, pinnedHeight);
    scrollingHeaders.setBounds (0, pinnedHeight, headerWidth, std::max (0, headerColumn.getHeight() - pinnedHeight));
    // The scrolling leaves room under the last track, to add one there.
    headerContent.setSize (headerWidth, std::max (contentHeight + TrackHeight::standard, scrollingHeaders.getHeight()));
    underHeaders->setBounds (headerContent.getLocalBounds().withTrimmedTop (contentHeight));

    // While the song has no tracks, what to do, over the lanes.
    const auto empty = rows.empty() && context.hasProject();

    for (auto* label : { &emptyTitle, &emptyText })
    {
        label->setVisible (empty);

        if (empty)
            label->toFront (false);
    }

    pinnedClips.setBounds (0, 0, lanes->getWidth(), pinnedHeight);
    scrollingClips.setBounds (0, pinnedHeight, lanes->getWidth(), std::max (0, lanes->getHeight() - pinnedHeight));

    // Keeps it in range, and moves the headers and clips with it, making those that come into view: where the rows are, or
    // were going (TimelineEditor::scrollRowsTo()).
    setScrollY (getScrolls().getRowsTarget().value_or (scrollY));
}

Playlist::ItemsInView Playlist::findItemsInView() const
{
    // The scrolling rows' headers and lanes, top to bottom: those the view shows, and one more at either end, which the Tab key
    // goes on to. The pinned ones are in their band, always in view.
    ItemsInView inView;
    inView.headers.assign (rows.size(), false);
    inView.lanes.resize (rows.size());

    struct Item
    {
        size_t row;
        int lane; // -1 for the row's header
        int top, height;
    };

    std::vector<Item> items;

    for (size_t i = 0; i < rows.size(); ++i)
    {
        const auto& row = rows[i];
        inView.lanes[i].assign (row.lanes.size(), false);

        if (row.track.pinned)
        {
            inView.headers[i] = true;

            for (size_t j = 0; j < row.lanes.size(); ++j)
                inView.lanes[i][j] = row.lanes[j].height > 0;

            continue;
        }

        items.push_back ({ i, -1, row.top, row.height });

        for (size_t j = 0; j < row.lanes.size(); ++j)
            if (row.lanes[j].height > 0)
                items.push_back ({ i, (int) j, row.top + row.lanes[j].top, row.lanes[j].height });
    }

    const auto visibleHeight = lanes->getHeight() - pinnedHeight;
    auto first = -1, last = -1;

    for (int k = 0; k < (int) items.size(); ++k)
    {
        if (items[(size_t) k].top + items[(size_t) k].height > scrollY && items[(size_t) k].top < scrollY + visibleHeight)
        {
            first = first < 0 ? k : first;
            last = k;
        }
    }

    if (first < 0)
        return inView;

    for (auto k = std::max (0, first - 1); k <= std::min ((int) items.size() - 1, last + 1); ++k)
    {
        const auto& item = items[(size_t) k];

        if (item.lane < 0)
            inView.headers[item.row] = true;
        else
            inView.lanes[item.row][(size_t) item.lane] = true;
    }

    return inView;
}

void Playlist::layOutHeaders (const ItemsInView& inView)
{
    // Those of rows that left go, but not while they are in use: a name being typed, a header dragged while the tracks
    // scroll.
    headers.dropUnwanted ([&] (TrackID track) { return (bool) inView.headers[(size_t) rowOf.at (track)]; },
                          [] (TrackID, const TrackHeader& header)
                          { return header.hasKeyboardFocus (true) || header.isMouseButtonDown (true); });

    auto shownCount = 0;

    for (size_t i = 0; i < rows.size(); ++i)
    {
        const auto& row = rows[i];

        if (! inView.headers[i])
            continue;

        ++shownCount;

        // A header made as its row comes into view shows its track as it is, and nothing of another.
        headers.keepOrMake (row.track.id, making,
                            [&]
                            {
                                auto header = std::make_unique<TrackHeader> (static_cast<TrackHeader::Owner&> (*this), context, row.track);
                                showOnHeader (*header, row);
                                return header;
                            });
    }

    for (auto [track, header] : headers)
    {
        const auto& row = rows[(size_t) rowOf.at (track)];
        auto& parent = row.track.pinned ? pinnedHeaders : headerContent;

        if (header.getParentComponent() != &parent)
            parent.addAndMakeVisible (header);

        header.setBounds (0, row.top, headerWidth, row.height);
        header.setStripRuns (row.runs);
    }

    // What a screen reader hears of the headers' column: how many tracks there are, and how many have headers here.
    const auto described = rows.empty() ? juce::String (words::noTracks) : juce::String (words::headers ((int) rows.size(), shownCount));

    if (headerColumn.getDescription() != described)
        headerColumn.setDescription (described);
}

bool Playlist::isShownBelow (const TrackRow& track) const
{
    // The master's channel is an empty ID (MixerModel.h); a track's is its own.
    return shownChannel.has_value() && *shownChannel == (track.kind == TrackType::master ? TrackID() : track.id);
}

void Playlist::showOnHeader (TrackHeader& header, const Row& row) const
{
    header.update (row.track, selection.isSelected (row.track.id), isShownBelow (row.track));
    header.setStripRuns (row.runs);

    // While the selected tracks are dragged by their headers, theirs are faint (fadeMovingHeaders()).
    if (headersFaded)
    {
        const auto selected = selection.getTracks();
        const auto id = row.track.id;
        const auto moves = std::any_of (selected.begin(), selected.end(),
                                        [this, id] (TrackID track) { return track == id || isInside (context, id, track); });
        header.setAlpha (moves ? TrackDropTint::moving : 1.0f);
    }
}

void Playlist::headerFocusedByKeys (TrackID track)
{
    focusedByKeys (track, std::nullopt);
}

void Playlist::focusedByKeys (TrackID track, std::optional<ParameterRef> lane)
{
    // The track's header, or one of its lanes, all of it in view; after the focus has moved (this is called as it moves), so
    // that nothing goes in the middle of that.
    juce::MessageManager::callAsync (
        [safe = juce::Component::SafePointer<Playlist> (this), track, lane]
        {
            if (safe == nullptr)
                return;

            const auto index = safe->getRowOf (track);

            if (index < 0)
                return;

            const auto& row = safe->rows[(size_t) index];

            if (! lane.has_value())
            {
                safe->scrollToShowSpan (row, 0, row.height);
                return;
            }

            for (const auto& each : row.lanes)
                if (each.lane.parameter == *lane)
                    safe->scrollToShowSpan (row, each.top, each.height);
        });
}

void Playlist::scrollToShowSpan (const Row& row, int top, int height)
{
    // Pinned rows are always in view.
    if (row.track.pinned)
        return;

    const auto visibleHeight = lanes->getHeight() - pinnedHeight;
    const auto spanTop = row.top + top;

    if (spanTop < scrollY)
        setScrollY (spanTop);
    else if (spanTop + height > scrollY + visibleHeight)
        setScrollY (spanTop + height - visibleHeight);
}

void Playlist::trackHeightChanged()
{
    // The same tracks, taller or shorter or collapsed: the rows as the model keeps them now. (A folder collapsed or
    // opened shows other tracks: then the rows are built again.)
    const auto fresh = getShownRows();
    const auto same =
        fresh.size() == rows.size()
        && std::equal (fresh.begin(), fresh.end(), rows.begin(), [] (const TrackRow& a, const Row& b) { return a.id == b.track.id; });

    if (! same)
    {
        rebuild();
        return;
    }

    for (size_t i = 0; i < rows.size(); ++i)
        rows[i].track = fresh[i];

    refreshLanes(); // shown or hidden, taller or shorter; and lays out the rows
    updateHeaders();
}

void Playlist::layOutStripRuns()
{
    // The columns each row shows, outermost first: the folders it is in, then itself. A row is in the folders that the rows
    // before it opened at its depths (getShownRows() gives them in their order, a folder before its tracks).
    std::vector<std::vector<TrackID>> columns (rows.size());
    std::vector<TrackID> open;

    for (size_t i = 0; i < rows.size(); ++i)
    {
        const auto& track = rows[i].track;
        open.resize ((size_t) std::max (0, track.depth));
        columns[i] = open;
        columns[i].push_back (track.id);
        open.push_back (track.id);
    }

    // How many columns two rows shown one under the other share, from the first: those marks run on from one into the other.
    const auto shared = [&columns] (size_t above, size_t below)
    {
        const auto& a = columns[above];
        const auto& b = columns[below];
        return (int) std::distance (a.begin(), std::mismatch (a.begin(), a.end(), b.begin(), b.end()).first);
    };

    // Rows follow each other in their band (the pinned one or the scrolling one), with the lanes shown under their tracks.
    std::array<std::optional<size_t>, 2> lastInBand;
    std::vector<int*> feet (rows.size()); // each row's foot: what of it runs on into the next row in its band

    for (size_t i = 0; i < rows.size(); ++i)
    {
        auto& row = rows[i];
        const auto all = row.track.depth + 1;
        auto& last = lastInBand[row.track.pinned ? 1 : 0];
        row.runs.fromAbove = last.has_value() ? std::min (row.track.depth, shared (*last, i)) : 0;
        row.runs.intoBelow = 0;

        // What runs on into it from the row above, from that row's foot (its last lane shown, or its header).
        if (last.has_value())
            *feet[*last] = row.runs.fromAbove;

        // Its lanes shown: all of its marks run on into each from above, and from each into the next.
        feet[i] = &row.runs.intoBelow;

        for (auto& lane : row.lanes)
        {
            lane.runs = {};

            if (lane.height <= 0)
                continue;

            *feet[i] = all;
            lane.runs.fromAbove = all;
            feet[i] = &lane.runs.intoBelow;
        }

        last = i;
    }
}

void Playlist::updateHeaders()
{
    shownChannel = getShownChannel (context);

    for (auto [track, header] : headers)
        showOnHeader (header, rows[(size_t) rowOf.at (track)]);
}

int Playlist::getRowTop (const Row& row) const
{
    return row.track.pinned ? row.top : pinnedHeight + row.top - scrollY;
}

void Playlist::setShrinksOthers (bool shouldShrink)
{
    shrinksOthers = shouldShrink;
    shrinkOthersButton.setToggleState (shouldShrink, juce::dontSendNotification);

    if (! shouldShrink)
    {
        layOutRowsInPlace();
        keptTall.clear(); // the next time starts from what is selected then
        tracksNamed.clear();
        return;
    }

    readTracksKeptTall();
    layOutRowsInPlace();

    // One of them whole in view, wherever the rows were scrolled.
    std::optional<int> first;

    for (size_t i = 0; i < rows.size(); ++i)
        if (isKeptTall (rows[i]))
        {
            if (isRowFullyInView ((int) i))
                return;

            if (! first.has_value())
                first = (int) i;
        }

    if (first.has_value())
        scrollToShow (*first);
}

bool Playlist::isShrunk (TrackID track) const
{
    return shrinksOthers && ! keptTall.empty()
           && std::none_of (keptTall.begin(), keptTall.end(),
                            [this, track] (TrackID kept) { return kept == track || isInside (context, kept, track); });
}

bool Playlist::isKeptTall (const Row& row) const
{
    return std::find (keptTall.begin(), keptTall.end(), row.track.id) != keptTall.end();
}

std::vector<TrackID> Playlist::findTracksNamed() const
{
    auto tracks = selection.getTracks();

    for (const auto id : selection.getClips())
        if (const auto clip = getClip (context, id);
            clip.has_value() && std::find (tracks.begin(), tracks.end(), clip->track) == tracks.end())
            tracks.push_back (clip->track);

    if (const auto channel = getSelectedChannel (context); tracks.empty() && channel.has_value() && channel->isValid())
        tracks.push_back (*channel); // a selected device's

    return tracks;
}

bool Playlist::readTracksKeptTall()
{
    auto kept = keptTall;

    if (auto named = findTracksNamed(); ! named.empty() && named != tracksNamed)
    {
        kept = named;
        tracksNamed = std::move (named);
    }

    // Those gone; one that comes back, by a Redo, is one that the selection names anew.
    if (std::erase_if (kept, [this] (TrackID track) { return ! getTrackRow (context, track).has_value(); }) > 0)
        tracksNamed.clear();

    if (const auto shown = getShownChannel (context); kept.empty() && shown.has_value() && shown->isValid())
        kept.push_back (*shown);

    return std::exchange (keptTall, kept) != kept;
}

bool Playlist::canRowsChange() const
{
    return ! rowsHeld && ! isMouseButtonDown (true);
}

void Playlist::updateShrunk()
{
    if (shrinksOthers && canRowsChange() && readTracksKeptTall())
        layOutRowsInPlace();
}

void Playlist::mouseWasLetGo (const juce::MouseEvent& e)
{
    if (! shrinksOthers)
        return;

    const auto isOn = [&e] (const juce::Component& part) { return e.eventComponent == &part || part.isParentOf (e.eventComponent); };
    const auto hold = ++rowHolds;
    rowsHeld = e.mouseWasClicked() && (isOn (*lanes) || isOn (headerColumn));

    if (! rowsHeld)
    {
        updateShrunk();
        return;
    }

    callAfter (juce::MouseEvent::getDoubleClickTimeout(),
               [safe = juce::Component::SafePointer<Playlist> (this), hold]
               {
                   if (safe == nullptr || safe->rowHolds != hold)
                       return;

                   safe->rowsHeld = false;
                   safe->updateShrunk();
               });
}

void Playlist::layOutRowsInPlace()
{
    // The first row in view of those kept tall, or else of all, is as far down the lanes afterwards, where the rows can be
    // scrolled so far.
    const auto findPlace = [this] (bool amongKept) -> std::optional<std::pair<TrackID, int>>
    {
        for (const auto& row : rows)
            if (const auto top = getRowTop (row); ! row.track.pinned && (! amongKept || isKeptTall (row))
                                                  && top + row.getTotalHeight() > pinnedHeight && top < lanes->getHeight())
                return std::pair { row.track.id, top };

        return std::nullopt;
    };
    auto place = findPlace (true);

    if (! place.has_value())
        place = findPlace (false);

    layOutRows();

    if (place.has_value())
        setScrollY (scrollY + getRowTop (rows[(size_t) rowOf.at (place->first)]) - place->second);
}

int Playlist::getRowAt (int y) const
{
    // In the pinned band, only pinned rows; below it, only the others.
    const auto inBand = y < pinnedHeight;

    for (size_t i = 0; i < rows.size(); ++i)
        if (const auto top = getRowTop (rows[i]); rows[i].track.pinned == inBand && y >= top && y < top + rows[i].getTotalHeight())
            return (int) i;

    return -1;
}

int Playlist::getRowOf (TrackID track) const
{
    const auto found = rowOf.find (track);
    return found != rowOf.end() ? found->second : -1;
}

TrackHeader* Playlist::getHeaderFor (TrackID track) const
{
    return headers.find (track);
}

void Playlist::makeRestLater()
{
    if (std::exchange (restPosted, true))
        return;

    juce::MessageManager::callAsync (
        [safe = juce::Component::SafePointer<Playlist> (this)]
        {
            if (safe == nullptr)
                return;

            safe->restPosted = false;
            // What is in view laid out again, making more of it (the components made repaint themselves).
            const MakingPass pass (*safe);
            const auto inView = safe->findItemsInView();
            safe->layOutHeaders (inView);
            safe->layOutClips();
            safe->layOutLanes (inView);
        });
}

void Playlist::setScrollY (int newScrollY)
{
    const MakingPass pass (*this);
    rowsPlaced(); // put there: a scroll by hand on its way is dropped

    // There is room for one more track under the last, to scroll to.
    const auto maxScroll = std::max (0, contentHeight + TrackHeight::standard - (lanes->getHeight() - pinnedHeight));
    scrollY = juce::jlimit (0, maxScroll, newScrollY);
    headerContent.setTopLeftPosition (0, -scrollY);
    const auto inView = findItemsInView();
    layOutHeaders (inView);
    layOutClips();
    layOutLanes (inView);
    lanes->repaint();
    updateVerticalScrollBar();
}

void Playlist::scrollToShow (int row)
{
    if (! juce::isPositiveAndBelow (row, (int) rows.size()) || rows[(size_t) row].track.pinned)
        return; // pinned rows are always in view

    const auto& r = rows[(size_t) row];
    const auto visibleHeight = lanes->getHeight() - pinnedHeight;

    if (r.top < scrollY)
        setScrollY (r.top);
    else if (r.top + r.getTotalHeight() > scrollY + visibleHeight)
        setScrollY (std::min (r.top, r.top + r.getTotalHeight() - visibleHeight)); // its top, where not all of it fits
}

bool Playlist::isRowFullyInView (int row) const
{
    if (! juce::isPositiveAndBelow (row, (int) rows.size()))
        return false;

    const auto& r = rows[(size_t) row];
    const auto visibleHeight = lanes->getHeight() - pinnedHeight;
    return r.track.pinned || (r.top >= scrollY && r.top + r.getTotalHeight() <= scrollY + visibleHeight);
}

void Playlist::updateVerticalScrollBar()
{
    const auto visibleHeight = std::max (1, lanes->getHeight() - pinnedHeight);
    verticalScrollBar.setRangeLimits (0.0, std::max (contentHeight + TrackHeight::standard, visibleHeight), juce::dontSendNotification);
    verticalScrollBar.setCurrentRange (scrollY, visibleHeight, juce::dontSendNotification);
    verticalScrollBar.setSingleStepSize (scrollPerNotch);
}

//==============================================================================
void Playlist::rebuildClips (bool whatClipsHoldChanged)
{
    // The clips on the rows as they are now. The components of those still there show them as they are now (one whose clip
    // and what it holds are as they were keeps its picture); those of clips that went go, and so do their waveforms.
    // layOutClips() makes the components of clips that come into view.
    shownClips.clear();
    shownSubRows.clear();
    clipIndex.clear();
    folderSummaries.clear();
    crossfadeSpots.clear(); // found again as the mouse comes over each track

    for (const auto& row : rows)
    {
        // A folder holds no clips: its row shows its tracks' (Lanes::paint()), unless it is thin, as an open one's is.
        if (row.track.kind == TrackType::folder && ! isShownThin (row.track))
            folderSummaries.emplace (row.track.id, getFolderSummary (context, row.track.id));

        auto clips = getClips (context, row.track.id);
        const auto subRows = getClipSubRows (clips);

        for (size_t i = 0; i < clips.size(); ++i)
        {
            clipIndex.emplace (clips[i].id, shownClips.size());
            shownClips.push_back (std::move (clips[i]));
            shownSubRows.push_back (subRows[i]);
        }
    }

    clipComponents.dropIf ([this] (ClipID id, const ClipComponent&) { return ! clipIndex.contains (id); });
    std::erase_if (waveforms, [this] (const auto& entry) { return ! clipIndex.contains (entry.first); });

    for (auto [id, component] : clipComponents)
        component.showClip (shownClips[clipIndex.at (id)], whatClipsHoldChanged);
}

void Playlist::showChangedClips (const SongChanges& changes)
{
    // The rows of the tracks the clips were on or went to are read again, their clips' sub-rows with them; every other row's
    // clips are as they were (a song can hold thousands, which took a fraction of a second to read, at every note added and
    // every step of a drag). The components of the clips that changed show them as they are now, and those of clips that went
    // go, with their waveforms; layOutClips() places the rest and makes those that come into view.
    const auto& tracks = changes.clipTracks.named;
    const auto isChanged = [&tracks] (TrackID track) { return std::binary_search (tracks.begin(), tracks.end(), track); };
    std::vector<ClipInfo> clipsNow;
    std::vector<ClipSubRow> subRowsNow;
    clipsNow.reserve (shownClips.size());
    subRowsNow.reserve (shownSubRows.size());
    size_t old = 0;

    for (const auto& row : rows)
    {
        // The row's clips as they were, together in the list (rebuildClips()).
        const auto start = old;

        while (old < shownClips.size() && shownClips[old].track == row.track.id)
            ++old;

        if (! isChanged (row.track.id))
        {
            for (auto i = start; i < old; ++i)
            {
                clipsNow.push_back (std::move (shownClips[i]));
                subRowsNow.push_back (shownSubRows[i]);
            }

            continue;
        }

        auto clips = getClips (context, row.track.id);
        const auto subRows = getClipSubRows (clips);

        for (size_t i = 0; i < clips.size(); ++i)
        {
            clipsNow.push_back (std::move (clips[i]));
            subRowsNow.push_back (subRows[i]);
        }

        crossfadeSpots.erase (row.track.id); // found again as the mouse comes over the track
    }

    // Where each clip is in the list now: the clips that changed may have gone, and the others moved along it.
    shownClips = std::move (clipsNow);
    shownSubRows = std::move (subRowsNow);

    for (const auto clip : changes.changedClips.named)
        clipIndex.erase (clip);

    for (size_t i = 0; i < shownClips.size(); ++i)
        clipIndex.insert_or_assign (shownClips[i].id, i);

    for (const auto clip : changes.changedClips.named)
    {
        if (const auto found = clipIndex.find (clip); found == clipIndex.end())
        {
            clipComponents.erase (clip);
            waveforms.erase (clip);
        }
        else if (auto* component = clipComponents.find (clip))
        {
            // In its track's look, which is another's if it moved to another track (its colour, frozen or not, heard or not).
            component->showClip (shownClips[found->second]);
            showLookOf (*component);
        }
    }

    // A folder's row that isn't thin shows its tracks' clips, at any depth (a track in a collapsed folder too, which has no row of
    // its own).
    for (const auto& row : rows)
    {
        if (row.track.kind != TrackType::folder || isShownThin (row.track)
            || std::none_of (tracks.begin(), tracks.end(),
                             [this, &row] (TrackID track) { return isInside (context, track, row.track.id); }))
            continue;

        folderSummaries.insert_or_assign (row.track.id, getFolderSummary (context, row.track.id));
        lanes->repaint (lanes->getRowArea (row));
    }

    layOutClips();
}

void Playlist::layOutClips()
{
    // A pinned track's clips are in the pinned layer, the others in the scrolling one, which keeps them out of the pinned
    // band; each layer's bounds are what of it shows. Components of clips that left the view go.
    std::unordered_map<ClipID, juce::Rectangle<int>> partsInView;

    // A layer's columns that show whole however far the lanes are moved while they scroll continuously (less than a step of
    // the view, a pixel at 100 %): all but a step's at either end, which their window (a step narrower than the lanes) shows
    // parts of (TimelineEditor::addTimelinePart()).
    const auto shownWhole = [step = getEditorView().getStep()] (const juce::Component& layer)
    { return layer.getBounds().reduced (step, 0); };

    for (size_t i = 0; i < shownClips.size(); ++i)
    {
        const auto& clip = shownClips[i];
        const auto row = getRowOf (clip.track);

        if (row < 0)
            continue;

        auto& layer = rows[(size_t) row].track.pinned ? pinnedClips : scrollingClips;
        const auto bounds = getClipBounds (clip);

        if (! bounds.intersects (layer.getBounds()))
            continue;

        auto* made = clipComponents.keepOrMake (clip.id, making, [&] { return makeClipComponent (clip); });

        if (made == nullptr)
            continue;

        auto& component = *made;

        if (component.getParentComponent() != &layer)
            layer.addAndMakeVisible (component, getZOrderFor (layer, i));

        component.setBounds (bounds - layer.getPosition());

        // Kept as a picture, which scrolling then only moves rather than painting it again (docs/archive/performance-audit.md,
        // section 16, option 16). A clip that draws the part of itself in view (an audio clip's waveform, a tag with its name
        // or marks, which stay in view) isn't kept while the view's left or right edge crosses it, at any part of a pixel, as
        // scrolling sideways then changes what it draws at every frame; kept, it draws its picture again when what shows of it
        // changes (a scroll up or down across it). None is kept larger than a picture should be. A clip's picture is also
        // dropped as it repaints (a change, a waveform loading).
        const auto& shown = component.getInfo();
        const auto drawsWhatShows = shown.kind == ClipType::audio || shown.linked || component.getLabel().isNotEmpty();
        const auto whole = shownWhole (layer);
        const auto across = bounds.getX() < whole.getX() || bounds.getRight() > whole.getRight();
        const auto part = bounds.getIntersection (layer.getBounds()) - bounds.getPosition();
        const auto keep = ! (drawsWhatShows && across) && bounds.getWidth() <= widestClipPicture
                          && bounds.getWidth() * bounds.getHeight() <= largestClipPicture;

        if (keep != (component.getCachedComponentImage() != nullptr))
            component.setBufferedToImage (keep);
        else if (const auto before = shownParts.find (clip.id);
                 keep && drawsWhatShows && before != shownParts.end() && before->second != part)
            component.repaint();

        partsInView[clip.id] = part;
    }

    // The clips that left the view go, none spared: their waveforms, which stay, let go of what they drew, as large as the part
    // of the clip that was in view, so that a long song's don't add up.
    clipComponents.dropUnasked ([] (ClipID, const ClipComponent&) { return false; },
                                [this] (ClipID gone)
                                {
                                    if (const auto found = waveforms.find (gone); found != waveforms.end() && found->second != nullptr)
                                        found->second->forgetDrawing();
                                });

    shownParts = std::move (partsInView);
}

void Playlist::waveformLoaded (ClipID clip)
{
    // Its clip's component, if in view, paints it again, dropping its picture.
    if (auto* component = clipComponents.find (clip))
        component->repaint();
}

std::unique_ptr<ClipComponent> Playlist::makeClipComponent (const ClipInfo& clip)
{
    auto component = std::make_unique<ClipComponent> (context, clip.id);
    component->showClip (clip);

    if (clip.kind == ClipType::audio)
    {
        auto& waveform = waveforms[clip.id];

        if (waveform == nullptr && waveformMaker != nullptr)
            waveform = waveformMaker->makeWaveform (context, clip.id, [this, id = clip.id] { waveformLoaded (id); });

        component->showWaveform (waveform.get());
    }

    showLookOf (*component);
    return component;
}

int Playlist::getZOrderFor (const juce::Component& layer, size_t index) const
{
    // Before the first of the layer's clips that comes after it in the list, so that clips that overlap show as the tools
    // find them.
    for (int i = 0; i < layer.getNumChildComponents(); ++i)
        if (const auto* other = dynamic_cast<const ClipComponent*> (layer.getChildComponent (i)))
            if (const auto found = clipIndex.find (other->getClip()); found != clipIndex.end() && found->second > index)
                return i;

    return -1;
}

void Playlist::updateClips()
{
    for (auto [id, component] : clipComponents)
        showLookOf (component);
}

void Playlist::showLookOf (ClipComponent& component) const
{
    // A clip shows in its track's colour, as the track's header does, frosted if the track is frozen, and faint while the track
    // isn't heard, muted or kept quiet by other tracks' solos, as other DAWs dim a muted track's clips (the owner, 2026-11-07).
    const auto track = component.getInfo().track;
    const auto row = getRowOf (track);
    const auto state = getMuteSolo (context, track);
    component.showLook (row >= 0 ? std::optional (rows[(size_t) row].track.colour) : std::nullopt,
                        selection.isSelected (component.getClip()), row >= 0 && rows[(size_t) row].track.frozen,
                        state.has_value() && (state->muted || state->silencedBySolo));
}

juce::Rectangle<int> Playlist::getClipBounds (const ClipInfo& clip) const
{
    const auto row = getRowOf (clip.track);

    if (row < 0)
        return {};

    const auto& r = rows[(size_t) row];
    const auto& timeline = getView();
    const auto left = timeline.beatToColumn (clip.range.getStart());
    const auto right = timeline.beatToColumn (clip.range.getEnd());

    // A clip fills its row down to the line under it (Lanes::paint()), which is all that keeps it apart from the next track's
    // clips, as in FL Studio and Ableton Live. Clips that overlap share the row out, one under another, a pixel apart.
    const auto found = clipIndex.find (clip.id);
    const auto subRow = found != clipIndex.end() ? shownSubRows[found->second] : ClipSubRow();
    const auto height = std::max (1, r.height - 1);
    const auto top = height * subRow.index / subRow.count;
    const auto bottom = height * (subRow.index + 1) / subRow.count - (subRow.index + 1 < subRow.count ? 1 : 0);
    return { left, getRowTop (r) + top, std::max (2, right - left), std::max (1, bottom - top) };
}

const ClipInfo* Playlist::getClipAt (juce::Point<int> position) const
{
    // In the pinned band, only the pinned tracks' clips. A clip shows over those before it in the list, so the last one
    // there is the one that is clicked.
    const auto inBand = position.y < pinnedHeight;

    for (auto i = shownClips.size(); i-- > 0;)
    {
        const auto& clip = shownClips[i];
        const auto row = getRowOf (clip.track);

        if (row >= 0 && rows[(size_t) row].track.pinned == inBand && getClipBounds (clip).contains (position))
            return &clip;
    }

    return nullptr;
}
} // namespace phazite::ui
