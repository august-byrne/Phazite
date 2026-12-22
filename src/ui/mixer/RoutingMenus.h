// SPDX-License-Identifier: AGPL-3.0-or-later
// A channel's routing as the mixer's strips and the inspector offer it (docs/design/mixer.md): what comes into it, where its
// sound goes, and what it sends to, each a menu made by a function that a test can read, and shown under its button. Each menu
// joins two channels from its own end: a send made in the one that sends is the same as one made in the one that takes in. Each
// channel has its colour's dot there, as in a sidechain's menu (ui/devices/SidechainMenus.h: makeTrackItem()).
#pragma once

#include "model/base/IDs.h"

#include <juce_gui_basics/juce_gui_basics.h>

namespace phazite
{
class ProjectContext;
}

namespace phazite::ui
{
class CommandBridge;

// The menu of what comes into a track: Instrument (the instruments, greyed with why on a track with audio clips), Audio Input
// (the audio device's inputs, as the arm switch lists them: ui/components/ArmButton.h), Another Track (every channel it could
// take in: getSourceChoices(); one ticked comes in by a send, which choosing it again takes away; one that comes in by its
// output is ticked and greyed, with why); and, with an instrument, that one shown in the Devices view, and Remove. Of a bus,
// those channels at once. Empty for a plain folder, with no sound of its own.
juce::PopupMenu makeInputMenu (ProjectContext&, CommandBridge&, TrackID, juce::Component& target);
void showInputMenu (ProjectContext&, CommandBridge&, TrackID, juce::Component& target);

// The menu of what a channel sends a copy of its sound to: a new track, or a new track with an effect chosen here, each the
// last; then every channel it could send to (getSendChoices()), those sent to already first: ticked where it sends there
// already, greyed, with why, where its sound would come back.
juce::PopupMenu makeSendMenu (ProjectContext&, TrackID from, juce::Component& target);
void showSendMenu (ProjectContext&, TrackID from, juce::Component& target);

// The menu of where a channel's sound goes (getOutputChoices()): the master, or a bus, which a track or a bus then goes into,
// or, under a line, "Tracks", a track it plays into; each whose sound would come back to it greyed, with why; a new bus from
// the selected tracks, this one among them; and last, no output, to be heard only through its sends.
juce::PopupMenu makeOutputMenu (ProjectContext&, CommandBridge&, TrackID, juce::Component& target);
void showOutputMenu (ProjectContext&, CommandBridge&, TrackID, juce::Component& target);

// What the button that adds a send says it does, in a strip and the inspector alike.
juce::String describeNewSend();
} // namespace phazite::ui
