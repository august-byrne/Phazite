// SPDX-License-Identifier: AGPL-3.0-or-later
#include "InputGate.h"

namespace phazite::ui
{
namespace
{
    // The commands a key runs while a mouse button is down or the window's hold holds: those that change nothing in the song,
    // its undo history or its files, but how it plays and how it shows (playing and stopping, the tools, which take over as the
    // mouse goes up, and the editors' zoom). A drag is one undo step from its press to its release: Ctrl+Z in the middle of a
    // clip's drag took the drag's step back and left the rest of it in a step without a name (known bug 45 until 2026-11-14),
    // and a command that begins a step of its own (Capture, Consolidate) joined the drag's, which Escape then took back with
    // it. A hold keeps the window from changing the project while it waits, but lets a recording or the song be stopped. Named
    // one by one, so that a command added later waits for the mouse to go up until it is shown to change nothing
    // (tests/EditorDragTests.cpp runs every command by its key in the middle of a drag).
    bool changesNothing (const Command& command)
    {
        static const juce::StringArray ids { "transport.playStop",
                                             "transport.playPause",
                                             "tool.smart",
                                             "tool.draw",
                                             "tool.paint",
                                             "tool.slice",
                                             "tool.slip",
                                             "tool.mute",
                                             "tool.delete",
                                             "tool.select",
                                             "tool.zoom",
                                             "view.zoomIn",
                                             "view.zoomOut",
                                             "view.zoomToFit",
                                             "view.zoomToSelection",
                                             "view.zoomBack",
                                             "view.centreOnPlayhead",
                                             "view.followPlayback" };
        return ids.contains (command.id);
    }

    // The commands a key runs while a card shows over the window (the settings), as VS Code lets through its modal editor only
    // the keys of quitting, full screen, zooming, saving and the settings' own commands (modalEditorPart.ts): no other command
    // of the window behind runs, so that Space plays nothing and a letter edits nothing under the card.
    bool runsOverCard (const Command& command)
    {
        static const juce::StringArray ids { "options.settings",      "options.audioSettings",
                                             "options.midiSettings",  "options.keyboardShortcuts",
                                             "view.fullScreen",       "view.interfaceLarger",
                                             "view.interfaceSmaller", "view.interfaceNormal",
                                             "project.save",          "app.quit" };
        return ids.contains (command.id);
    }

    bool isMouseButtonDown()
    {
        return juce::Desktop::getInstance().getNumDraggingMouseSources() > 0;
    }
} // namespace

bool InputGate::allowedByTheMouse (const Command& command)
{
    return ! isMouseButtonDown() || changesNothing (command);
}

bool InputGate::allows (const Command& command) const
{
    return allowedByTheMouse (command) && (! holding || changesNothing (command)) && (! cardShowing || runsOverCard (command));
}
} // namespace phazite::ui
