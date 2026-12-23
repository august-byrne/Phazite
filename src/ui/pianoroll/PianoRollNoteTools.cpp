// SPDX-License-Identifier: AGPL-3.0-or-later
// The piano roll's tools: what the mouse does in the note grid, from adding and painting notes to moving, resizing,
// deleting and muting them (each a drag of PianoRollDrags.h), with the selection rectangle and the grid's menu.
#include "PianoRollDrags.h"
#include "ui/input/CommandUI.h"

#include <algorithm>

#include <PhaziteText/ui-pianoroll.h>

namespace phazite::ui
{
namespace words = ::phazite::text::ui::pianoroll;

PianoRoll::NoteGrid::~NoteGrid() = default;

void PianoRoll::NoteGrid::mouseMove (const juce::MouseEvent& e)
{
    updateHint (e.position);
}

void PianoRoll::NoteGrid::mouseDown (const juce::MouseEvent& e)
{
    const juce::ScopeGuard readAfter { [this] { roll.readShownAfterOwnEdit(); } }; // what its edit changed of what shows, at once

    gesture = nullptr;
    rubberBand = {};

    if (! roll.hasProject() || ! roll.getTrack().isValid())
        return;

    gesture = std::make_unique<Gesture>();
    gesture->startBeat = roll.getView().xToBeat (e.position.x);
    gesture->startPosition = e.getPosition();
    gesture->startScrollY = roll.scrollY;
    gesture->selectionAtPress = SelectionAtPress::take (roll.context);
    auto selectionBefore = roll.getSelectedRefsHere();

    // Where the shown clips end, before the press adds anything: a note the Draw tool's click adds past a clip's end grows the
    // clip, which a drag that brings it back takes back too.
    ClipEnds clipEndsAtPress;

    {
        std::vector<ClipID> shownClips;

        for (const auto& clip : roll.getShownClips())
            shownClips.push_back (clip.id);

        clipEndsAtPress = getClipEnds (roll.context, shownClips);
    }

    beginDragAutoRepeat (TimelineEditor::autoRepeatInterval); // so the grid goes on scrolling while the mouse rests past an edge
    press (e);

    // A press that is a click until the mouse moves far enough: what a drag from it does.
    if (gesture != nullptr && gesture->isPending())
        gesture->propose (gesture->makeCandidate (*this, std::move (selectionBefore), std::move (clipEndsAtPress)));
}

void PianoRoll::NoteGrid::press (const juce::MouseEvent& e)
{
    // A middle drag moves the view, whatever the tool, as in FL Studio: it never edits.
    if (e.mods.isMiddleButtonDown())
    {
        gesture->begin (std::make_unique<Gesture::PanView> (*this));
        return;
    }

    // The Smart Tool also reaches a short note's edges just outside it (getNoteToEditAt()).
    const auto smart = roll.getTool() == Tool::smart;
    const auto hit = smart && ! e.mods.isPopupMenu() ? getNoteToEditAt (e.position) : getNoteAt (e.position);

    if (hit.has_value())
    {
        gesture->note = hit->getRef();
        gesture->zone = getZone (*hit, e.position);
        roll.setTargetClip (hit->clip);
    }

    // Right-click deletes, as in FL Studio: this note and those the mouse moves on to; a right-click on empty grid that
    // deletes nothing clears the selection, as in FL Studio. Shift+right-click opens the menu, for the note under the
    // pointer as the playlist's menu is for its clip.
    if (e.mods.isPopupMenu())
    {
        if (e.mods.isShiftDown())
        {
            if (hit.has_value() && ! roll.getSelectedNoteRefs().contains (hit->getRef()))
                roll.selectNotes ({ hit->getRef() }, false);

            gesture = nullptr;
            showMenu();
            return;
        }

        gesture->beginStep (roll.context, words::noteGrid::steps::deleteNotes);
        gesture->begin (std::make_unique<Gesture::EraseOrMuteNotes> (*this, true, ! hit.has_value()));
        gesture->move (e);
        return;
    }

    // New notes get the length and velocity of the note pressed last with a tool that places or edits notes, as in FL Studio;
    // its settings show them. (Deleting or muting a note doesn't choose it.)
    if (hit.has_value() && (smart || roll.getTool() == Tool::paint || roll.getTool() == Tool::select))
        roll.setNextNote (hit->length, hit->velocity);

    switch (roll.getTool())
    {
        case Tool::smart:
            if (hit.has_value())
            {
                // Ctrl+click and Shift+click add the note to the selection or take it out when the mouse goes up, as in the
                // playlist. A click on a selected note waits too: a drag moves all the selected notes.
                if (e.mods.isCommandDown() || e.mods.isShiftDown() || roll.getSelectedNoteRefs().contains (hit->getRef()))
                    gesture->clickOnMouseUp = true;
                else
                    roll.selectNotes ({ hit->getRef() }, false);

                roll.audition (hit->clip, hit->pitch, hit->velocity, hit->channel);
                return;
            }

            if (e.mods.isCommandDown())
            {
                gesture->begin (std::make_unique<Gesture::SelectNotes> (*this, roll.getSelectedNoteRefs())); // FL Studio's Ctrl+drag
                return;
            }

            addNoteAt (e);
            return;

        case Tool::paint:
            if (hit.has_value())
            {
                roll.selectNotes ({ hit->getRef() }, false);
                gesture = nullptr;
                return;
            }

            beginPaint (e);
            return;

        case Tool::slice:
            if (hit.has_value())
            {
                const auto at = roll.snap (gesture->startBeat, e.mods);

                if (at > hit->start + getMinimumNoteLength() && at < hit->getEnd() - getMinimumNoteLength())
                {
                    // The left part stays the note it was (replaceNotes() keeps its ID), and the right one is new.
                    auto first = *hit, second = *hit;
                    first.length = at - hit->start;
                    second.start = at;
                    second.length = hit->getEnd() - at;
                    gesture->beginStep (roll.context, words::noteGrid::steps::splitNote);
                    replaceNotes (roll.context, { hit->getRef() }, { first, second });
                }
            }

            gesture = nullptr;
            return;

        case Tool::mute:
        case Tool::erase:
        {
            const auto erase = roll.getTool() == Tool::erase;
            gesture->beginStep (roll.context, erase ? words::noteGrid::steps::deleteNotes : words::noteGrid::steps::muteNotes);
            gesture->begin (std::make_unique<Gesture::EraseOrMuteNotes> (*this, erase, false));
            gesture->move (e);
            return;
        }

        case Tool::select:
            gesture->clickOnMouseUp = hit.has_value();
            return;

        case Tool::zoom:
            return; // a click or a drag, decided later

        case Tool::draw: // never the piano roll's: its key picks the Smart Tool (usesSmartToolFor())
        case Tool::slip:
        default:
            gesture = nullptr;
            return;
    }
}

void PianoRoll::NoteGrid::addNoteAt (const juce::MouseEvent& e)
{
    auto pitch = roll.getPitchForRow (roll.getRowAt (e.y));

    if (! roll.hasProject() || pitch < 0)
    {
        gesture = nullptr;
        return;
    }

    if (const auto key = roll.getKey(); roll.snapToKey && key.has_value() && ! roll.drumMode)
        pitch = phazite::snapToKey (pitch, *key);

    // From the grid line at or before the click, in the clip it is in. On a track without clips, the note
    // starts one.
    const auto start = roll.snapDown (roll.getView().xToBeat (e.position.x), e.mods);
    auto clip = roll.getClipForNewNote (start);

    if (! clip.isValid() && ! roll.getShownClips().empty())
    {
        gesture = nullptr;
        return;
    }

    const auto length = roll.drumMode ? BeatDuration::fromBeats (roll.getGridStepInBeats()) : roll.lastLength;
    auto pitches = std::vector<int> { pitch };

    if (roll.chordStamp.has_value() && ! roll.drumMode)
        pitches = getChordPitches (pitch, *roll.chordStamp);

    gesture->beginStep (roll.context, pitches.size() > 1 ? words::noteGrid::steps::stampChord : words::noteGrid::steps::addNote);

    if (! clip.isValid())
        clip = roll.makeClipForNewNotes();

    if (! clip.isValid())
    {
        gesture = nullptr;
        return;
    }

    std::vector<NoteRef> added;

    for (const auto p : pitches)
        if (const auto note = addNote (roll.context, clip, p, start, length, roll.lastVelocity); note.isValid())
            added.push_back (note);

    if (added.empty())
    {
        gesture = nullptr;
        return;
    }

    roll.setTargetClip (clip);
    roll.selectNotes (added, false);
    roll.audition (clip, pitches, roll.lastVelocity);

    // A drag that follows moves the new notes, in the same undo step.
    gesture->note = added.front();
    gesture->zone = Zone::body;
}

void PianoRoll::NoteGrid::beginPaint (const juce::MouseEvent& e)
{
    auto pitch = roll.getPitchForRow (roll.getRowAt (e.y));

    if (pitch < 0)
    {
        gesture = nullptr;
        return;
    }

    // In the key, with Snap to Key, and as the chord stamp's chords, as a click places them.
    if (const auto key = roll.getKey(); roll.snapToKey && key.has_value() && ! roll.drumMode)
        pitch = phazite::snapToKey (pitch, *key);

    gesture->beginStep (roll.context, words::noteGrid::steps::paintNotes);
    gesture->begin (std::make_unique<Gesture::PaintNotes> (
        *this, roll.chordStamp.has_value() && ! roll.drumMode ? getChordPitches (pitch, *roll.chordStamp) : std::vector<int> { pitch },
        roll.snapDown (gesture->startBeat, e.mods)));
    gesture->move (e);
}

//==============================================================================
void PianoRoll::NoteGrid::mouseDrag (const juce::MouseEvent& e)
{
    const juce::ScopeGuard readAfter { [this] { roll.readShownAfterOwnEdit(); } }; // what its edit changed of what shows, at once

    if (gesture == nullptr || ! gesture->startIfFarEnough (e))
        return;

    // Past an edge of what shows of the grid (its window, a pixel narrower), it scrolls along, and the drag goes on from what is
    // under the pointer then (while the display's frames come, a frame scrolls, and moves the drag again).
    const auto moveDrag = [this] (const juce::MouseEvent& at)
    {
        if (gesture != nullptr)
        {
            gesture->move (at);
            roll.setDragReadout (gesture->describe());
        }
    };

    if (const auto directions = gesture->getAutoScrollDirections())
        roll.autoScroll (e, roll.getTimelineParts().getArea (*this).withZeroOrigin(), *directions,
                         [this, moveDrag] (const juce::MouseEvent* again)
                         {
                             if (again != nullptr)
                             {
                                 const juce::ScopeGuard readAgain { [this] { roll.readShownAfterOwnEdit(); } };
                                 moveDrag (*again);
                             }

                             return gesture != nullptr && gesture->getAutoScrollDirections().has_value();
                         });

    moveDrag (e);
}

void PianoRoll::NoteGrid::mouseUp (const juce::MouseEvent& e)
{
    const juce::ScopeGuard readAfter { [this] { roll.readShownAfterOwnEdit(); } }; // what its edit changed of what shows, at once

    roll.stopAudition();
    roll.setDragReadout ({});

    if (gesture == nullptr)
        return;

    if (gesture->isPending())
    {
        const auto note = gesture->note;
        const auto noteIsThere = note.isValid() && getNote (roll.context, note).has_value();

        if (roll.getTool() == Tool::zoom)
        {
            roll.rememberZoom(); // for Zoom Back
            roll.zoomAround (e.position.x, e.mods.isAltDown() ? 0.5 : 2.0);
        }
        else if (noteIsThere && gesture->clickOnMouseUp)
        {
            clickNote (note, e.mods);
        }
        else if (roll.getTool() == Tool::select && ! note.isValid() && ! e.mods.isCommandDown())
        {
            roll.selectNotes ({}, false);
        }
    }
    else
    {
        gesture->finish (e);
    }

    gesture = nullptr;
    roll.updateLaneButton(); // which waited for the drag's end

    if (! rubberBand.isEmpty())
    {
        rubberBand = {};
        repaint();
    }

    updateHint (e.position);
}

void PianoRoll::NoteGrid::clickNote (NoteRef note, juce::ModifierKeys mods)
{
    // A Ctrl+click or Shift+click toggles the note; a click on a selected note selects it alone.
    if (! (mods.isCommandDown() || mods.isShiftDown()))
    {
        roll.selectNotes ({ note }, false);
        return;
    }

    auto notes = roll.getSelectedRefsHere();
    const auto wasSelected = std::find (notes.begin(), notes.end(), note) != notes.end();
    notes.erase (std::remove (notes.begin(), notes.end(), note), notes.end());

    if (! wasSelected)
        notes.push_back (note);

    roll.selectNotes (notes, false);
}

void PianoRoll::NoteGrid::cancelGesture()
{
    // What the drag did so far stays, as one undo step.
    roll.stopAudition();
    roll.setDragReadout ({});
    gesture = nullptr;
    roll.updateLaneButton(); // which waited for the drag's end
    rubberBand = {};
    updateHint (getMouseXYRelative().toFloat());
    repaint();
}

void PianoRoll::NoteGrid::cancelDrag()
{
    // Escape: what the press and the drag did goes, leaving nothing to redo, and the selection and the view are as they were
    // when the mouse went down. The mouse does nothing more until it goes up.
    if (gesture == nullptr)
        return;

    roll.stopAudition();
    roll.setDragReadout ({});
    gesture->cancel (roll.context); // a pan, the view as it was too
    gesture = nullptr;
    roll.updateLaneButton(); // which waited for the drag's end
    rubberBand = {};
    updateHint (getMouseXYRelative().toFloat());
    repaint();
}

void PianoRoll::NoteGrid::mouseDoubleClick (const juce::MouseEvent& e)
{
    const juce::ScopeGuard readAfter { [this] { roll.readShownAfterOwnEdit(); } }; // what its edit changed of what shows, at once

    // A double right-click on a ghost note edits its clip, as in FL Studio.
    if (e.mods.isPopupMenu())
        if (const auto clip = getGhostClipAt (e.position); clip.isValid())
            roll.selection.selectOnly (clip);
}

void PianoRoll::NoteGrid::addMenuItems (juce::PopupMenu& menu)
{
    auto& registry = roll.getCommands();
    addCommandItems (menu, registry, { "edit.cut", "edit.copy", "edit.paste" });
    menu.addSeparator();
    addCommandItems (menu, registry, { "edit.duplicate", "edit.delete", "edit.mute" });
    menu.addSeparator();
    addCommandItems (menu, registry, { "note.slide", "note.portamento" });

    // The transforms, as the toolbar's Transform button offered them until 2026-11-13.
    menu.addSectionHeader (words::noteGrid::menu::showFirst);
    addCommandItems (menu, registry,
                     { "note.quantizeSettings", "note.legatoSettings", "note.chopSettings", "note.transposeSettings", "note.strumSettings",
                       "note.humanizeSettings", "note.arpeggiateSettings" });
    menu.addSectionHeader (words::noteGrid::menu::rightAway);
    addCommandItems (menu, registry, { "edit.quantize", "note.legato", "note.chop" });
    menu.addSeparator();
    addCommandItems (menu, registry, { "note.selectAll", "note.deselectAll" });
    menu.addSeparator();
    addCommandItems (menu, registry, { "pianoRoll.drumMode", "pianoRoll.ghostNotes", "pianoRoll.snapToKey" });
}

void PianoRoll::NoteGrid::showMenu()
{
    juce::PopupMenu menu;
    addMenuItems (menu);
    menu.showMenuAsync (juce::PopupMenu::Options());
}
} // namespace phazite::ui
