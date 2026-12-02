// SPDX-License-Identifier: AGPL-3.0-or-later
// What is selected in the open project, by IDs, as the UI reads and changes it: tracks, clips, sections, notes,
// automation points and devices. It is a view of the project's one selection (ProjectContext), which the model's
// commands act on too (model/base/internal/Selection.h). IDs of items that are gone are ignored. Message thread only.
#pragma once

#include "model/automation/AutomationValues.h"
#include "model/base/IDs.h"

#include <juce_events/juce_events.h>

#include <cstdint>
#include <memory>
#include <vector>

namespace phazite
{
// Who changed the selection: the pointer, on what the user sees (a click, a rubber band, a drag), which a view needn't bring
// into view; or a key or a command, whose change a view brings into view.
enum class SelectionOrigin
{
    pointer,
    keyOrCommand
};

class SongSelection
{
public:
    ~SongSelection();

    std::vector<TrackID> getTracks() const;     // in the playlist's order
    std::vector<ClipID> getClips() const;       // top to bottom by track, then left to right
    std::vector<SectionID> getSections() const; // in the song's order

    bool isSelected (TrackID) const;
    bool isSelected (ClipID) const;
    bool isSelected (SectionID) const;

    // An item alone, or added to what is selected, or taken out of it.
    void selectOnly (TrackID);
    void selectOnly (ClipID);
    void selectOnly (SectionID);
    void add (TrackID);
    void add (ClipID);
    void add (SectionID);
    void remove (TrackID);
    void remove (ClipID);
    void remove (SectionID);
    void clear();

    // Devices, in the mixer (model/mixer/MixerModel.h), in the order they were selected, as the device commands act on them
    // (model/mixer/ContainerModel.h): selected on their own, so that selecting them deselects anything else, and selecting
    // anything else deselects them.
    std::vector<DeviceID> getDevices() const;
    bool isSelected (DeviceID) const;
    void selectOnly (DeviceID);
    void add (DeviceID);
    void remove (DeviceID);

    // Notes, of the clips an editor shows (the piano roll's: setNoteClips()). Selecting notes selects nothing else with
    // them, and selecting anything else deselects them; deleted notes, or notes of deleted clips, are no longer selected.
    void setNoteClips (const std::vector<ClipID>&); // other clips than before: their notes are deselected
    std::vector<ClipID> getNoteClips() const;       // those still in the song, where Paste puts notes
    std::vector<NoteRef> getNotes() const;
    bool isSelected (NoteRef) const;
    void selectNotes (const std::vector<NoteRef>&, bool addToSelection = false); // those of the note clips

    // Automation points of one parameter (its lane's: model/automation/AutomationValues.h), by their indices in time order.
    // Selecting points selects nothing else with them, and selecting anything else deselects them; points of a parameter
    // that is gone, or indices of points that aren't there, aren't selected.
    struct AutomationPoints
    {
        ParameterRef parameter {};
        std::vector<int> indices {};
    };

    AutomationPoints getSelectedAutomationPoints() const; // an invalid parameter while none are selected
    bool isSelected (const ParameterRef&, int index) const;
    void selectAutomationPoints (const ParameterRef&, const std::vector<int>& indices, bool addToSelection = false);

    // Tells a listener after each change, on the message thread; and how many changes it has told of (as each is made, before
    // its message), which what keeps something of it compares to tell whether it changed since, at once.
    std::uint64_t getChangeCount() const noexcept;
    void addChangeListener (juce::ChangeListener*);
    void removeChangeListener (juce::ChangeListener*);

    // The changes made while one lives are the pointer's: a view's mouse code says so where it changes the selection, or calls
    // what does. Every other change is a key's or a command's. They nest.
    class ByPointer
    {
    public:
        explicit ByPointer (SongSelection&);
        ~ByPointer();

    private:
        SongSelection& marked;

        JUCE_DECLARE_NON_COPYABLE (ByPointer)
    };

    // Who made the changes after the count was so many (getChangeCount(), as a listener read it as it was told last): a key or
    // a command if any of them was theirs, else the pointer (and the pointer for none).
    SelectionOrigin getOriginSince (std::uint64_t count) const noexcept;

    struct Impl; // the selection behind it (internal/SongSelection.h)
    explicit SongSelection (std::unique_ptr<Impl>);

private:
    std::unique_ptr<Impl> impl;

    JUCE_DECLARE_NON_COPYABLE (SongSelection)
};
} // namespace phazite
