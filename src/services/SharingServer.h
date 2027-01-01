// SPDX-License-Identifier: AGPL-3.0-or-later
// What Phazite asks the sharing server, whose code is the website's (its repository's server/README.md, "What a program
// asks for", says how each is asked and answered): a mix of a song put on a link, a new one or one that is there, and its
// sound sent there, with its stems or without; the links this copy of Phazite has, and one taken down, or a mix of it; and
// what listeners wrote on one, replied to, ticked off or deleted, and heard of as it changes. With each but the reading of
// notes and the listening for them, which whoever has a link can, goes the copy's key, which says whose a link is. And
// what goes there without it, as its user agreed: how Phazite is used, and where it stopped.
// Over the system's own HTTPS (WebStream.h), following no redirect. Each blocks its caller's thread and starts none;
// another thread may cancel it.
#pragma once

#include "player/project/SharedSong.h"
#include "services/WebStream.h"

#include <juce_core/juce_core.h>

#include <atomic>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace phazite
{
class CommandValue;

// One mix of a song on a link.
struct SharedMix
{
    int number = 0; // its own on its link, from 1: a newer one has a higher
    juce::String title {}, version {};
    juce::Time made {}, ends {};
    int stems = 0;       // how many its listeners can switch on and off: only the newest that is heard has any
    bool isReady = true; // false while its sound hasn't arrived

    bool operator== (const SharedMix&) const = default;
};

// A song being shared, as the server says it.
struct SharedLink
{
    juce::String id {}, page {};               // its page's address, which whoever has it can open
    juce::Time ends {};                        // with the last of its mixes
    std::optional<int> notes {}, openNotes {}; // how many listeners left, and of those not ticked off; none while it can't say
    std::vector<SharedMix> mixes {};           // the newest first; one at least, as the server says it

    // The mix that listeners hear first, or nullptr while the sound of none is there; how many they can hear; and the one with
    // a number, or nullptr.
    const SharedMix* findHeard() const noexcept;
    int getNumHeard() const noexcept;
    const SharedMix* findMix (int number) const noexcept;

    // What it is called: as the mix heard first, or the newest where none is heard.
    juce::String getTitle() const;

    bool operator== (const SharedLink&) const = default;
};

struct SharedLinks
{
    int most = 0;                     // how many songs can be shared at a time,
    int mostMixes = 0;                // and how many mixes of one are heard: the oldest goes for one more. 0: not said
    std::vector<SharedLink> links {}; // the one with the newest mix first

    // With a mix that was just sent, as the server says them from then on: its link, of which share() told that mix alone, is
    // the first, with the mixes and the notes known of it before, less the oldest where that is one too many.
    void addMix (const SharedLink& sent);

    bool operator== (const SharedLinks&) const = default;
};

// What is sent of a mix's sound: the file with the song, and the one with its stems (player/project/internal/SharedStems.h),
// which goes along where SharedSong::stems names any.
struct SharedFiles
{
    juce::File song {}, stems {};
};

// What the server is told of a file before it comes.
struct SentFile
{
    juce::int64 bytes = 0;
    juce::String hash {}; // their SHA-256
};

// What someone wrote under a listener's note: the song's maker, or whoever else has the link.
struct ListenerReply
{
    juce::String id {};   // its own under its note
    juce::String text {}; // one line or several
    juce::String name {}; // whoever wrote it, if they said
    juce::Time made {};
    bool isFromOwner = false; // the song's maker did, with this copy's key

    bool operator== (const ListenerReply&) const = default;
};

// What a listener wrote about a song on its link.
struct ListenerNote
{
    juce::String id {};      // its own on its link
    int mix = 0;             // the mix it is about, by its number there,
    juce::String version {}; // and what that was called, which the note keeps once the mix has gone
    double seconds = 0.0;    // where in the mix,
    double bar = 1.0;        // and in its song: the bar, from 1, and how far into it
    juce::String stem {};    // the one of the mix's stems that it is about, by its name there, or nothing: about all of it
    juce::String text {};    // one line or several
    juce::String name {};    // whoever wrote it, if they said
    juce::Time made {};
    bool isDone = false;                   // the song's maker ticked it off
    std::vector<ListenerReply> replies {}; // the first written first

    bool operator== (const ListenerNote&) const;
};

class SharingServer
{
public:
    // Its address (isAddress()) and this copy's key.
    SharingServer (juce::String serverAddress, juce::String ownKey);

    // Puts a mix of a song on a link, by its ID, or on a new one where that is empty, and sends its sound there, telling from 0
    // to 1 how much of it has gone; a file whose answer got lost is sent again, unless the server has it. Listeners get the mix
    // once all of it is there. `made` is the link then, with that mix alone. If that fails or is cancelled, `made` still has a
    // mix that was made before: it takes a place until it is taken down, or for an hour.
    juce::Result share (const SharedSong&, const SharedFiles&, const juce::String& onLink, const std::function<void (double)>& onProgress,
                        SharedLink& made);

    // The links there are; and one taken down, with its mixes and its notes, or one mix of it, by its number, with which the
    // link goes if it was the last. That is done too if there is none such.
    juce::Result getLinks (SharedLinks&);
    juce::Result stopSharing (const juce::String& id, int mix = 0);

    // Takes a mix down that nobody is to hear. False while that is worth asking for again later: no answer came, or the server
    // had trouble of its own, or was asked too much; and not where it is done, or refused for good.
    bool removeMix (const juce::String& id, int mix);

    // What came of asking for one of these: it is done; the link, or the note, is there no more; the server won't have it from
    // this copy of Phazite, now or later; or it may work later. And why, but where it is done.
    struct Outcome
    {
        enum class Kind
        {
            done,
            gone,
            refused,
            later
        };

        Kind kind = Kind::later;
        juce::String problem {};
    };

    // All that listeners wrote on a link, in `notes`, and in `tag` what the server calls them as they are: asked with the tag of
    // before, both stay as they were where nothing has changed since. The key doesn't go along. Then one ticked off, or its tick
    // taken away; and one deleted with its replies, for everyone.
    Outcome getNotes (const juce::String& link, juce::String& tag, std::vector<ListenerNote>& notes);
    Outcome tickNote (const juce::String& link, const juce::String& note, bool isDone);
    Outcome removeNote (const juce::String& link, const juce::String& note);

    // A reply under a note, by an ID made here, with a text and a name as toNoteText() and toNoteName() make them: a new one, or
    // one of this copy's that says something else now; and one deleted, whoever wrote it, for everyone.
    Outcome putReply (const juce::String& link, const juce::String& note, const ListenerReply&);
    Outcome removeReply (const juce::String& link, const juce::String& note, const juce::String& reply);

    // What the server tells of a link that is listened to: how often its notes have changed, which is the number that their tag
    // begins with (countChanges()); or none, where it tells nothing of it: the link has ended, say, or too many listen to it.
    struct Heard
    {
        juce::String link {};
        std::optional<std::int64_t> changes {};

        bool operator== (const Heard&) const = default;
    };

    // Listens to links, no more than mostListened, for their notes to change: told of each as it begins, moments after a change,
    // and now and then in between, until the server ends it, as it does after some minutes, or nothing has come for a minute. The
    // key doesn't go along. Done where it heard of any.
    Outcome listen (const juce::StringArray& links, const std::function<void (const Heard&)>& tell);
    static constexpr int mostListened = 10;

    // What the user agreed to send: what was counted in a day (UsageNumbers.h), and a crash report. It goes without the key, so
    // that nothing says whose it is.
    Outcome sendUsage (const juce::String& json);
    Outcome sendCrash (const juce::String& report);

    // Ends the request under way, and every one after: any thread.
    void cancel();
    bool isCancelled() const noexcept { return cancelled.load(); }

    // Whether a text is an address a server can have: HTTPS and a name, or on this computer plain HTTP, and no more.
    static bool isAddress (const juce::String&);

    // How long the connection may take, and each wait for more to go or come, in milliseconds; and how long it waits before
    // it asks how a sound arrived that got no answer, which the tests shorten.
    static constexpr int timeout = 30000, listenTimeout = 60000; // the latter where it listens
    int waitBetween = 2000;

    //==============================================================================
    // What is said of a song as it is put on a link, with what its file is, and that of its stems where it has any. And what the
    // server answers, read: a link or a list of them, or none where it isn't one of this address, as anything may answer there.
    static std::string writeSong (const SharedSong&, juce::Time today, const SentFile& sound, const SentFile& stems = {});
    static std::optional<SharedLink> readLink (std::string_view json, const juce::String& serverAddress);
    static std::optional<SharedLinks> readLinks (std::string_view json, const juce::String& serverAddress);

    // A list of links as the server says it, which readLinks() reads: for a file that keeps some (SongLinks.h).
    static CommandValue writeLinks (const SharedLinks&);

    // The notes that the server says a link has, or none where one of them can't be read; one of them, and a reply to one; and
    // each as the server says it: for a file that keeps them (ListenerNotes.h). Their words are strangers': each line is one
    // without what shows nothing or turns the text around it, but for what joins or parts the letters of a word or an emoji.
    static std::optional<std::vector<ListenerNote>> readNotes (const CommandValue&);
    static std::optional<ListenerNote> readNote (const CommandValue&);
    static std::optional<ListenerReply> readReply (const CommandValue&);
    static CommandValue writeNote (const ListenerNote&);
    static CommandValue writeReply (const ListenerReply&);

    // Words as those are read, which the server keeps as they are: a note's or a reply's text, line by line, and a name on one,
    // no longer than it takes them, which counts their letters as UTF-16 has them. Empty where nothing shows. And as much of a
    // text as so many of those letters hold.
    static constexpr int maxNoteText = 2000, maxNoteName = 60;
    static juce::String toNoteText (const juce::String&);
    static juce::String toNoteName (const juce::String&);
    static juce::String cutTo (const juce::String&, int mostLetters);

    // A line of what comes to one who listens, or nothing where it tells of no link; and the number that a tag begins with.
    static std::optional<Heard> readHeard (std::string_view line);
    static std::optional<std::int64_t> countChanges (const juce::String& tag);

    // A mix just made, whose sound is still to come: its link with it alone, and where its sound goes, and its stems', which is
    // the server's to choose; nothing where that is another server's, as the key goes there too, or where it says none.
    struct MadeMix
    {
        SharedLink link {};
        juce::String soundAddress {}, stemsAddress {};
    };

    static std::optional<MadeMix> readMade (std::string_view json, const juce::String& serverAddress);

private:
    struct Request;
    struct Answer;

    const juce::String address, key;
    juce::CriticalSection lock;
    WebStream* stream = nullptr; // while it asks; set and used under lock
    std::atomic<bool> cancelled { false };

    juce::String getLinkAddress (const juce::String& id = {}) const;
    Answer ask (const Request&);
    Answer askToStop (const juce::String& id, int mix); // 0: the whole link
    juce::Result refuse (const Answer&) const;
    Outcome tellOf (const Answer&) const;
    Outcome sendText (const juce::String& place, const juce::String& text, const juce::String& type);
    juce::Result sendFile (const MadeMix&, bool isStems, juce::MemoryBlock, const std::function<void (double)>& onProgress);
    void waitToAskAgain() const;

    JUCE_DECLARE_NON_COPYABLE (SharingServer)
};
} // namespace phazite
