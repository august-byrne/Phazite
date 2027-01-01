// SPDX-License-Identifier: AGPL-3.0-or-later
// How the window writes what a listener wrote about the song (services/ListenerNotes.h), and the replies to it, in the
// playlist (ui/playlist/ListenerNotesLane.h), in the Project view's list (ui/project/ListenerNotesPane.h) and in notices
// (ui/shell/ListenerNoteNotices.h) alike.
#pragma once

#include "services/SharingServer.h"

namespace phazite::ui
{
// Where a note is in the song as it is now, with the stem it is about if it is about one alone, who wrote it, what the mix was
// called that they heard, and how many replies there are: "Bar 17 · Bass · Mia · Louder drums · 2 replies". And with when it was
// written: "... · 27 Dec 2026, 14:05".
juce::String describeListenerNote (const ListenerNote&);
juce::String describeListenerNoteWithTime (const ListenerNote&);

// The first of those alone, "Bar 17 · Bass" or "Bar 17"; who wrote a note, or a reply, as "No name" where they didn't say, as
// on the link's page, and "You" where a reply is the user's; and when: "27 Dec 2026, 14:05".
juce::String describePlace (const ListenerNote&);
juce::String describeWriter (const ListenerNote&);
juce::String describeWriter (const ListenerReply&);
juce::String describeWhen (juce::Time);

// The words of either on one line, cut after so many letters.
juce::String getWordsOnOneLine (const juce::String& text, int mostLetters);
} // namespace phazite::ui
