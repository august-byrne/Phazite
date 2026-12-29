// SPDX-License-Identifier: AGPL-3.0-or-later
// What Phazite asks the sharing server, whose code is the website's (its repository's server/README.md, "What a program asks
// for", says how each is asked and answered): a link made for a song and the song's sound sent to it, the links this copy of
// Phazite has, and one taken down. With each goes the copy's key, which says whose a link is. Over the system's own HTTPS
// (WebStream.h), following no redirect. Each blocks its caller's thread and starts none; another thread may cancel it.
#pragma once

#include "player/project/SharedSong.h"
#include "services/WebStream.h"

#include <juce_core/juce_core.h>

#include <atomic>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace phazite
{
// A song being shared, as the server says it.
struct SharedLink
{
    juce::String id {}, page {}; // its page's address, which whoever has it can open
    juce::String title {}, version {};
    juce::Time made {}, ends {};
    std::optional<int> notes {}; // how many listeners left; none while the server can't say
    bool isReady = true;         // false while its sound hasn't arrived
};

struct SharedLinks
{
    int most = 0;                     // how many songs can be shared at a time
    std::vector<SharedLink> links {}; // the newest first
};

class SharingServer
{
public:
    // Its address (isAddress()) and this copy's key.
    SharingServer (juce::String serverAddress, juce::String ownKey);

    // Makes a link for a song and sends its sound there, telling from 0 to 1 how much of it has gone; one whose answer got
    // lost is sent again, unless the server has it. If that fails or is cancelled, `made` still names a link that was made
    // before: it takes a place until it is taken down, or for an hour.
    juce::Result share (const SharedSong&, const juce::File& sound, const std::function<void (double)>& onProgress, SharedLink& made);

    // The links there are; and one taken down, with its sound and its notes, which is done too if there is no such link.
    juce::Result getLinks (SharedLinks&);
    juce::Result stopSharing (const juce::String& id);

    // Ends the request under way, and every one after: any thread.
    void cancel();
    bool isCancelled() const noexcept { return cancelled.load(); }

    // Whether a text is an address a server can have: HTTPS and a name, or on this computer plain HTTP, and no more.
    static bool isAddress (const juce::String&);

    // How long the connection may take, and each wait for more to go or come, in milliseconds; and how long it waits before
    // it asks how a sound arrived that got no answer, which the tests shorten.
    static constexpr int timeout = 30000;
    int waitBetween = 2000;

    //==============================================================================
    // What is said of a song as its link is made, and what the server answers, read: a link or a list of them, or none where
    // it isn't one of this address, as anything may answer there. And where a link just made says that its sound goes, which
    // is the server's to choose; nothing where that is another server's, as the key goes there too.
    static std::string writeSong (const SharedSong&, juce::Time today, juce::int64 soundBytes, const juce::String& soundHash);
    static std::optional<SharedLink> readLink (std::string_view json, const juce::String& serverAddress);
    static std::optional<SharedLinks> readLinks (std::string_view json, const juce::String& serverAddress);
    static juce::String readSoundAddress (std::string_view json, const juce::String& serverAddress);

private:
    struct Request;
    struct Answer;

    const juce::String address, key;
    juce::CriticalSection lock;
    WebStream* stream = nullptr; // while it asks; set and used under lock
    std::atomic<bool> cancelled { false };

    juce::String getLinkAddress (const juce::String& id = {}) const;
    Answer ask (const Request&);
    juce::Result refuse (const Answer&) const;
    juce::Result sendSound (const juce::String& id, const juce::String& place, juce::MemoryBlock sound,
                            const std::function<void (double)>& onProgress);
    void waitToAskAgain() const;

    JUCE_DECLARE_NON_COPYABLE (SharingServer)
};
} // namespace phazite
