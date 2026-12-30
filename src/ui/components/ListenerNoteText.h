// SPDX-License-Identifier: AGPL-3.0-or-later
// How the window writes what a listener wrote about the song (services/ListenerNotes.h), in the playlist
// (ui/playlist/ListenerNotesLane.h) and in the Project view's list (ui/project/ListenerNotesPane.h) alike.
#pragma once

#include "services/SharingServer.h"

namespace phazite::ui
{
// Where a note is in the song as it is now, who wrote it, and what the mix was called that they heard: "Bar 17 · Mia · Louder
// drums"; who didn't say is "No name", as on the link's page. And with when it was written: "... · 27 Dec 2026, 14:05".
juce::String describeListenerNote (const ListenerNote&);
juce::String describeListenerNoteWithTime (const ListenerNote&);

// Its words on one line, cut after so many letters.
juce::String getWordsOnOneLine (const ListenerNote&, int mostLetters);
} // namespace phazite::ui
