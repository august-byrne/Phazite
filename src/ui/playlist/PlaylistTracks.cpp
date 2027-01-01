// SPDX-License-Identifier: AGPL-3.0-or-later
// The playlist's track headers: clicking, dragging (into the browser too) and their menus; adding tracks at the end; and the
// playlist's commands.
#include "PlaylistParts.h"
#include "TrackHeights.h"
#include "model/arrangement/AudioClipModel.h"
#include "model/generator/SoundTarget.h"
#include "ui/devices/SidechainMenus.h"
#include "ui/input/CommandUI.h"
#include "ui/input/LibraryDrag.h"
#include "ui/theme/LookAndFeel.h"

#include <PhaziteText/model-commands.h>
#include <PhaziteText/ui-playlist.h>

namespace phazite::ui
{
namespace words = ::phazite::text::ui::playlist;
namespace categories = ::phazite::text::model::commands::categories;

void Playlist::addTrackAtEnd (bool folder)
{
    if (! context.hasProject())
        return;

    const auto added = phazite::addTrackAtEnd (context, folder);
    rebuild(); // its row is there now
    scrollToShow (getRowOf (added));
}

void Playlist::showAddTrackMenu()
{
    const juce::Component::SafePointer<Playlist> safeThis (this);
    juce::PopupMenu menu;
    menu.addSectionHeader (words::playlistTracks::addMenu::header);

    menu.addItem (words::playlistTracks::addMenu::track,
                  [safeThis]
                  {
                      if (safeThis != nullptr)
                          safeThis->addTrackAtEnd (false);
                  });

    menu.addItem (words::playlistTracks::addMenu::folder,
                  [safeThis]
                  {
                      if (safeThis != nullptr)
                          safeThis->addTrackAtEnd (true);
                  });

    menu.showMenuAsync (juce::PopupMenu::Options());
}

void Playlist::showRulerMenu (BeatPosition where)
{
    // As a right-click on the section there would.
    if (context.hasProject())
        sectionsStrip.showMenuAt (where);
}

void Playlist::timeDrawnOnRuler (BeatRange drawn)
{
    const auto tracks = getCommands().getKeymap().selectionLoops ? getAllPlaylistTracks (context) : std::vector<TrackID>();

    if (tracks.empty())
    {
        TimelineEditor::timeDrawnOnRuler (drawn);
        return;
    }

    // FL Studio's: that time on every track, nothing else selected, and looped (loopSelectedRange(), at once).
    const SongSelection::ByPointer byPointer (selection);
    selection.clear();
    range.set (drawn, tracks);
    readRange();
    lanes->repaint();
    loopSelectedRange();
}

void Playlist::setColourOfSelectedTracks (TrackColourKey colour)
{
    setTrackColours (context, selection.getTracks(), colour);
}

//==============================================================================
void Playlist::trackClicked (TrackID track, const juce::ModifierKeys& mods)
{
    const SongSelection::ByPointer byPointer (selection); // a header or a row clicked, on what the user sees

    // The arrow keys then step through the tracks, rather than move a slider that had the focus.
    lanes->grabKeyboardFocus();

    // Shift selects the tracks from the last one clicked to this one.
    if (const auto anchorRow = getRowOf (selectionAnchor); mods.isShiftDown() && anchorRow >= 0)
    {
        const auto row = getRowOf (track);
        selection.clear();

        for (auto i = std::min (anchorRow, row); i <= std::max (anchorRow, row); ++i)
            if (juce::isPositiveAndBelow (i, (int) rows.size()))
                selection.add (rows[(size_t) i].track.id);

        return;
    }

    if (! mods.isCommandDown())
        selection.selectOnly (track);
    else if (selection.isSelected (track))
        selection.remove (track);
    else
        selection.add (track);

    selectionAnchor = track;
}

void Playlist::headerPicked (TrackID)
{
    if (onTrackPicked != nullptr)
        onTrackPicked();
}

void Playlist::headerLetKeysGo()
{
    lanes->grabKeyboardFocus(); // as a click on the header gives them
}

juce::Point<int> Playlist::getPlaceOnRow (TrackID track, const juce::MouseEvent& e) const
{
    return e.getEventRelativeTo (lanes.get()).getPosition().translated (0, -getRowTop (rows[(size_t) rowOf.at (track)]));
}

void Playlist::headerDoubleClicked (TrackID track, const juce::MouseEvent& e)
{
    if (! rowOf.contains (track))
        return;

    // Small, as another was selected: the click selected it, and it grows. A folder shows or hides its tracks all the same.
    if (isShrunk (track) && rows[(size_t) rowOf.at (track)].track.kind != TrackType::folder)
        return;

    lastFolded = { track, getPlaceOnRow (track, e) };
    toggleShownThin (context, track);
}

bool Playlist::isWhereLastFolded (const juce::MouseEvent& e) const
{
    return lastFolded.has_value() && rowOf.contains (lastFolded->track)
           && getPlaceOnRow (lastFolded->track, e).getDistanceFrom (lastFolded->pointer) < Space::xs;
}

bool Playlist::putBackLastFolded (const juce::MouseEvent& e)
{
    if (! isWhereLastFolded (e))
        return false;

    // The double-click's own presses picked what is under the pointer now, a track this may hide: the row is what it is for.
    const auto track = lastFolded->track;

    if (rows[(size_t) rowOf.at (track)].track.kind != TrackType::master)
    {
        trackClicked (track, {});
        headerPicked (track);
    }

    headerDoubleClicked (track, e);
    return true;
}

void Playlist::pointerMovedOnHeaders (const juce::MouseEvent& e)
{
    if (! isWhereLastFolded (e))
        lastFolded.reset();
}

void Playlist::showTrackMenu (TrackID track)
{
    auto& bridge = getCommands();
    juce::PopupMenu menu;

    // The master's row is there for its lanes, which a double-click on it collapses: it has no menu.
    const auto row = getRowOf (track);

    if (row >= 0 && rows[(size_t) row].track.kind == TrackType::master)
        return;

    addCommandItems (menu, bridge, { "edit.rename", "track.color" });
    menu.addSeparator();
    addCommandItems (menu, bridge, { "track.mute", "track.solo", "track.arm", "track.pin" });
    menu.addSeparator();
    addCommandItems (menu, bridge, { "track.moveUp", "track.moveDown" });
    menu.addSeparator();
    addCommandItems (menu, bridge, { "track.groupIntoFolder", "track.ungroup", "track.mixAsBus", "track.collapse" });
    menu.addSeparator();
    addCommandItems (menu, bridge, { "automation.showLanes" });
    juce::PopupMenu modes;
    addCommandItems (modes, bridge, { "automation.read", "automation.touch", "automation.latch", "automation.write" });
    menu.addSubMenu (words::playlistTracks::trackMenu::automationMode, modes);
    menu.addSeparator();
    addCommandItems (menu, bridge, { "edit.paste", "edit.duplicate", "edit.delete" });
    menu.addSeparator();
    addCommandItems (menu, bridge, { "track.freeze", "track.bounceInPlace" });

    // A track's sound ducking under another's, as one step: a compressor listening to that track (SidechainMenus.h).
    if (row >= 0 && rows[(size_t) row].track.kind == TrackType::track)
    {
        const auto duck = makeDuckUnderMenu (*this, context, track);
        menu.addSubMenu (words::playlistTracks::trackMenu::duckUnder, duck, duck.getNumItems() > 0);
    }

    // New sounds for a drum sampler, tried on its pads, as the track the menu is of is selected.
    if (hasDrumSampler (context, track))
        addCommandItems (menu, bridge, { "sound.generator" });

    menu.addSeparator();
    addCommandItems (menu, bridge, { "track.savePreset" });
    menu.addSeparator();
    addCommandItems (menu, bridge, { "track.add", "track.addFolder" });
    menu.showMenuAsync (juce::PopupMenu::Options());
}

void Playlist::showColourMenu (TrackID track, juce::Component& target)
{
    const auto row = getRowOf (track);
    ui::showColourMenu (target, row >= 0 ? std::optional (rows[(size_t) row].track.colour) : std::nullopt,
                        [safeThis = juce::Component::SafePointer<Playlist> (this)] (TrackColourKey colour)
                        {
                            if (safeThis != nullptr)
                                safeThis->setColourOfSelectedTracks (colour);
                        });
}

void Playlist::trackDragged (TrackHeader&, const juce::MouseEvent& e)
{
    // Past the top or bottom, the tracks scroll along, and where they would go is found under the pointer then (while the
    // display's frames come, a frame scrolls, and finds it again).
    const auto inLanes = e.getEventRelativeTo (lanes.get());
    const auto showDrop = [this] (const juce::MouseEvent& at)
    {
        fadeMovingHeaders (true);
        trackDrop = findTrackDrop (at.getPosition().y);
        repaint();
    };

    beginDragAutoRepeat (autoRepeatInterval);
    // The header's move runs until the mouse goes up, or it carries the tracks out (trackDraggedOut(), which lets go).
    autoScroll (inLanes, getTimelineArea().withZeroOrigin().withTrimmedTop (pinnedHeight), ScrollDirections::upAndDown,
                [showDrop] (const juce::MouseEvent* again)
                {
                    if (again != nullptr)
                        showDrop (*again);

                    return true;
                });
    showDrop (inLanes);
}

bool Playlist::trackDraggedOut (TrackHeader& header, const juce::MouseEvent& e)
{
    // Past the playlist's left edge, toward the browser: no longer moving among the tracks, but carried there, which saves
    // it as a preset (ui/browser/Browser.h).
    if (e.getEventRelativeTo (this).position.x >= 0.0f || isDragAndDropActive())
        return false;

    trackDrop.reset();
    fadeMovingHeaders (false);
    letGoOfHeldDrag(); // the rows scroll no more for it
    repaint();
    startDragging (makeTrackDrag (header.getTrack()), &header, juce::ScaledImage (header.createComponentSnapshot (header.getLocalBounds())),
                   true);
    return true;
}

void Playlist::trackDragEnded (TrackHeader&, const juce::MouseEvent&)
{
    const auto place = trackDrop;
    trackDrop.reset();
    fadeMovingHeaders (false);
    repaint();

    if (context.hasProject() && place.has_value() && juce::isPositiveAndBelow (place->row, (int) rows.size()))
        moveTracksTo (context, selection.getTracks(), rows[(size_t) place->row].track.id, place->drop);
}

std::optional<Playlist::TrackDropPlace> Playlist::findTrackDrop (int y) const
{
    // Among the tracks and folders: the master's row comes after them.
    const auto isTrackRow = [] (const Row& row) { return row.track.kind == TrackType::track || row.track.kind == TrackType::folder; };
    auto last = -1;

    for (int i = 0; i < (int) rows.size(); ++i)
        if (isTrackRow (rows[(size_t) i]))
            last = i;

    if (last < 0)
        return {};

    const auto index = getRowAt (y);
    TrackDropPlace place;

    if (index < 0 || index > last)
    {
        // Under them: at the end, after the last top-level one.
        for (auto i = last; i >= 0 && place.row < 0; --i)
            if (rows[(size_t) i].track.depth == 0)
                place = { i, TrackDrop::after };
    }
    else if (const auto& row = rows[(size_t) index]; row.track.kind == TrackType::folder)
    {
        // Its lanes count as its bottom quarter.
        const auto offset = y - getRowTop (row);
        const auto firstInside = index < last && rows[(size_t) index + 1].track.depth > row.track.depth;

        if (offset < row.height / 4)
            place = { index, TrackDrop::before };
        else if (offset < row.height - row.height / 4)
            place = { index, TrackDrop::into };
        else
            place = firstInside ? TrackDropPlace { index + 1, TrackDrop::before } : TrackDropPlace { index, TrackDrop::after };
    }
    else
    {
        place = { index, y - getRowTop (row) < row.height / 2 ? TrackDrop::before : TrackDrop::after };
    }

    if (place.row < 0 || ! canMoveTracksTo (context, selection.getTracks(), rows[(size_t) place.row].track.id, place.drop))
        return {};

    return place;
}

void Playlist::fadeMovingHeaders (bool fade)
{
    if (std::exchange (headersFaded, fade) == fade)
        return;

    // The selected tracks, and those inside the selected folders, which move with them; the headers that come into view meanwhile
    // are faded as they are made (showOnHeader()).
    const auto selected = selection.getTracks();

    for (auto [id, header] : headers)
    {
        const auto moves = fade
                           && std::any_of (selected.begin(), selected.end(),
                                           [this, id = id] (TrackID track) { return track == id || isInside (context, id, track); });
        header.setAlpha (moves ? TrackDropTint::moving : 1.0f);
    }
}

void Playlist::paintTrackDrop (juce::Graphics& g) const
{
    if (! trackDrop.has_value() || ! juce::isPositiveAndBelow (trackDrop->row, (int) rows.size()))
        return;

    const auto& p = getPalette (*this);
    const auto& row = rows[(size_t) trackDrop->row];
    const auto lanesArea = getTimelineArea();
    const auto left = (float) headerColumn.getX();
    const auto right = (float) lanesArea.getRight();
    const auto top = (float) (lanesArea.getY() + getRowTop (row));
    g.reduceClipRegion (headerColumn.getBounds().getUnion (lanesArea));

    // Into a folder: its row outlined, over a wash.
    if (trackDrop->drop == TrackDrop::into)
    {
        const juce::Rectangle<float> area (left, top, right - left, (float) row.height);
        g.setColour (p.accent.withAlpha (TrackDropTint::wash));
        g.fillRect (area);
        g.setColour (p.accent);
        g.drawRect (area, TrackDropTint::outline);
        return;
    }

    // Before or after a track: a line from the depth in folders the tracks go to. After a folder, past its tracks.
    auto bottom = (size_t) trackDrop->row;

    if (trackDrop->drop == TrackDrop::after)
        while (bottom + 1 < rows.size() && rows[bottom + 1].track.depth > row.track.depth)
            ++bottom;

    const auto y =
        trackDrop->drop == TrackDrop::before ? top : (float) (lanesArea.getY() + getRowTop (rows[bottom]) + rows[bottom].getTotalHeight());
    const auto x = left + (float) (row.track.depth * TrackStrip::indent);
    const auto dot = TrackDropTint::dot;
    g.setColour (p.accent);
    g.fillRect (juce::Rectangle<float> (x, y - TrackDropTint::line / 2.0f, right - x, TrackDropTint::line));
    g.fillEllipse (juce::Rectangle<float> (dot, dot).withCentre ({ x + dot / 2.0f, y }));
}

void Playlist::updateCollapseAllButton()
{
    const auto expanded = isAnyRowExpanded (context);
    collapseAllButton.setIcon (expanded ? Icon::collapseAll : Icon::expandAll);
    namespace collapseWords = words::playlistTracks::collapseAll;
    collapseAllButton.setTitle (expanded ? collapseWords::collapse : collapseWords::expand);
    collapseAllButton.setTooltip (
        withShortcut (getCommands(), expanded ? collapseWords::collapseTip : collapseWords::expandTip, "track.collapseAll"));
}

//==============================================================================
void Playlist::addCommands (CommandRegistry& registry)
{
    const auto hasProject = [this] { return context.hasProject(); };
    const auto hasSelectedTracks = [this] { return ! selection.getTracks().empty(); };
    const auto hasSelectedSections = [this] { return ! selection.getSections().empty(); };

    // The selected audio clips' hits to the playlist's grid, as the audio clip editor's Quantize does to its clip's.
    registry.add ({ .id = "clip.quantizeAudio",
                    .name = words::commands::clip::quantizeAudio::name,
                    .category = categories::clip,
                    .description = words::commands::clip::quantizeAudio::description,
                    .synonyms = phazite::splitSynonyms (words::commands::clip::quantizeAudio::synonyms),
                    .perform = [this] { quantizeAudio (context, selection.getClips(), getTimelineGrid().getLines()); },
                    .isEnabled = [this] { return canQuantizeAudio (context, selection.getClips()); },
                    .changesLater = true });

    // An automation point's exact value, typed in a field over it (typeAutomationValue()).
    registry.add ({ .id = "automation.typeValue",
                    .name = words::commands::automation::typeValue::name,
                    .category = categories::automation,
                    .description = words::commands::automation::typeValue::description,
                    .synonyms = phazite::splitSynonyms (words::commands::automation::typeValue::synonyms),
                    .perform = [this] { typeAutomationValue(); },
                    .isEnabled = [this] { return canTypeAutomationValue(); } });

    registry.add ({ .id = "edit.rename",
                    .name = words::commands::edit::rename::name,
                    .category = categories::edit,
                    .description = words::commands::edit::rename::description,
                    .synonyms = phazite::splitSynonyms (words::commands::edit::rename::synonyms),
                    .perform =
                        [this]
                    {
                        if (const auto sections = selection.getSections(); ! sections.empty())
                        {
                            sectionsStrip.startRenaming (sections.front());
                            return;
                        }

                        rebuild(); // a track added a moment ago has its header now

                        if (const auto tracks = selection.getTracks(); ! tracks.empty())
                        {
                            scrollToShow (getRowOf (tracks.front()));

                            if (auto* header = getHeaderFor (tracks.front()))
                                header->startRenaming();
                        }
                    },
                    .isEnabled = [hasSelectedTracks, hasSelectedSections] { return hasSelectedSections() || hasSelectedTracks(); },
                    .currentName =
                        [hasSelectedTracks, hasSelectedSections]
                    {
                        if (hasSelectedSections())
                            return juce::String (words::playlistTracks::renameNames::section);

                        return hasSelectedTracks() ? juce::String (words::playlistTracks::renameNames::track) : juce::String();
                    } });

    registry.add ({ .id = "track.color",
                    .name = words::commands::track::color::name,
                    .category = categories::track,
                    .description = words::commands::track::color::description,
                    .synonyms = phazite::splitSynonyms (words::commands::track::color::synonyms),
                    .perform =
                        [this]
                    {
                        rebuild();

                        if (const auto tracks = selection.getTracks(); ! tracks.empty())
                        {
                            scrollToShow (getRowOf (tracks.front()));

                            if (auto* header = getHeaderFor (tracks.front()))
                                showColourMenu (tracks.front(), *header);
                        }
                    },
                    .isEnabled = hasSelectedTracks });

    registry.add ({ .id = "track.shrinkOthers",
                    .name = words::commands::track::shrinkOthers::name,
                    .category = categories::track,
                    .description = words::commands::track::shrinkOthers::description,
                    .synonyms = phazite::splitSynonyms (words::commands::track::shrinkOthers::synonyms),
                    .perform = [this] { setShrinksOthers (! shrinksOthers); },
                    .isEnabled = hasProject,
                    .isTicked = [this] { return shrinksOthers; } });

    listenerNotesLane.addCommands (registry);
}

void Playlist::refreshShortcutTexts()
{
    TimelineEditor::refreshShortcutTexts();
    addTrackButton.setTooltip (withShortcut (getCommands(), words::playlistTracks::addTrackTip, "track.add"));
    shrinkOthersButton.setTooltip (withShortcut (getCommands(), words::playlistTracks::shrinkOthers::tip, "track.shrinkOthers"));
    updateCollapseAllButton();
    listenerNoteBand.refreshShortcutTexts();
}
} // namespace phazite::ui
