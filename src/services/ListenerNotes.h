// SPDX-License-Identifier: AGPL-3.0-or-later
// What listeners wrote about the open project's song on the links it was shared on (services/SongLinks.h;
// docs/design/sharing.md), for the song to show at the bars they are about, and which of it was dealt with: ticked off here,
// which the listeners see too. Asked for as a project opens that has such links, as Phazite comes back to the front and now and
// then while it is there, unless the user turned that off, and when the user asks; for any other project nobody is asked
// anything. This computer keeps what it knows of them in a folder only the user's account can open, never in the project, as
// they are other people's names and words: so they show without the web too, and still do once a link has ended. Message thread.
#pragma once

#include "model/base/BackgroundJobs.h"
#include "services/SharingServer.h"

#include <juce_events/juce_events.h>

#include <memory>
#include <utility>
#include <vector>

namespace phazite
{
class Sharing;
class SongLinks;

class ListenerNotes final : public juce::ChangeBroadcaster,
                            private juce::ChangeListener,
                            private juce::Timer
{
public:
    // In milliseconds, which the tests set: how often it looks for new notes while Phazite is in front; and how soon again at
    // most as it comes back there, or where changes couldn't be sent.
    struct Options
    {
        int lookEvery = 10 * 60 * 1000;
        int lookAgainAfter = 60 * 1000;
    };

    ListenerNotes (Sharing&, SongLinks&, Options); // which outlive this
    ListenerNotes (Sharing&, SongLinks&);
    ~ListenerNotes() override; // what is being asked is cancelled, and waited for

    // One of them, by its link and its own ID there.
    struct Name
    {
        juce::String link {}, note {};
        bool operator== (const Name&) const = default;
    };

    struct Note
    {
        Name name {};
        ListenerNote said {}; // as it stands: what was changed here, and the server doesn't know yet, is in it

        bool operator== (const Note&) const = default;
    };

    // Whether the song was ever shared from this computer, so that there can be any. All there are, in the song's order; one
    // of them, or nullptr; and how many aren't dealt with. A change message follows every change of these and what follows.
    bool hasLinks() const noexcept { return ! links.empty(); }
    const std::vector<Note>& getAll() const noexcept { return notes; }
    const Note* find (const Name&) const noexcept;
    int getNumOpen() const noexcept;

    // Which version of the song a note's writer heard, by its ID, as far as this computer knows (SharedVersions.h), or nothing.
    juce::String findVersion (const Note&) const;

    // Whether it looks for new ones by itself; else only when asked to.
    void setLooksByItself (bool);

    // Looks for new ones now, where the song has a link that hasn't ended; whether it is at it; and why it couldn't the last
    // time, which the user need not hear of unless they asked.
    void look();
    bool canLook() const noexcept;
    bool isLooking() const noexcept { return looking != nullptr; }
    const juce::String& getProblem() const noexcept { return problem; }

    // Ticks one off as dealt with, or takes the tick away; or all of them; or deletes one, for everyone, unless its writer has
    // changed it since the user saw it so. It is so here at once, and where the server can't be told now, it is once it can.
    void setDone (const Name&, bool isDone);
    void setAllDone();
    void remove (const Note& seen);

    // The one that the user reads, which the song and the list of them both show; it goes with its note.
    const Note* getChosen() const noexcept { return find (chosen); }
    void choose (const Name&); // none: a name of nothing

    // The one after a bar that isn't dealt with, or before it, in the song's order, and round from its other end; from the one
    // chosen where that is just there, as several can be at the same moment. nullptr where there is no other.
    const Note* findNext (double bar, bool forward) const noexcept;

    // Whether Phazite is the program in front, as its window sees it.
    void setInFront (bool);

private:
    // What the user did with a note: `wanted` is the note as they saw it, but for the tick they gave it or took.
    struct Change
    {
        int number = 0; // which none after it has
        ListenerNote wanted {};
        bool removes = false;
        bool isRefused = false; // the server won't have it from this copy of Phazite: so it stays here alone

        bool operator== (const Change&) const = default;
    };

    // A link as this computer keeps it: what the server said last, and the changes it doesn't know.
    struct Kept
    {
        juce::String id {};
        juce::Time ends {};
        juce::String tag {}; // what the server calls its notes as they were then (SharingServer::getNotes())
        std::vector<ListenerNote> notes {};
        std::vector<Change> changes {};
        bool hasGone = false; // it ended, or was taken down: the server said so

        // Whether to ask about it no more: also by this computer's clock, which may be wrong, so its changes wait on.
        bool isOver() const { return hasGone || ends <= juce::Time::getCurrentTime(); }
        bool isWaiting() const noexcept; // for the server to hear of a change

        bool operator== (const Kept&) const = default;
    };

    struct Look;

    Sharing& sharing;
    SongLinks& songLinks;
    const Options options;
    std::vector<Kept> links;
    std::vector<Note> notes; // what there is of all of them, with the changes
    Name chosen {};
    std::shared_ptr<Look> looking;               // the one under way, which alone is listened to
    bool wantsAll = false, wantsChanges = false; // what to look for once that is over
    juce::uint32 lastLook = 0;                   // when a look at all of them began
    bool hasLooked = false, isInFront = false, looksByItself = true;
    juce::String problem;
    int numChanges = 0;
    BackgroundJobs jobs { "Phazite listener notes", 1, juce::Thread::Priority::background }; // not user text: a thread's name

    juce::File getKeptFile (const juce::String& link) const;
    Kept read (const SharedLink&);
    void write (const Kept&) const;
    void putTogether();                                         // the notes, from what is kept, and tells of it
    void change (std::vector<std::pair<juce::String, Change>>); // each with its link
    void start (bool all);                                      // with all of them, or those alone whose changes wait
    void dropLook();
    void take (Look&);
    void changeListenerCallback (juce::ChangeBroadcaster*) override; // the song's links
    void timerCallback() override;
    void setTimer();
    void lookIfItIsTime();

    // Asks how a link's notes are, and tells of what was changed: on the jobs' thread. Why it couldn't, or nothing.
    static juce::String ask (SharingServer&, Kept&);

    static void addTo (std::vector<Change>&, const Change&); // in the place of one before of the same note
    static void apply (const Change&, std::vector<ListenerNote>& to);
    static void settle (Kept&); // one that has gone, whose changes nobody is left to hear of

    JUCE_DECLARE_WEAK_REFERENCEABLE (ListenerNotes)
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ListenerNotes)
};
} // namespace phazite
