// SPDX-License-Identifier: AGPL-3.0-or-later
// The piano roll's transforms (quantize, legato, chop, transpose, strum, humanize and arpeggiate, with a preview), its
// settings' menus, and its commands.
#include "PianoRollParts.h"
#include "model/arrangement/PlaylistModel.h"
#include "model/mixer/MixerModel.h"
#include "ui/devices/DeviceMenus.h"
#include "ui/input/CommandUI.h"
#include "ui/theme/LookAndFeel.h"

#include <utility>

namespace phazite::ui
{
std::vector<NoteData> PianoRoll::getPreview() const
{
    if (! transformOpen)
        return {};

    const auto notes = getSelectedNotesAsDrawn();

    switch (transform.kind)
    {
        case Transform::Kind::quantize:
        {
            auto settings = transform.quantize;
            settings.gridBeats = getGridStepInBeats(); // the grid as it is now
            settings.origin = getTimeOrigin();         // counted from bar 1, as the grid is
            return quantize (notes, settings);
        }

        case Transform::Kind::legato:
            return legato (notes, transform.legatoGapBeats);

        case Transform::Kind::chop:
            return chop (notes, getGridStepInBeats());

        case Transform::Kind::strum:
            return strum (notes, transform.strum);

        case Transform::Kind::humanize:
            return humanize (notes, transform.humanize);

        case Transform::Kind::arpeggiate:
        {
            auto settings = transform.arpeggio;
            settings.stepBeats = getGridStepInBeats(); // a step of the grid apart
            return arpeggiate (notes, settings);
        }

        case Transform::Kind::transpose:
        default:
            return phazite::transpose (notes, transform.transposeSteps, transform.transposeInKey ? shownSong.key : std::optional<Key>());
    }
}

juce::String PianoRoll::describeTransform() const
{
    switch (transform.kind)
    {
        case Transform::Kind::quantize:
            return "Quantize Notes";
        case Transform::Kind::legato:
            return "Legato";
        case Transform::Kind::chop:
            return "Chop Notes";
        case Transform::Kind::strum:
            return "Strum Notes";
        case Transform::Kind::humanize:
            return "Humanize Notes";
        case Transform::Kind::arpeggiate:
            return "Arpeggiate Notes";
        case Transform::Kind::transpose:
        default:
            return "Transpose Notes";
    }
}

void PianoRoll::openTransform (Transform::Kind kind)
{
    if (getSelectedNoteRefs().empty())
        return;

    // The settings as they are now come back if the bar closes without Apply, so that a cancelled try changes nothing that
    // Quantize or Legato use later.
    if (! transformOpen)
        transformBefore = transform;

    transform.kind = kind;
    transformOpen = true;
    transformBar->show (transform);
    transformBar->setVisible (true);
    resized();
    grid->repaint();
}

void PianoRoll::closeTransform (bool keepSettings)
{
    if (! transformOpen)
        return;

    if (! keepSettings)
        transform = transformBefore;

    transformOpen = false;
    transformBar->setVisible (false);
    resized();
    grid->repaint();
}

void PianoRoll::applyTransform()
{
    const auto notes = getSelectedNotesAsDrawn(); // those the preview shows

    if (! hasProject() || ! transformOpen || notes.empty())
        return;

    const auto added = replaceNotes (context, getRefs (notes), getPreview(), describeTransform());
    closeTransform (true);
    selectNotes (added, false);
    readShownAfterOwnEdit();
}

//==============================================================================
void PianoRoll::setNextNote (BeatDuration length, int velocity)
{
    lastLength = std::max (getMinimumNoteLength(), length);
    lastVelocity = juce::jlimit (1, 127, velocity);
}

juce::String PianoRoll::describeNextNote() const
{
    // In drum mode a hit is a step of the grid long, whatever the length.
    const auto length = drumMode && hasProject() ? BeatDuration::fromBeats (getGridStepInBeats()) : lastLength;
    return describeNoteLength (length) + ", velocity " + juce::String (lastVelocity);
}

juce::PopupMenu PianoRoll::makeNextNoteMenu()
{
    // The length and velocity a click gives a new note: those of the note touched last, until others are chosen here.
    const auto step = BeatDuration::fromBeats (getGridStepInBeats());
    juce::PopupMenu menu;
    menu.addSectionHeader ("Length");
    menu.addItem ("A step of the grid (" + describeNoteLength (step) + ")", [this, step] { setNextNote (step, lastVelocity); });

    for (const auto beats : { 0.125, 0.25, 0.5, 1.0, 2.0, 4.0 })
    {
        const auto length = BeatDuration::fromBeats (beats);
        menu.addItem (describeNoteLength (length), true, std::abs ((lastLength - length).inBeats()) < 1.0e-6,
                      [this, length] { setNextNote (length, lastVelocity); });
    }

    menu.addSectionHeader ("Velocity");

    for (const auto velocity : { 127, 100, 80, 64, 40 })
        menu.addItem (juce::String (velocity), true, lastVelocity == velocity, [this, velocity] { setNextNote (lastLength, velocity); });

    return menu;
}

//==============================================================================
void PianoRoll::lookAndFeelChanged()
{
    makeSeeThrough (verticalScrollBar);
    updateSettings(); // its instrument button's tint, while it asks for one
}

bool PianoRoll::lacksInstrument() const
{
    const auto track = getTrack();
    return track.isValid() && canHoldInstrument (context, track) && ! getInstrument (context, track).has_value();
}

void PianoRoll::updateSettings()
{
    const auto track = getTrack();
    const auto trackRow = getTrackRow (context, track);
    const auto key = getKey();
    const auto widthsBefore = keyButton.getIdealWidth() + chordButton.getIdealWidth();

    // The key and the chord stamp: what is chosen, or their names, muted, while nothing is.
    juce::String chordName;

    for (const auto& shape : getChordShapes())
        if (chordStamp == shape.type)
            chordName = shape.name;

    keyButton.setText (key.has_value() ? describeKey (*key) : juce::String ("Key"), key.has_value() && snapToKey ? "snap" : "",
                       "Key: " + (key.has_value() ? describeKey (*key) + (snapToKey ? ", notes snap to it" : "") : juce::String ("Off")));
    keyButton.setChosen (key.has_value());
    chordButton.setText (chordName.isNotEmpty() ? chordName : juce::String ("Chord"), {},
                         "Chord stamp: " + (chordName.isNotEmpty() ? chordName : juce::String ("Off")));
    chordButton.setChosen (chordName.isNotEmpty());
    ghostButton.setToggleState (showGhostNotes, juce::dontSendNotification);

    for (auto* c : std::initializer_list<juce::Component*> { &chordButton, &keyButton, &ghostButton })
        c->setEnabled (track.isValid());

    // A request for an instrument, in the warning colour, while the track has none: without it its notes make no sound.
    const auto& p = getPalette (*this);
    instrumentButton.setColour (juce::TextButton::buttonColourId, p.surfaceRaised.interpolatedWith (p.warning, attentionTint));
    const auto asks = lacksInstrument();

    // The row lays out again when a button's text needs another width, or the request comes or goes.
    if (asks != std::exchange (asksForInstrument, asks) || keyButton.getIdealWidth() + chordButton.getIdealWidth() != widthsBefore)
        toolRow.update();

    // Which clips are shown, and where in the song: the ruler counts from the clip. In the corner over the keys, a name and
    // the bar; whole in its tooltip.
    const auto songBar = [this] (BeatPosition beat) { return juce::String (getBarAt (context, beat) + 1); };
    juce::String corner, about;

    if (const auto shown = getShownClips(); shown.size() == 1)
    {
        const auto bar = songBar (shown.front().range.getStart());
        corner = shown.front().name + "\nBar " + bar;
        about = shown.front().name + (trackRow.has_value() ? " on " + trackRow->name : juce::String()) + ", at bar " + bar + " of the song";
    }
    else if (shown.size() > 1)
    {
        corner = juce::String ((int) shown.size()) + " clips\nBar " + songBar (getTimeOrigin());
        about = juce::String ((int) shown.size()) + " clips, from bar " + songBar (getTimeOrigin()) + " of the song";
    }
    else if (trackRow.has_value())
    {
        corner = trackRow->name + "\nBar " + songBar (getTimeOrigin());
        about = trackRow->name + ": draw a note to start a clip at bar " + songBar (getTimeOrigin()) + " of the song";
    }

    clipLabel.setText (corner, juce::dontSendNotification);
    clipLabel.setTooltip (about.isEmpty() ? about : about + ". The ruler counts from there");
    selectHint.setVisible (! track.isValid());
}

juce::PopupMenu PianoRoll::makeChordMenu()
{
    juce::PopupMenu menu;
    menu.addItem ("Off: one note per click", true, ! chordStamp.has_value(),
                  [this]
                  {
                      chordStamp.reset();
                      updateSettings();
                  });
    menu.addSectionHeader ("A click places the chord, from the note clicked");

    for (const auto& shape : getChordShapes())
    {
        const auto type = shape.type;
        menu.addItem (shape.name, true, chordStamp == type,
                      [this, type]
                      {
                          chordStamp = type;
                          updateSettings();
                      });
    }

    return menu;
}

juce::PopupMenu PianoRoll::makeKeyMenu()
{
    const auto track = getTrackRow (context, getTrack());

    if (! track.has_value())
        return {};

    // Off, or a root and a scale. Rows outside the key are shaded, and notes can snap to it.
    const auto key = getKey();
    juce::PopupMenu menu;
    menu.addSectionHeader ("The key of " + track->name);
    menu.addItem ("Off: no shading or snapping", true, ! key.has_value(), [this] { setKey (std::nullopt); });

    for (int root = 0; root < 12; ++root)
    {
        juce::PopupMenu scales;

        for (const auto scale : getKeyScales())
        {
            const Key choice { root, scale };
            scales.addItem (getScaleName (scale), true, key.has_value() && key->root == root && key->scale == scale,
                            [this, choice] { setKey (choice); });
        }

        menu.addSubMenu (juce::MidiMessage::getMidiNoteName (root, true, false, 0), scales, true, nullptr,
                         key.has_value() && key->root == root);
    }

    menu.addSeparator();
    addCommandItems (menu, getCommands(), { "pianoRoll.snapToKey", "pianoRoll.keyForAllTracks" });
    return menu;
}

void PianoRoll::setDrumMode (bool on)
{
    const auto track = getTrack();

    if (track.isValid())
        setDrumTrack (context, track, on);

    drumMode = on && track.isValid();
    clipsChanged();
    scrollToNotes();
}

//==============================================================================
void PianoRoll::addCommands (CommandRegistry& registry)
{
    const auto hasNotes = [this] { return ! getSelectedNoteRefs().empty(); };

    registry.add ({ .id = "note.selectAll",
                    .name = "Select All Notes",
                    .category = "Note",
                    .description = "Selects every note of the clips in the piano roll.",
                    .synonyms = { "all notes", "everything" },
                    .perform = [this] { selectAllNotes(); },
                    .isEnabled = [this] { return isActive() && ! getClips().empty(); },
                    .keyPriority = Command::notePriority });

    // Escape, as in Live: after a drag and a transform, which take it first (keyPressed(), note.cancelTransform), and before the
    // Smart Tool.
    registry.add ({ .id = "note.deselectAll",
                    .name = "Deselect All Notes",
                    .category = "Note",
                    .description = "Clears the piano roll's selection of notes.",
                    .synonyms = { "select none", "clear selection", "unselect" },
                    .perform = [this] { selectNotes ({}, false); },
                    .isEnabled = [this] { return isActive() && ! getSelectedNoteRefs().empty(); },
                    .keyPriority = Command::notePriority });

    struct TransformCommand
    {
        Transform::Kind kind;
        const char* id;
        const char* name;
        const char* description;
        juce::StringArray synonyms;
    };

    for (const auto& command :
         { TransformCommand { Transform::Kind::quantize,
                              "note.quantizeSettings",
                              "Quantize...",
                              "Shows how quantizing would move the selected notes, with its strength and swing, before you apply it.",
                              {} },
           TransformCommand { Transform::Kind::legato,
                              "note.legatoSettings",
                              "Legato...",
                              "Shows the selected notes lasting until the next ones start, with a gap you choose, before you apply it.",
                              {} },
           TransformCommand { Transform::Kind::chop,
                              "note.chopSettings",
                              "Chop...",
                              "Shows the selected notes cut into pieces of the grid's length before you apply it.",
                              {} },
           TransformCommand { Transform::Kind::transpose,
                              "note.transposeSettings",
                              "Transpose...",
                              "Shows the selected notes moved up or down, in semitones or steps of the key, before you apply it.",
                              {} },
           TransformCommand { Transform::Kind::strum,
                              "note.strumSettings",
                              "Strum...",
                              "Shows the selected chords' notes starting one after another, as a guitar's strings sound, before you "
                              "apply it.",
                              { "guitar", "spread", "roll chord" } },
           TransformCommand { Transform::Kind::humanize,
                              "note.humanizeSettings",
                              "Humanize...",
                              "Shows the selected notes' timing and velocity varied a little, as a player's are, before you apply it.",
                              { "random", "feel", "loose", "groove" } },
           TransformCommand { Transform::Kind::arpeggiate,
                              "note.arpeggiateSettings",
                              "Arpeggiate...",
                              "Shows the selected chords played a note at a time, a step of the grid apart, before you apply it.",
                              { "arp", "broken chord", "arpeggio" } } })
    {
        const auto kind = command.kind;
        auto synonyms = juce::StringArray { "transform", "preview", "midi tools" };
        synonyms.addArray (command.synonyms);

        registry.add ({ .id = command.id,
                        .name = command.name,
                        .category = "Note",
                        .description = command.description,
                        .synonyms = synonyms,
                        .perform = [this, kind] { openTransform (kind); },
                        .isEnabled = hasNotes,
                        .keyPriority = Command::notePriority });
    }

    registry.add ({ .id = "note.applyTransform",
                    .name = "Apply Transform",
                    .category = "Note",
                    .description = "Makes the change the piano roll previews.",
                    .synonyms = { "commit", "ok" },
                    .perform = [this] { applyTransform(); },
                    .isEnabled = [this, hasNotes] { return transformOpen && hasNotes(); },
                    .keyPriority = Command::notePriority });

    registry.add ({ .id = "note.cancelTransform",
                    .name = "Cancel Transform",
                    .category = "Note",
                    .description = "Closes the transform the piano roll previews, without changing the notes.",
                    .synonyms = { "close", "discard" },
                    .perform = [this] { closeTransform(); },
                    .isEnabled = [this] { return transformOpen; },
                    .keyPriority = Command::notePriority + 1 }); // Escape: before Deselect All Notes

    // View settings: changing them isn't an edit of the song.
    registry.add ({ .id = "pianoRoll.drumMode",
                    .name = "Drum Mode",
                    .category = "Piano Roll",
                    .description = "Shows the rows as drums, named after them, with notes as hits. Drum tracks start in it.",
                    .synonyms = { "drums", "beats", "pads", "drum map" },
                    .perform = [this] { setDrumMode (! drumMode); },
                    .isEnabled = [this] { return getTrack().isValid(); },
                    .isTicked = [this] { return drumMode; } });

    registry.add ({ .id = "pianoRoll.ghostNotes",
                    .name = "Ghost Notes",
                    .category = "Piano Roll",
                    .description = "Shows faintly the notes of other tracks' clips. Double-right-click one to edit its clip.",
                    .synonyms = { "other tracks", "background notes", "ghost channels" },
                    .perform =
                        [this]
                    {
                        showGhostNotes = ! showGhostNotes;
                        updateSettings();
                        grid->repaint();
                    },
                    .isTicked = [this] { return showGhostNotes; } });

    registry.add ({ .id = "pianoRoll.snapToKey",
                    .name = "Snap to Key",
                    .category = "Piano Roll",
                    .description = "Places new notes, and notes dragged up or down, only on the track's key.",
                    .synonyms = { "scale", "scale lock", "key lock", "in key" },
                    .perform =
                        [this]
                    {
                        snapToKey = ! snapToKey;
                        updateSettings();
                    },
                    .isEnabled = [this] { return getKey().has_value(); },
                    .isTicked = [this] { return snapToKey && getKey().has_value(); } });

    registry.add ({ .id = "pianoRoll.keyForAllTracks",
                    .name = "Use This Key on Every Track",
                    .category = "Piano Roll",
                    .description = "Gives every track the key of the track in the piano roll.",
                    .synonyms = { "song key", "global key", "scale for all", "same key" },
                    .perform = [this] { useKeyOnEveryTrack (context, getKey()); },
                    .isEnabled = [this] { return getKey().has_value(); } });

    refreshShortcutTexts();
}

void PianoRoll::refreshShortcutTexts()
{
    TimelineEditor::refreshShortcutTexts();
    chordButton.setTooltip ("Chord stamp: a click places a whole chord of this kind instead of one note");
    keyButton.setTooltip ("The track's key, if you choose one: rows outside it are shaded, and notes can snap to it");
    ghostButton.setTooltip (withShortcut (getCommands(), "Ghost notes: other tracks' notes, shown faintly", "pianoRoll.ghostNotes"));
}
} // namespace phazite::ui
