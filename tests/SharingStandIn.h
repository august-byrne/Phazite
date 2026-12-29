// SPDX-License-Identifier: AGPL-3.0-or-later
// A stand-in for the sharing server (services/SharingServer.h) at a free port of this computer, for the tests of what Phazite
// sends it (SharingTests.cpp) and of the windows on it (SharingWindowsTests.cpp): it keeps each request, makes links, lists
// them and takes them down as the real one does, and refuses what the test says. The server itself has its tests where its
// code is, in the website's repository.
#pragma once

#include "ChatServer.h"
#include "TestHelpers.h"
#include "services/Download.h"

#include <juce_core/juce_core.h>

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <functional>
#include <map>
#include <mutex>
#include <optional>
#include <utility>
#include <vector>

namespace phazite::test
{
inline constexpr const char* linksPath = "/api/v1/links";
inline constexpr std::int64_t firstDay = 1'798'500'000'000, month = 30LL * 24 * 60 * 60 * 1000; // milliseconds

class SharingStandIn
{
public:
    // A request to refuse, by its method and the end of its path: how often from now on, with what.
    struct Refusal
    {
        juce::String method {}, pathEnd {};
        int status = 503;
        juce::String error {};
        int times = 1;
        bool takesSoundFirst = false; // as an answer that gets lost
        bool holds = false;           // its answer's end waits for server.release(), or for Phazite to give up
    };

    std::vector<Refusal> refusals;                // set before anything is asked, as what follows
    std::optional<ChatServer::Answer> listAnswer; // in place of the list
    std::int64_t now = firstDay;                  // when a song is shared
    juce::String soundPath { "/sound" };          // where a new link says that its sound goes, after its own path
    std::atomic<bool> holdsSound { false };       // a sound that came gets its answer whole, whose end waits for server.release()

    ChatServer server { [this] (const ChatServer::Request& request) { return answer (request); } };

    juce::String getAddress() const { return server.getAddress(); }

    std::vector<ChatServer::Request> getRequests (const juce::String& method, const juce::String& pathEnd = {}) const
    {
        std::vector<ChatServer::Request> found;

        for (const auto& request : server.getRequests())
            if (request.method == method && request.path.endsWith (pathEnd))
                found.push_back (request);

        return found;
    }

    juce::StringArray getSharedIDs() const
    {
        const std::lock_guard held (lock);
        juce::StringArray ids;

        for (const auto& [id, link] : links)
            ids.add (id);

        return ids;
    }

    // A song shared so many days after now (or before), with so many notes.
    void add (const juce::String& id, const juce::String& title, double day, int notes, bool isReady = true)
    {
        const std::lock_guard held (lock);
        links[id] = { title, "Mix", now + (std::int64_t) (day * (double) (month / 30)), notes, isReady };
    }

private:
    struct Link
    {
        juce::String title {}, version {};
        std::int64_t made = firstDay;
        int notes = 0;
        bool isReady = false;
    };

    mutable std::mutex lock; // guards what follows
    std::map<juce::String, Link> links;
    int numMade = 0;

    ChatServer::Answer say (int status, const CommandValue& value) const
    {
        return { .status = status, .pieces = { phazite::writeJson (value) }, .headers = "Content-Type: application/json\r\n" };
    }

    CommandValue describe (const juce::String& id, const Link& link) const
    {
        return makeRecordOf ({ { "id", id },
                               { "page", getAddress() + "/s/" + id },
                               { "ends", link.made + month },
                               { "title", link.title },
                               { "version", link.version },
                               { "bytes", 1000 },
                               { "made", link.made },
                               { "isReady", link.isReady },
                               { "notes", link.notes } });
    }

    ChatServer::Answer answer (const ChatServer::Request& request)
    {
        const std::lock_guard held (lock);
        const auto id =
            request.path.fromFirstOccurrenceOf (juce::String (linksPath) + "/", false, false).upToFirstOccurrenceOf ("/", false, false);
        const auto link = links.find (id);

        for (auto& refusal : refusals)
            if (refusal.times > 0 && request.method == refusal.method && request.path.endsWith (refusal.pathEnd))
            {
                --refusal.times;

                if (refusal.takesSoundFirst && link != links.end())
                    link->second.isReady = true;

                auto refused = say (refusal.status, makeRecordOf ({ { "error", refusal.error }, { "message", "For programs." } }));
                refused.holds = refusal.holds;
                return refused;
            }

        if (request.path == linksPath && request.method == "POST")
        {
            const auto song = request.readBody();
            const auto madeID = "link-" + juce::String (++numMade);
            auto& made = links[madeID];
            made.made = now;
            made.title = song.find ("title")->asText().value_or ("");
            made.version = song.find ("version")->find ("name")->asText().value_or ("");
            auto described = describe (madeID, made);
            described.set ("upload",
                           makeRecordOf ({ { "method", "PUT" }, { "url", getAddress() + linksPath + "/" + madeID + soundPath } }));
            return say (201, described);
        }

        if (request.path == linksPath)
        {
            auto listed = CommandValue::makeList();

            // The newest first.
            std::vector<std::pair<juce::String, Link>> newest (links.begin(), links.end());
            std::ranges::stable_sort (newest, std::ranges::greater(), [] (const auto& each) { return each.second.made; });

            for (const auto& [listedID, listedLink] : newest)
                listed.add (describe (listedID, listedLink));

            return listAnswer.value_or (say (200, makeRecordOf ({ { "most", 25 }, { "links", listed } })));
        }

        if (link == links.end())
            return say (404, makeRecordOf ({ { "error", "not_found" }, { "message", "For programs." } }));

        if (request.method == "DELETE")
        {
            links.erase (link);
            return { .status = 204 };
        }

        if (request.method == "PUT")
            link->second.isReady = true;

        auto answered = say (200, describe (id, link->second));
        answered.holds = request.method == "PUT" && holdsSound;
        return answered;
    }
};

// The web as this computer has it, whatever the test run says (TestMain.cpp: PHAZITE_TEST_NO_WEB), as long as this lives.
struct WithWeb
{
    WithWeb() { REQUIRE (Download::canUseWeb()); }
    ~WithWeb() { Download::setActingWithoutWeb (wasWithout); }

    const bool wasWithout = Download::setActingWithoutWeb (false);

    JUCE_DECLARE_NON_COPYABLE (WithWeb)
};
} // namespace phazite::test
