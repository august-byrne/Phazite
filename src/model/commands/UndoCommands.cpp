// SPDX-License-Identifier: AGPL-3.0-or-later
#include "internal/UndoCommands.h"
#include "CommandRegistry.h"
#include "internal/Undo.h"

#include <PhaziteText/model-commands.h>

namespace phazite
{
namespace words = ::phazite::text::model::commands;
namespace categories = ::phazite::text::model::commands::categories;

void addUndoCommands (CommandRegistry& registry, Selection& selection)
{
    registry.add ({ .id = "edit.undo",
                    .name = words::commands::edit::undo::name,
                    .category = categories::edit,
                    .description = words::commands::edit::undo::description,
                    .synonyms = phazite::splitSynonyms (words::commands::edit::undo::synonyms),
                    .perform = withSong (selection, [] (Song& song) { undo (song); }),
                    .isEnabled = ifSong (selection, [] (const Song& song) { return canUndo (song); }),
                    .currentName = [&selection] { return describeUndo (selection.getSong()); },
                    .repeatsWhileHeld = true });

    registry.add ({ .id = "edit.redo",
                    .name = words::commands::edit::redo::name,
                    .category = categories::edit,
                    .description = words::commands::edit::redo::description,
                    .synonyms = phazite::splitSynonyms (words::commands::edit::redo::synonyms),
                    .perform = withSong (selection, [] (Song& song) { redo (song); }),
                    .isEnabled = ifSong (selection, [] (const Song& song) { return canRedo (song); }),
                    .currentName = [&selection] { return describeRedo (selection.getSong()); },
                    .repeatsWhileHeld = true });

    registry.add ({ .id = "edit.undoOrRedo",
                    .name = words::commands::edit::undoOrRedo::name,
                    .category = categories::edit,
                    .description = words::commands::edit::undoOrRedo::description,
                    .synonyms = phazite::splitSynonyms (words::commands::edit::undoOrRedo::synonyms),
                    .perform = withSong (selection, [] (Song& song) { undoOrRedo (song); }),
                    .isEnabled = ifSong (selection, [] (const Song& song) { return canUndo (song) || canRedo (song); }),
                    .currentName = [&selection] { return describeUndoOrRedo (selection.getSong()); } });
}
} // namespace phazite
