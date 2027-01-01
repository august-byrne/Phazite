// SPDX-License-Identifier: AGPL-3.0-or-later
// The songs shared from this copy of Phazite by links that anyone can listen to (docs/design/sharing.md): a mix of a song sent
// to the sharing server once the Export window has made its sound, on a new link or on the one the song has, and the list of
// them that the Shared Songs window shows, with how many there can be and when each ends. What the server is asked is
// SharingServer.h's, on a thread of its own here, one thing after another, and nothing before the user shares a first song.
// Whose a song is, the server knows by this copy's key, made with that first one and kept in a file of its own: without it
// nobody can take the songs down. A mix that nobody is to hear, as its user stopped it or was told that it didn't get there,
// is remembered in a file too until the server has taken it down. Message thread.
#pragma once

#include "model/base/BackgroundJobs.h"
#include "player/project/SharedSong.h"
#include "services/SharingServer.h"

#include <juce_events/juce_events.h>

#include <functional>
#include <memory>
#include <optional>
#include <vector>

namespace phazite
{
class Sharing : public juce::ChangeBroadcaster,
                private juce::Timer
{
public:
    // Phazite's own server's address (SharingServer::isAddress()), none until it is online; or that of another, to try one on
    // this computer, which the environment variable PHAZITE_SHARE_SERVER names as Phazite starts.
    static juce::String getServerAddress();

    // "Shared Songs" among Phazite's own data on this computer: the system's temporary folder is everyone's on Linux.
    static juce::File getDefaultSoundsFolder();

    struct Options
    {
        juce::String server = getServerAddress(); // none: nothing is shared
        juce::File keyFile {};                    // where the key is kept; none: in memory, for tests
        juce::File soundsFolder = getDefaultSoundsFolder();
        int waitBetween = 2000;             // SharingServer::waitBetween
        int waitAtEnd = 3000;               // for a song being taken down as this goes, in milliseconds
        int tryAgainEvery = 10 * 60 * 1000; // to take down what couldn't be, in milliseconds
    };

    // What an earlier Phazite couldn't take down is, where there is any: nothing else is asked before the user does. And what
    // one that ended as it was sharing left on the disk goes.
    explicit Sharing (Options);

    // What is under way is cancelled, and waited for; a song being taken down still is, unless that takes too long.
    ~Sharing() override;

    // Whether there is a server: without one nothing in the window speaks of sharing. And why no song can be shared now, on a
    // new link or on one that is there, or nothing where one can: as many links are there as can be at a time, nothing here
    // reaches the web (a Linux without libcurl), or the key couldn't be read as the songs were asked for last.
    bool hasServer() const noexcept;
    const juce::String& getServer() const noexcept { return options.server; } // its address
    juce::String getProblem (bool onNewLink) const;

    //==============================================================================
    // The songs shared, as the server said last (with a mix sent since, and less one taken back), or none until it did; asked
    // for anew, and why it couldn't say. A change message follows every change of these. Before the first song is shared there
    // are none, and nobody is asked.
    void askForLinks();
    bool isAsking() const noexcept { return listing != nullptr; }
    const std::optional<SharedLinks>& getLinks() const noexcept { return links; }
    const juce::String& getLinksProblem() const noexcept { return linksProblem; }

    // Takes one down, with its mixes and its notes, then asks for the list; why it couldn't is the list's problem then.
    void stopSharing (const juce::String& id);

    // Takes a mix down that was just sent (what send() told of), as its user stopped that while it got there: like one
    // cancelled before. Its link goes with it only where it has no other.
    void takeBack (const SharedLink& sent);

    // Whether a mix that nobody is to hear is still to be taken down.
    bool hasLeftovers() const;

    //==============================================================================
    // A song being sent, while this lives: deleting it first cancels that, and nothing is said of it then.
    class Sending
    {
    public:
        ~Sending();
        double getProgress() const; // how much of its sound has gone, its stems' too, from 0 to 1

    private:
        friend class Sharing;
        struct Work;
        Sending (Sharing&, std::shared_ptr<Work>);
        const juce::WeakReference<Sharing> sharing;
        const std::shared_ptr<Work> work;

        JUCE_DECLARE_NON_COPYABLE (Sending)
    };

    // Sends a mix of a song with its sound (files made where makeSoundFile() says, which go once they were sent or not) to a
    // link, by its ID, or to a new one where that is empty, and says what came of it: the link with this mix alone, or why it
    // isn't there. One whose sound didn't get there, or was cancelled, is taken down again: at once, or where the server can't
    // be asked then, as soon as it can, also in the next run of Phazite.
    using OnSent = std::function<void (const juce::Result&, const SharedLink&)>;
    std::unique_ptr<Sending> send (const SharedSong&, const SharedFiles&, const juce::String& onLink, OnSent);

    // Where the sound of a song to send can be made: a new file's place, in a folder that nobody else on this computer can
    // open, beside which its stems' file goes, and what is played of them until then. What an earlier Phazite left there goes.
    juce::File makeSoundFile() const;

    // One to ask the server with on another thread, about the notes on the songs' links (ListenerNotes.h); or none, and why:
    // nothing here reaches the web, or this copy's key can't be read.
    std::shared_ptr<SharingServer> makeServerToAsk (juce::String& problem);

    // Where this computer keeps what it knows of each song's links (SongLinks.h): a folder in that one.
    juce::File getLinksFolder() const { return options.soundsFolder.getChildFile ("Links"); } // not user text: a folder's name

private:
    struct Listing;
    class Leftovers;

    // What may be under way, which ends as this goes: at once, or, where it takes songs down, once it had its time.
    struct Asked
    {
        std::weak_ptr<SharingServer> server;
        bool takesDown = false;
    };

    const Options options;
    juce::String ownKey; // once it was read or made
    std::optional<SharedLinks> links;
    juce::String linksProblem, keyProblem;
    std::shared_ptr<Listing> listing; // the list asked for last, which alone is listened to
    std::vector<Asked> asked;
    const std::unique_ptr<Leftovers> leftovers;
    BackgroundJobs jobs { "Phazite sharing", 1, juce::Thread::Priority::background }; // not user text: a thread's name

    juce::Result findKey (bool makeOne);
    std::shared_ptr<SharingServer> makeServer (bool takesDown = false);
    void dropListing();
    void list (const juce::String& toStop);
    void takeLinks (const Listing&);
    void sendingEnded (const std::weak_ptr<Sending::Work>&);
    void takeDownLeftovers();
    void deleteOldSounds() const;
    void timerCallback() override; // while there are leftovers

    JUCE_DECLARE_WEAK_REFERENCEABLE (Sharing)
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (Sharing)
};
} // namespace phazite
