// SPDX-License-Identifier: AGPL-3.0-or-later
// The window's gate on input: what keeps the user's input from the window now, and the one answer every key path asks
// before a key runs a command or plays a note. The main window owns it (app/MainWindow.h); what holds the input tells it:
// the card over the window while it shows (the settings: ui/components/ModalCard.h, AppShell::showModal()), and the
// window's hold while something waits (app/InputHold.h: a command waiting for the plug-ins' states, an audio file's work,
// a value typed into a plug-in's control while the plug-in reads it). A mouse button down keeps some commands from the keys
// too, asked of the mouse itself.
//
// Each of those allows the commands on its one list, written in InputGate.cpp: with a mouse button down or while the hold
// holds, those that change nothing in the song, its undo history or its files (playing and stopping, the tools, the
// editors' zoom); while the card shows, those that run over VS Code's modal editor (the commands that open the settings at a
// group, Full Screen, the interface's size, Save and Quit). With more than one, only what each allows. Every key path asks
// allows(): the window's shortcuts (KeyDispatcher), the keys a plug-in's window passes back (PluginKeys), the hold's and
// the card's keys, the progress window's; and the computer keyboard plays a note only where allowsNotes().
//
// It answers for the keys alone. The card and the hold are each a modal component of JUCE's (ModalCard.h, app/InputHold.h),
// which keeps the mouse, and the keys of every window, menu and dialog behind it, from them, and passes the keys it takes on
// to what asks the gate.
#pragma once

#include "model/commands/CommandRegistry.h"

#include <juce_gui_basics/juce_gui_basics.h>

namespace phazite::ui
{
class InputGate
{
public:
    InputGate() = default;

    // A card over the window shows, or no longer does (AppShell::showModal(), closeModal()).
    void setCardShowing (bool shows) noexcept { cardShowing = shows; }
    bool isCardShowing() const noexcept { return cardShowing; }

    // The window's hold holds, or has let go (InputHold: its first holdInput() and the releaseInput() that matches its last).
    void setHolding (bool holds) noexcept { holding = holds; }
    bool isHolding() const noexcept { return holding; }

    // Whether a card or a hold keeps the input from the window.
    bool holdsInput() const noexcept { return cardShowing || holding; }

    // Whether a key may run a command now: with nothing holding and no mouse button down, every command; otherwise only
    // what each that holds allows.
    bool allows (const Command&) const;

    // The same where there is no gate (a KeyDispatcher given none: the tests', the shortcuts editor's): the mouse's rule alone.
    static bool allowedByTheMouse (const Command&);

    // Whether the computer keyboard may start a note now: while nothing holds the input (a mouse button down doesn't stop
    // it). Notes held end all the same.
    bool allowsNotes() const noexcept { return ! holdsInput(); }

private:
    bool cardShowing = false, holding = false;

    JUCE_DECLARE_NON_COPYABLE (InputGate)
};
} // namespace phazite::ui
