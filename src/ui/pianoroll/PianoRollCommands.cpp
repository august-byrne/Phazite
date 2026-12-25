// SPDX-License-Identifier: AGPL-3.0-or-later
// The piano roll's transforms (quantize, legato, chop, transpose, strum, humanize and arpeggiate, with a preview), its
// settings' menus, and its commands.
#include "PianoRollParts.h"
#include "model/arrangement/PlaylistModel.h"
#include "model/mixer/MixerModel.h"
#include "ui/devices/DeviceMenus.h"
#include "ui/input/CommandUI.h"
#include "ui/theme/LookAndFeel.h"

#include <PhaziteText/model-commands.h>
#include <PhaziteText/ui-pianoroll.h>
#include <PhaziteText/units.h>
#include <string_view>
#include <utility>

namespace phazite::ui
{
namespace words = ::phazite::text::ui::pianoroll;
namespace categories = ::phazite::text::model::commands::categories;

BeatDuration PianoRoll::getGridStepOf (const std::vector<NoteData>& notes) const
{
    auto first = notes.empty() ? getView().start : notes.front().start;

    for (const auto& note : notes)
        if (note.start < first)
            first = note.start;

    return getGridStepAt (first);
}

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
            settings.grid = getTimelineGrid().getLines(); // as it is now
            return quantize (notes, settings);
        }

        case Transform::Kind::legato:
            return legato (notes, transform.legatoGapBeats);

        case Transform::Kind::chop:
            return chop (notes, getGridStepOf (notes).inBeats());

        case Transform::Kind::strum:
            return strum (notes, transform.strum);

        case Transform::Kind::humanize:
            return humanize (notes, transform.humanize);

        case Transform::Kind::arpeggiate:
        {
            auto settings = transform.arpeggio;
            settings.stepBeats = getGridStepOf (notes).inBeats(); // a step of the grid apart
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
            return words::pianoRoll::transforms::quantize;
        case Transform::Kind::legato:
            return words::pianoRoll::transforms::legato;
        case Transform::Kind::chop:
            return words::pianoRoll::transforms::chop;
        case Transform::Kind::strum:
            return words::pianoRoll::transforms::strum;
        case Transform::Kind::humanize:
            return words::pianoRoll::transforms::humanize;
        case Transform::Kind::arpeggiate:
            return words::pianoRoll::transforms::arpeggiate;
        case Transform::Kind::transpose:
        default:
            return words::pianoRoll::transforms::transpose;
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
    lastLength = BeatDuration::max (getMinimumNoteLength(), length);
    lastVelocity = juce::jlimit (1, 127, velocity);
}

juce::String PianoRoll::describeNextNote() const
{
    // In drum mode a hit is a step of the grid long, whatever the length.
    const auto length = drumMode && hasProject() ? getGridStepAt (getView().start) : lastLength;
    return words::pianoRoll::nextNote::described (describeNoteLength (length), lastVelocity);
}

juce::PopupMenu PianoRoll::makeNextNoteMenu()
{
    // The length and velocity a click gives a new note: those of the note touched last, until others are chosen here.
    const auto step = getGridStepAt (getView().start);
    juce::PopupMenu menu;
    menu.addSectionHeader (words::pianoRoll::nextNote::lengthHeader);
    menu.addItem (words::pianoRoll::nextNote::gridStep (describeNoteLength (step)), [this, step] { setNextNote (step, lastVelocity); });

    for (const auto beats : { 0.125, 0.25, 0.5, 1.0, 2.0, 4.0 })
    {
        const auto length = BeatDuration::fromBeats (beats);
        menu.addItem (describeNoteLength (length), true, std::abs ((lastLength - length).inBeats()) < 1.0e-6,
                      [this, length] { setNextNote (length, lastVelocity); });
    }

    menu.addSectionHeader (words::shared::velocity);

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

    namespace row = words::pianoRoll::row;
    const auto keyName = key.has_value() ? describeKey (*key) : juce::String();
    keyButton.setText (key.has_value() ? keyName : juce::String (row::keyName),
                       key.has_value() && snapToKey ? juce::String (row::snapWord) : juce::String(),
                       ! key.has_value() ? juce::String (row::keyOff)
                       : snapToKey       ? juce::String (row::keySnaps (keyName))
                                         : juce::String (row::keySpoken (keyName)));
    keyButton.setChosen (key.has_value());
    chordButton.setText (chordName.isNotEmpty() ? chordName : juce::String (row::chordName), {},
                         chordName.isNotEmpty() ? juce::String (row::chordSpoken (chordName)) : juce::String (row::chordOff));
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

    namespace says = words::pianoRoll::clipsAbout;
    constexpr std::string_view newLine { "\n" };

    if (const auto shown = getShownClips(); shown.size() == 1)
    {
        const auto bar = songBar (shown.front().range.getStart());
        corner = words::pianoRoll::corner::oneClip (shown.front().name, newLine, bar);
        about = trackRow.has_value() ? juce::String (says::clipOnTrack (shown.front().name, trackRow->name, bar))
                                     : juce::String (says::clipAlone (shown.front().name, bar));
    }
    else if (shown.size() > 1)
    {
        corner = words::pianoRoll::corner::clips (shown.size(), newLine, songBar (getTimeOrigin()));
        about = says::clips (shown.size(), songBar (getTimeOrigin()));
    }
    else if (trackRow.has_value())
    {
        corner = words::pianoRoll::corner::trackOnly (newLine, songBar (getTimeOrigin())); // the tab row names the track
        about = says::trackOnly (trackRow->name, songBar (getTimeOrigin()));
    }

    clipLabel.setText (corner, juce::dontSendNotification);
    clipLabel.setTooltip (about.isEmpty() ? about : juce::String (says::rulerCounts (about)));
    selectHint.setVisible (! track.isValid());
}

juce::PopupMenu PianoRoll::makeChordMenu()
{
    juce::PopupMenu menu;
    menu.addItem (words::pianoRoll::chordMenu::off, true, ! chordStamp.has_value(),
                  [this]
                  {
                      chordStamp.reset();
                      updateSettings();
                  });
    menu.addSectionHeader (words::pianoRoll::chordMenu::header);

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
    menu.addSectionHeader (words::pianoRoll::keyMenu::header (track->name));
    menu.addItem (words::pianoRoll::keyMenu::off, true, ! key.has_value(), [this] { setKey (std::nullopt); });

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
    drumTrack = track;
    clipsChanged();
    scrollToNotes();
}

//==============================================================================
void PianoRoll::addCommands (CommandRegistry& registry)
{
    const auto hasNotes = [this] { return ! getSelectedNoteRefs().empty(); };

    registry.add ({ .id = "note.selectAll",
                    .name = words::commands::note::selectAll::name,
                    .category = categories::note,
                    .description = words::commands::note::selectAll::description,
                    .synonyms = phazite::splitSynonyms (words::commands::note::selectAll::synonyms),
                    .perform = [this] { selectAllNotes(); },
                    .isEnabled = [this] { return isActive() && ! getClips().empty(); },
                    .keyPriority = Command::notePriority });

    // Escape, as in Live: after a drag and a transform, which take it first (keyPressed(), note.cancelTransform), and before the
    // Smart Tool.
    registry.add ({ .id = "note.deselectAll",
                    .name = words::commands::note::deselectAll::name,
                    .category = categories::note,
                    .description = words::commands::note::deselectAll::description,
                    .synonyms = phazite::splitSynonyms (words::commands::note::deselectAll::synonyms),
                    .perform = [this] { selectNotes ({}, false); },
                    .isEnabled = [this] { return isActive() && ! getSelectedNoteRefs().empty(); },
                    .keyPriority = Command::notePriority });

    struct TransformCommand
    {
        Transform::Kind kind;
        const char* id;
        text::Text name;
        text::Text description;
        juce::StringArray synonyms;
    };

    for (const auto& command :
         { TransformCommand { Transform::Kind::quantize, "note.quantizeSettings", words::commands::note::quantizeSettings::name,
                              words::commands::note::quantizeSettings::description, juce::StringArray {} },
           TransformCommand { Transform::Kind::legato, "note.legatoSettings", words::commands::note::legatoSettings::name,
                              words::commands::note::legatoSettings::description, juce::StringArray {} },
           TransformCommand { Transform::Kind::chop, "note.chopSettings", words::commands::note::chopSettings::name,
                              words::commands::note::chopSettings::description, juce::StringArray {} },
           TransformCommand { Transform::Kind::transpose, "note.transposeSettings", words::commands::note::transposeSettings::name,
                              words::commands::note::transposeSettings::description, juce::StringArray {} },
           TransformCommand { Transform::Kind::strum, "note.strumSettings", words::commands::note::strumSettings::name,
                              words::commands::note::strumSettings::description,
                              phazite::splitSynonyms (words::commands::note::strumSettings::synonyms) },
           TransformCommand { Transform::Kind::humanize, "note.humanizeSettings", words::commands::note::humanizeSettings::name,
                              words::commands::note::humanizeSettings::description,
                              phazite::splitSynonyms (words::commands::note::humanizeSettings::synonyms) },
           TransformCommand { Transform::Kind::arpeggiate, "note.arpeggiateSettings", words::commands::note::arpeggiateSettings::name,
                              words::commands::note::arpeggiateSettings::description,
                              phazite::splitSynonyms (words::commands::note::arpeggiateSettings::synonyms) } })
    {
        const auto kind = command.kind;
        auto synonyms = phazite::splitSynonyms (words::commands::note::transforms::synonyms);
        synonyms.addArray (command.synonyms);

        registry.add ({ .id = command.id,
                        .name = command.name,
                        .category = categories::note,
                        .description = command.description,
                        .synonyms = synonyms,
                        .perform = [this, kind] { openTransform (kind); },
                        .isEnabled = hasNotes,
                        .keyPriority = Command::notePriority });
    }

    registry.add ({ .id = "note.applyTransform",
                    .name = words::commands::note::applyTransform::name,
                    .category = categories::note,
                    .description = words::commands::note::applyTransform::description,
                    .synonyms = phazite::splitSynonyms (words::commands::note::applyTransform::synonyms),
                    .perform = [this] { applyTransform(); },
                    .isEnabled = [this, hasNotes] { return transformOpen && hasNotes(); },
                    .keyPriority = Command::notePriority });

    registry.add ({ .id = "note.cancelTransform",
                    .name = words::commands::note::cancelTransform::name,
                    .category = categories::note,
                    .description = words::commands::note::cancelTransform::description,
                    .synonyms = phazite::splitSynonyms (words::commands::note::cancelTransform::synonyms),
                    .perform = [this] { closeTransform(); },
                    .isEnabled = [this] { return transformOpen; },
                    .keyPriority = Command::notePriority + 1 }); // Escape: before Deselect All Notes

    // View settings: changing them isn't an edit of the song.
    registry.add ({ .id = "pianoRoll.drumMode",
                    .name = words::commands::pianoRoll::drumMode::name,
                    .category = categories::pianoRoll,
                    .description = words::commands::pianoRoll::drumMode::description,
                    .synonyms = phazite::splitSynonyms (words::commands::pianoRoll::drumMode::synonyms),
                    .perform = [this] { setDrumMode (! drumMode); },
                    .isEnabled = [this] { return getTrack().isValid(); },
                    .isTicked = [this] { return drumMode; } });

    registry.add ({ .id = "pianoRoll.ghostNotes",
                    .name = words::commands::pianoRoll::ghostNotes::name,
                    .category = categories::pianoRoll,
                    .description = words::commands::pianoRoll::ghostNotes::description,
                    .synonyms = phazite::splitSynonyms (words::commands::pianoRoll::ghostNotes::synonyms),
                    .perform =
                        [this]
                    {
                        showGhostNotes = ! showGhostNotes;
                        updateSettings();
                        grid->repaint();
                    },
                    .isTicked = [this] { return showGhostNotes; } });

    // The lane under the notes, as its edge folds it: the lane's menu lists it, and the keys and the palette reach it.
    registry.add ({ .id = "pianoRoll.foldLane",
                    .name = words::commands::pianoRoll::foldLane::name,
                    .category = categories::pianoRoll,
                    .description = words::commands::pianoRoll::foldLane::description,
                    .synonyms = phazite::splitSynonyms (words::commands::pianoRoll::foldLane::synonyms),
                    .perform = [this] { setVelocityFolded (! velocityFolded); },
                    .isTicked = [this] { return velocityFolded; } });

    registry.add ({ .id = "pianoRoll.snapToKey",
                    .name = words::commands::pianoRoll::snapToKey::name,
                    .category = categories::pianoRoll,
                    .description = words::commands::pianoRoll::snapToKey::description,
                    .synonyms = phazite::splitSynonyms (words::commands::pianoRoll::snapToKey::synonyms),
                    .perform =
                        [this]
                    {
                        snapToKey = ! snapToKey;
                        updateSettings();
                    },
                    .isEnabled = [this] { return getKey().has_value(); },
                    .isTicked = [this] { return snapToKey && getKey().has_value(); } });

    registry.add ({ .id = "pianoRoll.keyForAllTracks",
                    .name = words::commands::pianoRoll::keyForAllTracks::name,
                    .category = categories::pianoRoll,
                    .description = words::commands::pianoRoll::keyForAllTracks::description,
                    .synonyms = phazite::splitSynonyms (words::commands::pianoRoll::keyForAllTracks::synonyms),
                    .perform = [this] { useKeyOnEveryTrack (context, getKey()); },
                    .isEnabled = [this] { return getKey().has_value(); } });

    refreshShortcutTexts();
}

void PianoRoll::refreshShortcutTexts()
{
    TimelineEditor::refreshShortcutTexts();
    chordButton.setTooltip (words::pianoRoll::tooltips::chordStamp);
    keyButton.setTooltip (words::pianoRoll::tooltips::key);
    ghostButton.setTooltip (withShortcut (getCommands(), words::pianoRoll::tooltips::ghostNotes, "pianoRoll.ghostNotes"));
}
} // namespace phazite::ui
