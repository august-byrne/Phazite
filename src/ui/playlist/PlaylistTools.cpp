// SPDX-License-Identifier: AGPL-3.0-or-later
// The playlist's tools: what the mouse does in the lanes (ui/timeline/SmartTool.h), and the edits of the selected clips
// that the time line's commands make.
#include "PlaylistDrags.h"
#include "model/arrangement/ClipTakes.h"
#include "model/arrangement/TimelineModel.h"
#include "ui/input/CommandUI.h"
#include "ui/theme/LookAndFeel.h"

#include <algorithm>

#include <PhaziteText/ui-playlist.h>

namespace phazite::ui
{
namespace words = ::phazite::text::ui::playlist::playlistTools;

namespace
{
    // Made once, not at each move of the mouse.
    const juce::String emptySpaceHint (words::hints::emptySpace);
    const juce::String crossfadeHint (words::hints::crossfade);

    juce::MouseCursor::StandardCursorType getCursorFor (ClipZone zone)
    {
        switch (zone)
        {
            case ClipZone::trimStart:
            case ClipZone::trimEnd:
                return juce::MouseCursor::LeftRightResizeCursor;
            case ClipZone::fadeIn:
            case ClipZone::fadeOut:
                return juce::MouseCursor::CrosshairCursor;
            case ClipZone::selectRange:
                return juce::MouseCursor::IBeamCursor;
            case ClipZone::move:
            default:
                return juce::MouseCursor::DraggingHandCursor;
        }
    }

    juce::MouseCursor::StandardCursorType getCursorFor (Tool tool)
    {
        switch (tool)
        {
            case Tool::draw:
            case Tool::paint:
            case Tool::select:
            case Tool::zoom:
                return juce::MouseCursor::CrosshairCursor;
            case Tool::slice:
                return juce::MouseCursor::IBeamCursor;
            case Tool::slip:
                return juce::MouseCursor::LeftRightResizeCursor;
            case Tool::mute:
            case Tool::erase:
                return juce::MouseCursor::PointingHandCursor;
            case Tool::smart:
            default:
                return juce::MouseCursor::NormalCursor;
        }
    }
} // namespace

//==============================================================================
void Playlist::clipClicked (ClipID clip, const juce::ModifierKeys& mods)
{
    range.clear();
    readRange(); // shown at once

    // Ctrl or Shift adds the clip to the selection, or takes it out.
    if (! (mods.isCommandDown() || mods.isShiftDown()))
        selection.selectOnly (clip);
    else if (selection.isSelected (clip))
        selection.remove (clip);
    else
        selection.add (clip);
}

void Playlist::showClipMenu()
{
    auto& bridge = getCommands();
    juce::PopupMenu menu;
    addCommandItems (menu, bridge, { "edit.cut", "edit.copy", "edit.paste" });
    menu.addSeparator();
    addCommandItems (menu, bridge, { "edit.split", "edit.duplicate", "edit.duplicateAsAlias", "clip.makeUnique", "clip.consolidate" });
    menu.addSeparator();
    addCommandItems (menu, bridge, { "edit.mute", "edit.quantize" });

    juce::PopupMenu fadeShapes;
    addCommandItems (fadeShapes, bridge, { "clip.fadeLinear", "clip.fadeConvex", "clip.fadeConcave", "clip.fadeSCurve" });
    menu.addSubMenu (words::clipMenu::fadeShape, fadeShapes);
    addCommandItems (menu, bridge, { "clip.reverse", "clip.followTempo", "clip.quantizeAudio", "clip.normalize" });
    addCommandItems (menu, bridge, { "clip.convertToMidi", "clip.detectChords" });

    // A clip recorded round a looped range: its takes, the one it plays ticked, each one undo step (ClipTakes.h).
    for (const auto id : selection.getClips())
    {
        if (const auto takes = getClipTakes (context, id); takes.count > 1)
        {
            juce::PopupMenu takeMenu;

            for (int take = 1; take <= takes.count; ++take)
                takeMenu.addItem (words::clipMenu::takeNumber (take), true, take == takes.playing,
                                  [&projectContext = context, id, take] { setClipTake (projectContext, id, take); });

            takeMenu.addSeparator();
            addCommandItems (takeMenu, bridge, { "clip.previousTake", "clip.nextTake" });
            menu.addSubMenu (words::clipMenu::takes, takeMenu);
            break;
        }
    }

    menu.addSeparator();
    addCommandItems (menu, bridge, { "clip.exportMidi" });
    menu.addSeparator();
    addCommandItems (menu, bridge, { "edit.delete", "edit.deleteAndCloseGap" });
    menu.showMenuAsync (juce::PopupMenu::Options());
}

void Playlist::selectRange (BeatPosition from, BeatPosition to, int fromRow, int toRow)
{
    std::vector<TrackID> tracks;

    for (auto row = std::min (fromRow, toRow); row <= std::max (fromRow, toRow); ++row)
        if (juce::isPositiveAndBelow (row, (int) rows.size()))
            tracks.push_back (rows[(size_t) row].track.id);

    range.set (BeatRange::between (from, to), tracks);
    readRange(); // shown at once
}

std::optional<CrossfadeSpot> Playlist::findCrossfadeAt (juce::Point<int> position)
{
    const auto row = getRowAt (position.y);

    if (row < 0)
        return {};

    // The track's spots, as the model finds them once for the clips and the zoom as they are: clips a pixel apart count as
    // touching.
    if (! juce::exactlyEqual (crossfadeZoom, getView().pixelsPerBeat))
    {
        crossfadeSpots.clear();
        crossfadeZoom = getView().pixelsPerBeat;
    }

    const auto track = rows[(size_t) row].track.id;
    auto known = crossfadeSpots.find (track);

    if (known == crossfadeSpots.end())
        known = crossfadeSpots.emplace (track, getCrossfadeSpots (context, track, BeatDuration::fromBeats (1.0 / crossfadeZoom))).first;

    for (const auto& spot : known->second)
    {
        // Only where the two show side by side, in the same sub-row (clips that overlap show one under another), and in
        // the lower third of it, so the upper part still trims.
        const auto first = clipIndex.find (spot.first), second = clipIndex.find (spot.second);

        if (first == clipIndex.end() || second == clipIndex.end() || shownSubRows[first->second] != shownSubRows[second->second])
            continue;

        const auto bounds = getClipBounds (shownClips[first->second]);

        if (position.y >= bounds.getY() + bounds.getHeight() * 2 / 3 && position.y <= bounds.getBottom()
            && std::abs (getView().beatToX (spot.boundary) - position.x) <= 6.0)
            return spot;
    }

    return {};
}

ClipID Playlist::placeClip (int row, BeatPosition beat, bool snapStart)
{
    if (! juce::isPositiveAndBelow (row, (int) rows.size()))
        return {};

    // From the grid line at or before the beat.
    return phazite::placeClip (context, rows[(size_t) row].track.id, snapStart ? snapDown (beat, {}) : beat, lastClip);
}

//==============================================================================
bool Playlist::canNudgeSelection() const
{
    return ! range.isEmpty() || ! selection.getClips().empty() || hasSelectedAutomationPoints (context);
}

void Playlist::nudgeSelection (int direction)
{
    // A step of the grid as it is now, so what is seen is what moves: of the grid where the first of what moves is.
    if (hasSelectedAutomationPoints (context))
    {
        const auto selected = selection.getSelectedAutomationPoints();
        const auto points = getAutomationPoints (context, selected.parameter);
        const auto first = *std::min_element (selected.indices.begin(), selected.indices.end()); // they are in order by beat

        if (juce::isPositiveAndBelow (first, (int) points.size()))
            moveSelectedAutomationPoints (context, getGridMove (points[(size_t) first].beat, direction), 0.0f);

        readLanesPoints(); // its own edit, shown at once
        return;
    }

    if (const auto clips = selection.getClips(); ! clips.empty())
    {
        std::optional<BeatPosition> first;

        for (const auto id : clips)
            if (const auto clip = getClip (context, id); clip.has_value() && (! first.has_value() || clip->range.getStart() < *first))
                first = clip->range.getStart();

        if (first.has_value())
            nudgeClips (context, clips, getGridMove (*first, direction));

        return;
    }

    if (! range.isEmpty())
    {
        const auto r = range.getRange();
        const auto start = BeatPosition::fromBeats (std::max (0.0, (r.getStart() + getGridMove (r.getStart(), direction)).inBeats()));
        range.set ({ start, r.getLength() }, range.getTracks());
        readRange(); // shown at once
    }
}

bool Playlist::canQuantizeSelection() const
{
    return ! selection.getClips().empty();
}

std::optional<BeatRange> Playlist::getSelectedRange() const
{
    // A time range selected across tracks, or else the selected clips, from the first's start to the last's end.
    if (! range.isEmpty())
        return range.getRange();

    std::optional<BeatRange> shown;

    for (const auto id : selection.getClips())
        if (const auto clip = getClip (context, id))
            shown = shown.has_value() ? shown->getUnionWith (clip->range) : clip->range;

    return shown;
}

void Playlist::quantizeSelection()
{
    // To the grid as it is now, whether or not snapping is on: quantizing is asked for explicitly.
    quantizeClips (context, selection.getClips(), getTimelineGrid().getLines());
}

//==============================================================================
void Playlist::toolChanged()
{
    gesture = nullptr;
    setDragReadout ({});
    rubberBand = {};
    caughtEdge.reset();

    lanes->setMouseCursor (getCursorFor (getTool()));
    lanes->setDescription (getTool() == Tool::smart ? emptySpaceHint : describeTool (getTool()));
    lanes->repaint();
}

void Playlist::lanesMouseMove (const juce::MouseEvent& e)
{
    const auto currentTool = getTool();

    // The hint bar and the pointer say what the mouse does here. With the Smart Tool, and with Draw over a
    // clip, that depends on where on the clip it is.
    if (currentTool == Tool::smart && findCrossfadeAt (e.getPosition()).has_value())
    {
        lanes->setMouseCursor (juce::MouseCursor::LeftRightResizeCursor);
        lanes->setDescription (crossfadeHint);
        return;
    }

    const auto* clip = getClipAt (e.getPosition());

    if (clip != nullptr && (currentTool == Tool::smart || currentTool == Tool::draw))
    {
        const auto zone = getClipZone (getClipBounds (*clip).toFloat(), e.position, clip->kind == ClipType::audio);
        lanes->setMouseCursor (getCursorFor (zone));
        lanes->setDescription (describeClipZone (zone));
        return;
    }

    lanes->setMouseCursor (getCursorFor (currentTool));
    lanes->setDescription (currentTool == Tool::smart ? emptySpaceHint : describeTool (currentTool));
}

void Playlist::lanesMouseDown (const juce::MouseEvent& e)
{
    const SongSelection::ByPointer byPointer (selection); // what it selects is on what the user sees
    gesture = nullptr;
    setDragReadout ({});

    if (! context.hasProject())
        return;

    pressLanes (e);

    // A press that is a click until the mouse moves far enough: what a drag from it does.
    if (gesture != nullptr && gesture->isPending())
        gesture->propose (gesture->makeCandidate (*this));
}

void Playlist::pressLanes (const juce::MouseEvent& e)
{
    // The middle button moves the view, as a page by hand, as it does in the piano roll; it never edits.
    if (e.mods.isMiddleButtonDown())
    {
        gesture = std::make_unique<Gesture>();
        gesture->startPosition = e.getPosition();
        gesture->startScrollY = scrollY;
        gesture->begin (std::make_unique<Gesture::PanView> (*this));
        return;
    }

    // The master's row holds no clips, only the lanes under it.
    if (const auto row = getRowAt (e.y); row >= 0 && rows[(size_t) row].track.kind == TrackType::master && getTool() != Tool::zoom)
        return;

    gesture = std::make_unique<Gesture>();
    gesture->startPosition = e.getPosition();
    gesture->startBeat = getView().xToBeat (e.position.x);
    gesture->startRow = getRowAt (e.y);
    gesture->startScrollY = scrollY;
    gesture->selectionAtPress = SelectionAtPress::take (context);
    beginDragAutoRepeat (autoRepeatInterval); // so the lanes go on scrolling while the mouse rests past an edge

    const auto* hit = getClipAt (e.getPosition());
    const auto clip = hit != nullptr ? hit->id : ClipID();
    auto currentTool = getTool();

    if (e.mods.isPopupMenu())
    {
        // In FL Studio's keymap, right-click deletes, as in FL Studio: this clip and those the mouse moves on to.
        // Shift+right-click opens the menu, as in the piano roll.
        if (getCommands().getKeymap().rightClickDeletes && ! e.mods.isShiftDown())
        {
            gesture->beginStep (context, words::steps::deleteClips);
            gesture->begin (std::make_unique<Gesture::MuteOrDeleteClips> (*this, true));
            gesture->move (e);
        }
        else
        {
            smartToolDown (e); // the menus
        }

        return;
    }

    // With FL Studio's keymap, the Smart Tool places the last clip used where empty space is clicked, as FL's Draw
    // tool does. Ctrl+drag selects the clips in a rectangle there, as FL's does and as with the other keymaps.
    const auto placesForSmartTool = currentTool == Tool::smart && ! clip.isValid() && getCommands().getKeymap().clickPlacesClips
                                    && ! e.mods.isCommandDown() && ! findCrossfadeAt (e.getPosition()).has_value();

    if (placesForSmartTool)
        currentTool = Tool::draw;

    switch (currentTool)
    {
        case Tool::draw:
        case Tool::paint:
        {
            // Draw drags clips as the Smart Tool does; Paint selects them.
            if (clip.isValid())
            {
                if (currentTool == Tool::draw)
                {
                    smartToolDown (e);
                }
                else
                {
                    clipClicked (clip, e.mods);
                    gesture = nullptr;
                }

                return;
            }

            range.clear();
            readRange(); // shown at once
            gesture->beginStep (context, currentTool == Tool::draw ? words::steps::placeClip : words::steps::paintClips);
            const auto placed = placeClip (gesture->startRow, gesture->startBeat, getGrid().snap && ! e.mods.isAltDown());
            const auto placedClip = getClip (context, placed);

            if (! placedClip.has_value())
            {
                gesture->endStep(); // nothing was placed, so a drag that follows begins a step of its own

                // Nothing to place (a track without an instrument, before any clip was used): the Smart Tool's click.
                if (placesForSmartTool)
                {
                    smartToolDown (e);
                    return;
                }

                gesture = nullptr;
                return;
            }

            selection.selectOnly (placed);

            // With Draw, a drag that follows moves the new clip; with Paint, it places more.
            if (currentTool == Tool::draw)
                gesture->begin (std::make_unique<Gesture::MoveClips> (*this, placed, placedClip->range.getStart()));
            else
                gesture->begin (std::make_unique<Gesture::PaintClips> (*this, placedClip->range.getEnd()));

            return;
        }

        case Tool::slice:
            if (clip.isValid())
            {
                gesture->beginStep (context, words::steps::splitClip);
                splitClips (context, { clip }, snap (gesture->startBeat, e.mods));
            }

            gesture = nullptr;
            return;

        case Tool::slip:
            if (! clip.isValid())
            {
                gesture = nullptr;
                return;
            }

            clipClicked (clip, {});
            gesture->beginStep (context, words::steps::slipClip);
            gesture->begin (std::make_unique<Gesture::SlipClip> (*this, clip));
            return;

        case Tool::mute:
        case Tool::erase:
            gesture->beginStep (context, currentTool == Tool::mute ? words::steps::muteClips : words::steps::deleteClips);
            gesture->begin (std::make_unique<Gesture::MuteOrDeleteClips> (*this, currentTool == Tool::erase));
            gesture->move (e);
            return;

        case Tool::select:
            // A click selects (when the mouse goes up); a drag draws a rectangle.
            gesture->clip = clip;
            gesture->clickOnMouseUp = true;
            return;

        case Tool::zoom:
            return; // a click or a drag, decided later

        case Tool::smart:
        default:
            smartToolDown (e);
            return;
    }
}

void Playlist::smartToolDown (const juce::MouseEvent& e)
{
    // Where two audio clips meet: a drag draws a crossfade.
    if (! e.mods.isPopupMenu())
    {
        if (auto spot = findCrossfadeAt (e.getPosition()))
        {
            gesture->crossfade = spot;
            return;
        }
    }

    // On a clip: where it is clicked decides what a drag does.
    if (const auto* hit = getClipAt (e.getPosition()))
    {
        const auto clip = hit->id;
        gesture->clip = clip;
        gesture->zone = getClipZone (getClipBounds (*hit).toFloat(), e.position, hit->kind == ClipType::audio);

        if (e.mods.isPopupMenu())
        {
            if (! selection.isSelected (clip))
                clipClicked (clip, {});

            gesture = nullptr;
            showClipMenu();
            return;
        }

        // A plain click on a clip that isn't selected selects it at once, so a drag moves it. Other clicks
        // wait to see whether they become drags: a selected clip's drag moves the whole selection, and a
        // Ctrl-drag copies rather than selecting.
        if (! selection.isSelected (clip) && ! (e.mods.isCommandDown() || e.mods.isShiftDown()))
            clipClicked (clip, {});
        else
            gesture->clickOnMouseUp = true;

        return;
    }

    // On empty space: the track is selected, and a drag selects a time range.
    range.clear();
    readRange(); // shown at once

    // With Ctrl, a drag selects the clips in a rectangle, as in the piano roll and FL Studio; a click adds the track to the
    // selection or takes it out, as the mouse goes up without one.
    if (e.mods.isCommandDown() && ! e.mods.isPopupMenu())
    {
        gesture->selectsClips = true;
        return;
    }

    if (gesture->startRow < 0)
    {
        selection.clear();

        // Under the last track, what can be added there.
        if (e.mods.isPopupMenu())
        {
            gesture = nullptr;
            showAddTrackMenu();
        }

        return;
    }

    const auto track = rows[(size_t) gesture->startRow].track.id;

    if (e.mods.isPopupMenu())
    {
        if (! selection.isSelected (track))
            trackClicked (track, {});

        gesture = nullptr;
        showTrackMenu (track);
        return;
    }

    trackClicked (track, e.mods);
}

void Playlist::lanesMouseDrag (const juce::MouseEvent& e)
{
    const SongSelection::ByPointer byPointer (selection); // what it selects is on what the user sees

    if (gesture == nullptr || ! context.hasProject() || ! gesture->startIfFarEnough (e))
        return;

    // Past an edge, the lanes scroll along, and the drag goes on from what is under the pointer then. Rows are
    // found where the pointer is, or at the edge it is past. (The view scrolled lays the clips out where the song had them,
    // before the drag moves them: the next frame shows them where the drag put them, as the song's changes are told before it
    // is painted, TimelineEditor::showFrame().) While the display's frames come, a frame scrolls, and moves the drag again.
    const auto moveDrag = [this] (const juce::MouseEvent* again)
    {
        const SongSelection::ByPointer byPointerAgain (selection);

        if (again != nullptr && gesture != nullptr)
        {
            gesture->move (*again);
            setDragReadout (gesture->describe());
        }

        return gesture != nullptr && gesture->getAutoScrollDirections().has_value();
    };

    if (const auto directions = gesture->getAutoScrollDirections())
        autoScroll (e, getTimelineArea().withZeroOrigin().withTrimmedTop (pinnedHeight), *directions, moveDrag);

    moveDrag (&e);
}

std::optional<BeatPosition> Playlist::findClipEdge (BeatPosition place, BeatPosition onGrid, const std::vector<ClipID>& moving,
                                                    juce::ModifierKeys mods) const
{
    if (! snaps (mods))
        return {};

    // In pixels from where the pointer takes the edge; one within a pixel of where the grid does is the grid's.
    const auto& timeline = getView();
    const auto x = timeline.beatToX (place), gridX = timeline.beatToX (onGrid);
    auto nearest = std::min ((double) SnapTint::reach, std::abs (gridX - x));
    std::optional<BeatPosition> found;

    for (const auto& clip : shownClips)
        for (auto edge : { clip.range.getStart(), clip.range.getEnd() })
        {
            auto at = timeline.beatToX (edge);

            // In view, and near.
            if (at < 0.0 || at > (double) lanes->getWidth() || std::abs (at - x) > nearest + 1.0)
                continue;

            // One within a pixel of one of the grid's lines is there, as nobody could tell them apart: a loop three milliseconds
            // too long doesn't take what comes after it off the grid.
            if (const auto line = snap (edge, mods); std::abs (timeline.beatToX (line) - at) < 1.0)
            {
                edge = line;
                at = timeline.beatToX (line);
            }

            if (std::abs (at - x) >= nearest || std::abs (at - gridX) < 1.0)
                continue;

            // Of a clip whose row is in view: only those have components.
            if (clipComponents.find (clip.id) == nullptr || std::find (moving.begin(), moving.end(), clip.id) != moving.end())
                continue;

            nearest = std::abs (at - x);
            found = edge;
        }

    return found;
}

void Playlist::showCaughtEdge (std::optional<BeatPosition> edge)
{
    if (caughtEdge != edge)
    {
        caughtEdge = edge;
        lanes->repaint();
    }
}

bool Playlist::cancelDrag()
{
    // Escape: what the press and its drag did goes, leaving nothing to undo or redo, what was selected and the view as they
    // were when the mouse went down; the mouse does nothing more until it goes up. In a lane, or the tempo lane, theirs.
    if (tempoLane.cancelDrag() || sectionsStrip.cancelDrag() || chordLane.cancelDrag() || listenerNotesLane.cancelPress()) // theirs too
        return true;

    for (auto [key, lane] : shownLanes)
        if (lane.view->cancelDrag())
            return true;

    if (gesture == nullptr)
        return false;

    gesture->cancel (context); // a pan, the view as it was too
    gesture = nullptr;
    setDragReadout ({});
    rubberBand = {};
    caughtEdge.reset();
    lanes->repaint();
    return true;
}

bool Playlist::keyPressed (const juce::KeyPress& key)
{
    if (! TimelineEditor::keyPressed (key))
        return false;

    // Escape put the selected time range and the loop back as they were at the press: the range's own message, which comes
    // later, loops nothing (loopSelectedRange()).
    loopedSelection = range.isEmpty() ? std::nullopt : std::optional (range.getRange());
    return true;
}

void Playlist::lanesMouseUp (const juce::MouseEvent& e)
{
    const SongSelection::ByPointer byPointer (selection); // what it selects is on what the user sees

    if (gesture == nullptr)
        return;

    if (gesture->isPending())
    {
        // A click, not a drag.
        if (getTool() == Tool::zoom)
        {
            rememberZoom(); // for Zoom Back
            zoomAround (e.position.x, e.mods.isAltDown() ? 0.5 : 2.0);
        }
        else if (gesture->clip.isValid() && gesture->clickOnMouseUp)
        {
            clipClicked (gesture->clip, e.mods);
        }
        else if (gesture->selectsClips)
        {
            if (juce::isPositiveAndBelow (gesture->startRow, (int) rows.size()))
                trackClicked (rows[(size_t) gesture->startRow].track.id, e.mods);
        }
        else if (getTool() == Tool::select && ! e.mods.isCommandDown())
        {
            range.clear();
            readRange(); // shown at once
            selection.clear();
        }

        // A plain click on a clip, which became no drag: what shows the clip in detail may show it (onClipPicked).
        if (onClipPicked != nullptr && gesture->clip.isValid() && getTool() != Tool::zoom
            && ! (e.mods.isCommandDown() || e.mods.isShiftDown()) && selection.isSelected (gesture->clip))
            onClipPicked();
    }
    else
    {
        gesture->finish (e);
    }

    gesture = nullptr;
    setDragReadout ({});
    showCaughtEdge (std::nullopt);

    // The rows the drag held as they were (getShownRows()).
    if (std::any_of (rows.begin(), rows.end(),
                     [this] (const Row& row) { return ! row.track.takesInOnly && takesInOnly (context, row.track.id); }))
        trackHeightChanged();

    if (! rubberBand.isEmpty())
    {
        rubberBand = {};
        lanes->repaint();
    }

    lanesMouseMove (e);
}

void Playlist::lanesDoubleClick (const juce::MouseEvent& e)
{
    const SongSelection::ByPointer byPointer (selection); // what it selects is on what the user sees
    const auto row = getRowAt (e.y);

    // The left button's alone: the middle one only moves the view, and the right one shows menus or deletes.
    if (! context.hasProject() || getTool() != Tool::smart || e.mods.isMiddleButtonDown() || e.mods.isPopupMenu())
        return;

    // Under the last track: a new one at the end, as in Logic, Cubase and REAPER.
    if (row < 0)
    {
        if (e.y >= pinnedHeight + contentHeight - scrollY)
            addTrackAtEnd (false);

        return;
    }

    // On a clip: open it in its editor, the piano roll or the audio clip editor.
    if (const auto* hit = getClipAt (e.getPosition()))
    {
        if (onOpenClip != nullptr)
            onOpenClip (hit->id);

        return;
    }

    // On a track with an instrument: an empty MIDI clip, a bar long, from the grid line before the click.
    const auto track = getTrackRow (context, rows[(size_t) row].track.id);

    if (! track.has_value() || track->kind != TrackType::track || ! track->hasInstrument)
        return;

    addMidiClipAt (context, track->id, snapDown (getView().xToBeat (e.position.x), e.mods));
}
} // namespace phazite::ui
