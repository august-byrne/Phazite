// SPDX-License-Identifier: AGPL-3.0-or-later
// What is dropped on the playlist: audio and MIDI files, presets and SFZ instruments from Explorer, and the browser's sounds,
// devices, presets and SFZ instruments; and how it scrolls while they are held at its edges.
#include "PlaylistParts.h"
#include "model/base/RealPath.h"
#include "model/devices/SamplerInstrumentModel.h"
#include "model/mixer/MixerModel.h"
#include "model/presets/PresetModel.h"
#include "ui/input/DropScroll.h"
#include "ui/input/LibraryDrag.h"
#include "ui/input/PresetPick.h"

#include <PhaziteText/ui-playlist.h>

namespace phazite::ui
{
namespace words = ::phazite::text::ui::playlist::playlistDrops;

BeatPosition Playlist::getFileDropBeat (int x) const
{
    const auto beat = BeatPosition::fromBeats (std::max (0.0, getView().xToBeat (x).inBeats()));
    const auto mods = juce::ModifierKeys::currentModifiers;
    const auto line = snapDown (beat, mods);
    return findClipEdge (beat, line, {}, mods).value_or (line);
}

void Playlist::importFiles (const juce::StringArray& paths, juce::Point<int> position)
{
    // Files dropped on the master's row, which holds no clips, go on new tracks, as below the tracks; presets go where a
    // preset dropped from the browser goes.
    const auto row = getRowAt (position.y);
    const auto onTrack = row >= 0 && rows[(size_t) row].track.kind != TrackType::master;
    const auto track = onTrack ? rows[(size_t) row].track.id : TrackID();
    juce::StringArray sounds;

    for (const auto& path : paths)
    {
        if (isPresetFile (juce::File (path)))
            placePreset (context, juce::File (path), track);
        else if (isInstrumentFile (juce::File (path)))
            addInstrumentTrack (context, juce::File (path), track);
        else
            sounds.add (path);
    }

    if (! sounds.isEmpty())
        addFiles (sounds, track, getFileDropBeat (position.x));
}

bool Playlist::placeFile (const juce::File& file)
{
    if (! context.hasProject())
        return false;

    const auto tracks = selection.getTracks();
    return addFiles ({ file.getFullPathName() }, tracks.empty() ? TrackID() : tracks.front(), getPlayStartBeat (context), true);
}

bool Playlist::addFiles (const juce::StringArray& paths, TrackID target, BeatPosition start, bool fromBrowser)
{
    if (! context.hasProject())
        return false;

    // Read in the background (known bug 123): the clips come once the files are copied into the project, selected if the
    // selection is still the one of the drop (something other than the user may have changed it meanwhile).
    return importFilesInBackground (context, paths, target, start,
                                    [safeThis = juce::Component::SafePointer<Playlist> (this), clips = selection.getClips(),
                                     tracks = selection.getTracks(), paths, fromBrowser] (const std::vector<ClipID>& added)
                                    {
                                        if (safeThis == nullptr || added.empty())
                                            return;

                                        if (safeThis->selection.getClips() == clips && safeThis->selection.getTracks() == tracks)
                                        {
                                            safeThis->range.clear();
                                            safeThis->readRange();
                                            safeThis->selection.clear();

                                            for (const auto clip : added)
                                                safeThis->selection.add (clip);
                                        }

                                        safeThis->lastClip = added.front(); // what Draw and Paint place next

                                        // What came from the browser goes into its recent items now that it is in the song.
                                        if (fromBrowser && safeThis->onBrowserSoundPlaced != nullptr)
                                            for (const auto& path : paths)
                                                safeThis->onBrowserSoundPlaced (juce::File (path));
                                    });
}

bool Playlist::isInterestedInFileDrag (const juce::StringArray& paths)
{
    return std::any_of (
        paths.begin(), paths.end(), [this] (const juce::String& path)
        { return canImport (context, juce::File (path)) || isPresetFile (juce::File (path)) || isInstrumentFile (juce::File (path)); });
}

void Playlist::showInstrumentDrop (juce::Point<int> position)
{
    // Where an SFZ instrument would go: on the track under the pointer, in place of its instrument, or on a new track below
    // it where that holds none, which the hint bar says with why (addInstrumentTrack(), by takesInstrumentDropped()'s rule);
    // on a frozen track, which then plays live again, as the hint bar says too; below the tracks, or on the master, a new
    // track at the end.
    fileDropRow = getRowAt (position.y);
    fileDropX = std::max (0, position.x);
    fileDropBeat.reset();
    fileDropOnNewTrack = false;
    deviceDropping = true;
    const auto onRow =
        juce::isPositiveAndBelow (fileDropRow, (int) rows.size()) && rows[(size_t) fileDropRow].track.kind != TrackType::master;

    if (onRow)
    {
        using Kind = InstrumentDropPlace::Kind;
        const auto& row = rows[(size_t) fileDropRow].track;
        setDragReadout (describeInstrumentDrop ({ .kind = row.kind == TrackType::folder ? Kind::folder : Kind::track,
                                                  .trackName = row.name,
                                                  .takes = takesInstrumentDropped (context, row.id),
                                                  .frozen = row.frozen }));
    }
    else
    {
        setDragReadout ({});
    }

    lanes->repaint();
}

void Playlist::showFileDrop (const juce::File& first, juce::Point<int> position)
{
    if (isInstrumentFile (first))
    {
        showInstrumentDrop (position);
        return;
    }

    // Where importFiles() would put the first file: on the track under the pointer if it suits it, or else on a new track
    // below, which the lanes show and the hint bar says, with why (an audio clip on a track with an instrument went there,
    // silenced by it, until 2026-11-14).
    fileDropRow = getRowAt (position.y);
    fileDropX = std::max (0, position.x);
    fileDropBeat = getFileDropBeat (fileDropX);

    const auto onRow =
        juce::isPositiveAndBelow (fileDropRow, (int) rows.size()) && rows[(size_t) fileDropRow].track.kind != TrackType::master;
    const auto track = onRow ? rows[(size_t) fileDropRow].track.id : TrackID();
    fileDropOnNewTrack = onRow && canImport (context, first) && ! importsOnto (context, first, track); // not a preset

    if (fileDropOnNewTrack)
    {
        const auto midi = first.hasFileExtension ("mid;midi");
        const auto row = rows[(size_t) fileDropRow].track;
        const auto why = row.kind == TrackType::folder ? words::whyNot::folder : midi ? words::whyNot::notes : words::whyNot::audio;
        setDragReadout (words::newTrack (row.name, why));
    }
    else
    {
        setDragReadout ({});
    }

    lanes->repaint();
}

void Playlist::showHeldDrop()
{
    if (heldDrop->item.has_value())
        showItemDrop (*heldDrop->item);
    else
        showFileDrop (heldDrop->file, lanes->getLocalPoint (this, heldDrop->at));
}

void Playlist::letGoOfDrop()
{
    heldDrop.reset();
    dropAlong.letGo();
    dropDown.letGo();
    fileDropBeat.reset();
    fileDropOnNewTrack = false;
    deviceDropping = false;
    setDragReadout ({});
    lanes->repaint();
}

void Playlist::scrollHeldDrop (double seconds)
{
    if (! heldDrop.has_value() || isCurrentlyBlockedByAnotherModalComponent())
        return;

    // An item whose drag ended as what was pressed went, a row of a list: JUCE doesn't tell of that.
    // JUCE workaround W98 (docs/juce-workarounds.md).
    if (heldDrop->item.has_value() && findCarrier (heldDrop->item->sourceComponent) == nullptr)
    {
        letGoOfDrop();
        return;
    }

    // Along the song over the lanes alone, and only what goes in at a beat: a device goes on a track. The tracks over their
    // headers too, and up from the time bar above them, where what is held from another window passes; not over the pinned
    // ones, which stay in view.
    const auto area = getTimelineArea();
    const auto scrolling = area.withTrimmedTop (pinnedHeight);
    const auto at = heldDrop->at;
    juce::Point<double> pixels;

    if (fileDropBeat.has_value() && at.x >= area.getX())
        pixels.x = dropAlong.take (at.x - area.getX(), area.getWidth(), seconds, getEditorView().getStep());
    else
        dropAlong.letGo();

    if (at.y < area.getY() || at.y >= scrolling.getY())
        pixels.y = dropDown.take (at.y - scrolling.getY(), scrolling.getHeight(), seconds);
    else
        dropDown.letGo();

    if (scrollAtEdge (pixels))
        showHeldDrop();
}

void Playlist::fileDragMove (const juce::StringArray& paths, int x, int y)
{
    // Behind a window that blocks this one a drop is refused, and JUCE tells nothing of it but the move just before.
    // JUCE workaround W98 (docs/juce-workarounds.md).
    if (isCurrentlyBlockedByAnotherModalComponent())
    {
        letGoOfDrop();
        return;
    }

    heldDrop = HeldDrop { .at = { x, y }, .file = juce::File (paths[0]) };
    showHeldDrop();
}

void Playlist::fileDragExit (const juce::StringArray&)
{
    letGoOfDrop();
}

void Playlist::filesDropped (const juce::StringArray& paths, int x, int y)
{
    fileDragExit (paths);
    juce::StringArray spelled; // as the file system spells them (RealPath.h)

    for (const auto& path : paths)
        spelled.add (getRealPath (juce::File (path)).getFullPathName());

    importFiles (spelled, lanes->getLocalPoint (this, juce::Point<int> (x, y)));
}

bool Playlist::isInterestedInDragSource (const SourceDetails& details)
{
    if (! context.hasProject())
        return false;

    if (const auto file = getDraggedFile (details.description))
        return canImport (context, *file) || isPresetFile (*file) || isInstrumentFile (*file);

    return getDraggedDevice (details.description).has_value();
}

void Playlist::itemDragMove (const SourceDetails& details)
{
    heldDrop = HeldDrop { .at = details.localPosition, .item = details };
    showHeldDrop();
}

void Playlist::showItemDrop (const SourceDetails& details)
{
    // Where it would go, as for files from Explorer: a file at a beat, a device, a preset or an SFZ instrument onto a track.
    const auto position = lanes->getLocalPoint (this, details.localPosition);

    if (getDraggedInstrument (details.description).has_value())
    {
        showInstrumentDrop (position);
        return;
    }

    deviceDropping = getDraggedDevice (details.description).has_value() || getDraggedPreset (details.description).has_value();

    if (const auto file = getDraggedFile (details.description); file.has_value() && ! deviceDropping)
    {
        showFileDrop (*file, position);
        return;
    }

    fileDropRow = getRowAt (position.y);
    fileDropX = std::max (0, position.x);
    fileDropBeat.reset();
    fileDropOnNewTrack = false;
    lanes->repaint();
}

void Playlist::itemDragExit (const SourceDetails&)
{
    letGoOfDrop();
}

void Playlist::itemDropped (const SourceDetails& details)
{
    itemDragExit (details);

    if (! context.hasProject())
        return;

    // A device dropped below the tracks goes on a new track (an instrument), or on the master (an effect); a preset too,
    // and a track's preset makes a new track after the one it is dropped on, or at the end.
    const auto position = lanes->getLocalPoint (this, details.localPosition);
    const auto row = getRowAt (position.y);
    const auto track = row >= 0 ? rows[(size_t) row].track.id : TrackID();
    auto placed = false;

    const auto onMaster = row >= 0 && rows[(size_t) row].track.kind == TrackType::master;

    if (const auto preset = getDraggedPreset (details.description))
        placed = dropPreset (context, details.description, *preset, onMaster ? TrackID() : track);
    else if (const auto instrument = getDraggedInstrument (details.description))
        placed = addInstrumentTrack (context, *instrument, onMaster ? TrackID() : track).isValid();
    else if (const auto file = getDraggedFile (details.description))
    {
        // Noted as placed once its clip is in the song (onBrowserSoundPlaced), not as it is dropped.
        addFiles ({ file->getFullPathName() }, onMaster ? TrackID() : track, getFileDropBeat (std::max (0, position.x)),
                  getDraggedKey (details.description).isNotEmpty());
    }
    else if (const auto device = getDraggedDevice (details.description))
        placed = addDeviceTo (context, track, *device);

    if (placed)
        markPlaced (details.description);
}
} // namespace phazite::ui
