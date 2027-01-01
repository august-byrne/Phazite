// SPDX-License-Identifier: AGPL-3.0-or-later
// What listeners wrote about the open project's song on the links it was shared on (services/SongLinks.h;
// docs/design/sharing.md), for the song to show at the bars they are about; which of it was dealt with: ticked off here, which
// the listeners see too; and the replies to it, the user's own and others'. Asked for as a project opens that has such links,
// and from then on as soon as any of it changes, which the server tells of by itself while Phazite listens; of a link that it
// doesn't tell of, as Phazite comes back to the front and now and then while it is there. All that unless the user turned it
// off; and when the user asks. For any other project nobody is asked anything. This computer keeps what it knows of them in a
// folder only the user's account can open, never in the project, as they are other people's names and words: so they show
// without the web too, and still do once a link has ended. Message thread.
#pragma once

#include "model/base/BackgroundJobs.h"
#include "services/SharingServer.h"

#include <juce_events/juce_events.h>

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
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
    // In milliseconds, which the tests set: how often it looks for new notes while Phazite is in front, on links that the server
    // doesn't tell of; and how soon again at most as it comes back there, or where changes couldn't be sent. How soon it listens
    // again once the server has ended that, or 0 where it never listens; and at most where the server can't be reached, or
    // something on the way to it cuts that off, as it does where it was over so soon.
    struct Options
    {
        int lookEvery = 10 * 60 * 1000;
        int lookAgainAfter = 60 * 1000;
        int listenAgainAfter = 2000;
        int listenAgainAtMost = 5 * 60 * 1000;
        int cutOffBefore = 60 * 1000;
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
        bool isNew = false;   // it came, or something of someone else's in it did, since the user had it open or ticked it off

        // Whether it is there for the user to look at: also one that was dealt with, once someone else has replied to it.
        bool isOutstanding() const noexcept { return isNew || ! said.isDone; }

        bool operator== (const Note&) const = default;
    };

    // Whether the song was ever shared from this computer, so that there can be any. All there are, in the song's order; one
    // of them, or nullptr; and how many aren't dealt with. A change message follows every change of these and what follows.
    bool hasLinks() const noexcept { return ! links.empty(); }
    const std::vector<Note>& getAll() const noexcept { return notes; }
    const Note* find (const Name&) const noexcept;
    int getNumOpen() const noexcept;

    // Whether there is no such note on a link that the song still has: one that was there was deleted, and isn't another
    // project's.
    bool hasGone (const Name&) const noexcept;

    // Which version of the song a note's writer heard, by its ID, as far as this computer knows (SharedVersions.h), or nothing.
    juce::String findVersion (const Note&) const;

    // And which track the stem was that it is about: none for one about all of the song, or where this computer didn't send the
    // mix. It may be gone from the song since.
    TrackID findTrack (const Note&) const;

    // Whether it looks for new ones by itself; else only when asked to.
    void setLooksByItself (bool);

    // Looks for new ones now, where the song has a link that hasn't ended; whether it is at it; and why it couldn't the last
    // time, which the user need not hear of unless they asked.
    void look();
    bool canLook() const noexcept;
    bool isLooking() const noexcept { return looking != nullptr; }
    const juce::String& getProblem() const noexcept { return problem; }

    // What has come of others' since this was asked last, in the song's order, one for each note: that it is new, or says
    // something else now, or the reply that came last under it, by its ID. And how much ever came, which only grows.
    struct News
    {
        Name name {};
        juce::String reply {}; // none: the note itself
        bool operator== (const News&) const = default;
    };

    std::vector<News> takeNews();
    int getNumNews() const noexcept { return numNews; }

    // Ticks one off as dealt with, or takes the tick away; or all of them; or deletes one, for everyone, unless its writer has
    // changed it since the user saw it so. It is so here at once, and where the server can't be told now, it is once it can.
    void setDone (const Name&, bool isDone);
    void setAllDone();
    void remove (const Note& seen);

    // Writes a reply of the user's under one, as SharingServer::toNoteText() and toNoteName() make its words: a new one, whose
    // ID it says, or one of theirs that says something else now; not without a text, nor where the link has ended, as nobody
    // would read it (whyNotReply(): why, or nothing where one can be written). And deletes one for everyone, whoever wrote it,
    // unless they have changed it since the user saw it so. Here at once, too, and for the server as soon as it can be told:
    // how far one of the user's has got, by its ID, refused for good where the server has no room for it, say, or the link has
    // ended meanwhile, and why. Told of each that nobody will read, with why: one that is refused, which stays here, and one
    // whose note went before it got there, which goes with that.
    juce::String reply (const Name&, const juce::String& text, const juce::String& by, const juce::String& change = {});
    juce::String whyNotReply (const Name&) const;
    void removeReply (const Name&, const ListenerReply& seen);

    enum class Sent
    {
        yes,
        notYet,
        refused
    };

    Sent getSent (const Name&, const juce::String& reply) const noexcept;
    juce::String getRefusal (const Name&, const juce::String& reply) const;
    std::function<void (const Name&, const ListenerReply&, const juce::String& why)> onReplyUnread;

    // The one that the user reads, which the song and the list of them both show; it goes with its note.
    const Note* getChosen() const noexcept { return find (chosen); }
    void choose (const Name&); // none: a name of nothing

    // The one after a bar that is still to look at, or before it, in the song's order, and round from its other end; from the one
    // chosen where that is just there, as several can be at the same moment. nullptr where there is no other.
    const Note* findNext (double bar, bool forward) const noexcept;

    // Whether Phazite is the program in front, as its window sees it.
    void setInFront (bool);

private:
    // What the user did with a note: `wanted` is the note as they saw it, without its replies, but for the tick they gave it or
    // took. Or, where there is a reply, what they did with that: whatever became of the note's words meanwhile.
    struct Change
    {
        int number = 0; // which none after it has
        ListenerNote wanted {};
        std::optional<ListenerReply> reply {};
        bool removes = false;
        bool isRefused = false; // the server won't have it from this copy of Phazite: so it stays here alone,
        juce::String why {};    // for this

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
        juce::StringArray unseen {}; // the notes that are new (Note::isNew), by their IDs
        bool hasGone = false;        // it ended, or was taken down: the server said so

        // Whether it has ended: the server said so, or this computer's clock does, which may be wrong. And whether to ask about
        // it: not then, so that its changes wait on; but all the same where a reply of the user's waits, as they are to hear
        // whether anybody will read it, until the server has said that it has gone.
        bool hasEnded() const { return hasGone || ends <= juce::Time::getCurrentTime(); }
        bool isToAsk() const;
        bool isWaiting() const noexcept; // for the server to hear of a change

        bool operator== (const Kept&) const = default;
    };

    struct Look;
    struct Listening;

    // Which links to ask about: those whose changes wait, or that the server told of; or those too that it doesn't tell of by
    // itself; or all.
    enum class Which
    {
        changed,
        untold,
        all
    };

    Sharing& sharing;
    SongLinks& songLinks;
    const Options options;
    std::vector<Kept> links;
    std::vector<Note> notes; // what there is of all of them, with the changes
    Name chosen {};
    std::vector<News> news; // since takeNews()
    int numNews = 0;
    std::shared_ptr<Look> looking; // the one under way, which alone is listened to
    std::optional<Which> wanted;   // what to look for once that is over
    juce::uint32 lastLook = 0;     // when a look at more than the changed ones began
    bool hasLooked = false, isInFront = false, looksByItself = true;
    juce::String problem;
    int numChanges = 0;
    std::shared_ptr<Listening> listening;      // while it listens, or tries to
    std::map<juce::String, std::int64_t> told; // and how often each link had changed as the server told of it last
    BackgroundJobs jobs { "Phazite listener notes", 1, juce::Thread::Priority::background };   // not user text: a thread's name
    BackgroundJobs listenJobs { "Phazite live notes", 1, juce::Thread::Priority::background }; // not user text: a thread's name

    juce::File getKeptFile (const juce::String& link) const;
    Kept read (const SharedLink&);
    void write (const Kept&) const;
    void putTogether();                                         // the notes, from what is kept, and tells of it
    void change (std::vector<std::pair<juce::String, Change>>); // each with its link
    bool see (const Name&);                                     // that one isn't new any more; whether it was
    void start (Which);
    void dropLook();
    void take (Look&);
    void addNews (News);
    void setListening();                                    // to the links that there are, where it should
    void hear (const std::optional<SharingServer::Heard>&); // or that nothing is heard now
    bool isBehind (const Kept&) const;                      // what is known of a link, behind what the server told of it
    bool isToldOf (const Kept& link) const { return told.contains (link.id); }
    const Change* findReplyWaiting (const Name&, const juce::String& reply) const noexcept; // or refused; nullptr where it got there
    void changeListenerCallback (juce::ChangeBroadcaster*) override;                        // the song's links
    void timerCallback() override;
    void setTimer();
    void lookIfItIsTime();

    // Asks how a link's notes are, and tells of what was changed: on the jobs' thread. Why it couldn't, or nothing; and in `lost`
    // the replies whose notes have gone, each with its link.
    static juce::String ask (SharingServer&, Kept&, std::vector<std::pair<juce::String, Change>>& lost);

    // Listens until it is cancelled, or the server won't have it: on a thread of its own.
    static void listen (const std::shared_ptr<Listening>&, const juce::WeakReference<ListenerNotes>&, Options);

    static void addTo (std::vector<Change>&, const Change&); // in the place of one before of the same note, or the same reply
    static void apply (const Change&, std::vector<ListenerNote>& to);
    static void settle (Kept&); // one that has gone, whose changes nobody is left to hear of

    JUCE_DECLARE_WEAK_REFERENCEABLE (ListenerNotes)
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ListenerNotes)
};
} // namespace phazite
