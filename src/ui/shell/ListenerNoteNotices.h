// SPDX-License-Identifier: AGPL-3.0-or-later
// What listeners write about the song, told in the window's notices as it comes (services/ListenerNotes.h): how many new notes
// and replies there are, the first of them with their words, and the way to them. But not what comes to the note that is open
// in sight, where it shows already. And what the user wrote under a note that nobody will read: a reply that the server
// doesn't take, or one whose note went meanwhile, with its words to copy.
#pragma once

#include "services/ListenerNotes.h"

#include <juce_events/juce_events.h>

#include <functional>

namespace phazite::ui
{
class Notices;

class ListenerNoteNotices : private juce::ChangeListener
{
public:
    ListenerNoteNotices (Notices&, ListenerNotes&); // which outlive this
    ~ListenerNoteNotices() override;

    // Goes to a note, whose window this is: one that may have gone since. And whether the playlist, where the open one shows, is
    // in sight.
    std::function<void (const ListenerNotes::Name&)> onPicked;
    std::function<bool()> isOpenInSight;

    // Tells of what the user was writing under a note, and hadn't sent, as that went.
    void tellLost (const juce::String& text);

    std::function<void (const juce::String&)> copyText; // onto the clipboard, unless replaced (tests)

private:
    Notices& notices;
    ListenerNotes& notes;

    void changeListenerCallback (juce::ChangeBroadcaster*) override;
    juce::String describe (const ListenerNotes::News&) const;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ListenerNoteNotices)
};
} // namespace phazite::ui
