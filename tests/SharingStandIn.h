// SPDX-License-Identifier: AGPL-3.0-or-later
// A stand-in for the sharing server (services/SharingServer.h) at a free port of this computer, for the tests of what Phazite
// sends it (SharingTests.cpp) and of the windows on it (SharingWindowsTests.cpp): it keeps each request, makes links and puts
// mixes on them, lists them, takes them down and tells of their notes as the real one does, and refuses what the test says.
// The server itself has its tests where its code is, in the website's repository.
#pragma once

#include "ChatServer.h"
#include "TestHelpers.h"
#include "services/Download.h"

#include <juce_core/juce_core.h>

#include <algorithm>
#include <atomic>
#include <cstddef>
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
        bool takesItFirst = false; // the request does what it asks for all the same, as where an answer gets lost
        bool holds = false;        // its answer's end waits for server.release(), or for Phazite to give up
    };

    // What a listener wrote, about a mix of the link.
    struct Note
    {
        juce::String id {};
        int mix = 1;
        double at = 0.0, bar = 1.0;
        juce::String text {}, name {};
        bool isDone = false;
        juce::String version { "Mix" };
        std::int64_t made = firstDay;
    };

    // The refusals still to come, which a test may set while a request is on its way.
    class Refusals
    {
    public:
        Refusals& operator= (std::vector<Refusal> given)
        {
            const std::lock_guard held (lock);
            list = std::move (given);
            return *this;
        }

        void push_back (Refusal refusal)
        {
            const std::lock_guard held (lock);
            list.push_back (std::move (refusal));
        }

        void clear() { *this = std::vector<Refusal> {}; }

        // The one for a request, which then has one time less to go, or none.
        std::optional<Refusal> take (const ChatServer::Request& request)
        {
            const std::lock_guard held (lock);

            for (auto& refusal : list)
            {
                if (refusal.times > 0 && request.method == refusal.method && request.path.endsWith (refusal.pathEnd))
                {
                    --refusal.times;
                    return refusal;
                }
            }

            return std::nullopt;
        }

    private:
        std::mutex lock;
        std::vector<Refusal> list;
    };

    Refusals refusals;
    std::atomic<std::int64_t> now { firstDay }; // when a song is shared
    std::atomic<bool> holdsSound { false };     // a sound that came gets its answer whole, whose end waits for server.release()

    // Where a new mix says that its sound goes, after its link's path; % is its number. Set before anything is asked.
    juce::String soundPath { "/mixes/%/sound" };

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

    // The mixes of a link, by their versions, the newest first; one without its sound in brackets.
    juce::StringArray getMixes (const juce::String& id) const
    {
        const std::lock_guard held (lock);
        juce::StringArray mixes;

        if (const auto link = links.find (id); link != links.end())
            for (const auto& mix : link->second.mixes)
                mixes.add (mix.isReady ? mix.version : "(" + mix.version + ")");

        return mixes;
    }

    // What it answers in place of the list from now on, or none: the list.
    void answerListWith (std::optional<ChatServer::Answer> given)
    {
        const std::lock_guard held (lock);
        listAnswer = std::move (given);
    }

    // A song shared so many days after now (or before), with so many notes.
    void add (const juce::String& id, const juce::String& title, double day, int notes, bool isReady = true)
    {
        const std::lock_guard held (lock);
        Link link;
        addMixTo (link, title, "Mix", now + (std::int64_t) (day * (double) (month / 30))).isReady = isReady;

        for (int i = 1; i <= notes; ++i)
            link.notes.push_back (
                { .id = "note-" + juce::String (i), .at = (double) i, .bar = (double) i, .text = "Note " + juce::String (i) });

        links[id] = std::move (link);
    }

    // One more mix of a song that is there, shared so many days after now.
    void addMix (const juce::String& id, const juce::String& version, double day, bool isReady = true)
    {
        const std::lock_guard held (lock);
        auto& link = links.at (id);
        addMixTo (link, link.mixes.front().title, version, now + (std::int64_t) (day * (double) (month / 30))).isReady = isReady;
    }

    // What the listeners of a link wrote, in the song's order, and what it is changed to.
    std::vector<Note> getNotes (const juce::String& id) const
    {
        const std::lock_guard held (lock);
        const auto link = links.find (id);
        return link != links.end() ? link->second.notes : std::vector<Note>();
    }

    void setNotes (const juce::String& id, std::vector<Note> notes)
    {
        const std::lock_guard held (lock);
        auto& link = links.at (id);
        link.notes = std::move (notes);
        ++link.changes;
    }

private:
    struct Mix
    {
        int number = 1;
        juce::String title {}, version {};
        std::int64_t made = firstDay;
        bool isReady = false;
    };

    struct Link
    {
        std::vector<Mix> mixes {}; // the newest first
        int last = 0;              // the newest one's number
        std::vector<Note> notes {};
        int changes = 0;
    };

    static constexpr int mostMixes = 5;

    mutable std::mutex lock; // guards what follows
    std::optional<ChatServer::Answer> listAnswer;
    std::map<juce::String, Link> links;
    int numMade = 0;

    static Mix& addMixTo (Link& link, const juce::String& title, const juce::String& version, std::int64_t made)
    {
        return *link.mixes.insert (link.mixes.begin(), Mix { ++link.last, title, version, made });
    }

    ChatServer::Answer say (int status, const CommandValue& value, const juce::String& headers = {}) const
    {
        return { .status = status, .pieces = { phazite::writeJson (value) }, .headers = "Content-Type: application/json\r\n" + headers };
    }

    ChatServer::Answer refuse (int status, const juce::String& error) const
    {
        return say (status, makeRecordOf ({ { "error", error }, { "message", "For programs." } }));
    }

    // Its end is that of the newest mix that is heard, or of the one that waits where none is.
    static std::int64_t getEnd (const Link& link)
    {
        const auto heard = std::ranges::find_if (link.mixes, &Mix::isReady);
        return (heard != link.mixes.end() ? heard->made : link.mixes.front().made) + month;
    }

    CommandValue describe (const juce::String& id, std::int64_t ends) const
    {
        return makeRecordOf ({ { "id", id }, { "page", getAddress() + "/s/" + id }, { "ends", ends } });
    }

    static CommandValue describeMix (const Mix& mix)
    {
        return makeRecordOf ({ { "number", mix.number },
                               { "title", mix.title },
                               { "version", mix.version },
                               { "made", mix.made },
                               { "ends", mix.made + month } });
    }

    CommandValue describe (const juce::String& id, const Link& link) const
    {
        auto described = describe (id, getEnd (link)), mixes = CommandValue::makeList();
        described.set ("notes", (int) link.notes.size());
        described.set ("openNotes", (int) std::ranges::count (link.notes, false, &Note::isDone));

        for (const auto& mix : link.mixes)
        {
            auto one = describeMix (mix);
            one.set ("bytes", 1000);
            one.set ("isReady", mix.isReady);
            mixes.add (std::move (one));
        }

        described.set ("mixes", std::move (mixes));
        return described;
    }

    static CommandValue describe (const Note& note)
    {
        return makeRecordOf ({ { "id", note.id },
                               { "mix", note.mix },
                               { "version", note.version },
                               { "at", note.at },
                               { "bar", note.bar },
                               { "text", note.text },
                               { "name", note.name },
                               { "made", note.made },
                               { "isDone", note.isDone },
                               { "isMine", false } });
    }

    ChatServer::Answer answer (const ChatServer::Request& request)
    {
        const std::lock_guard held (lock);

        const auto refusal = refusals.take (request);

        if (! refusal)
            return act (request);

        if (refusal->takesItFirst)
            act (request);

        auto refused = refuse (refusal->status, refusal->error);
        refused.holds = refusal->holds;
        return refused;
    }

    // A mix that another takes the place of while it waits for its sound goes.
    ChatServer::Answer addMixOf (const ChatServer::Request& request, const juce::String& id)
    {
        const auto song = request.readBody();
        auto& link = links[id];
        std::erase_if (link.mixes, [] (const Mix& mix) { return ! mix.isReady; });
        const juce::String title (song.find ("title")->asText().value_or ("")),
            version (song.find ("version")->find ("name")->asText().value_or (""));
        const auto number = addMixTo (link, title, version, now).number;
        const auto place = getAddress() + linksPath + "/" + id + soundPath.replace ("%", juce::String (number));
        auto described = describe (id, now + month);
        described.set ("mix", number);
        described.set ("upload", makeRecordOf ({ { "method", "PUT" }, { "url", place } }));
        return say (201, described);
    }

    ChatServer::Answer list() const
    {
        auto listed = CommandValue::makeList();

        // The one with the newest mix first.
        std::vector<std::pair<juce::String, Link>> newest (links.begin(), links.end());
        std::ranges::stable_sort (newest, std::ranges::greater(), [] (const auto& each) { return each.second.mixes.front().made; });

        for (const auto& [id, link] : newest)
            listed.add (describe (id, link));

        return listAnswer.value_or (say (200, makeRecordOf ({ { "most", 25 }, { "mostMixes", mostMixes }, { "links", listed } })));
    }

    // The sound of the mix that waits for it is here, and the oldest makes room for it.
    ChatServer::Answer takeSound (const juce::String& id, Link& link)
    {
        for (auto& mix : link.mixes)
            mix.isReady = true;

        link.mixes.resize (std::min (link.mixes.size(), (std::size_t) mostMixes));
        ++link.changes;
        auto described = describe (id, getEnd (link));
        described.set ("mix", link.mixes.front().number);
        auto answered = say (200, described);
        answered.holds = holdsSound;
        return answered;
    }

    ChatServer::Answer tellNotes (const ChatServer::Request& request, const Link& link) const
    {
        const auto tag = "\"" + juce::String (link.changes) + "\"";
        const auto headers = "ETag: " + tag + "\r\n";

        if (request.getHeader ("If-None-Match") == tag)
            return { .status = 304, .headers = headers };

        auto notes = CommandValue::makeList(), mixes = CommandValue::makeList();

        for (const auto& note : link.notes)
            notes.add (describe (note));

        for (const auto& mix : link.mixes)
            if (mix.isReady)
                mixes.add (describeMix (mix));

        return say (200, makeRecordOf ({ { "notes", notes }, { "mixes", mixes } }), headers);
    }

    ChatServer::Answer changeNote (const ChatServer::Request& request, Link& link, const juce::String& path)
    {
        const auto id = path.upToFirstOccurrenceOf ("/", false, false);
        const auto note = std::ranges::find (link.notes, id, &Note::id);
        const auto isThere = note != link.notes.end();

        if (path.endsWith ("/done"))
        {
            if (! isThere)
                return refuse (404, "not_found");

            const auto isDone = request.method == "PUT";
            link.changes += note->isDone != isDone ? 1 : 0;
            note->isDone = isDone;
            return say (200, makeRecordOf ({ { "note", describe (*note) } }));
        }

        if (isThere)
        {
            link.notes.erase (note);
            ++link.changes;
        }

        return { .status = 204 };
    }

    ChatServer::Answer act (const ChatServer::Request& request)
    {
        if (request.path == linksPath)
            return request.method == "POST" ? addMixOf (request, "link-" + juce::String (++numMade)) : list();

        const auto place = request.path.fromFirstOccurrenceOf (juce::String (linksPath) + "/", false, false);
        const auto id = place.upToFirstOccurrenceOf ("/", false, false), rest = place.fromFirstOccurrenceOf ("/", false, false);
        const auto link = links.find (id);

        if (link == links.end())
            return refuse (404, "not_found");

        if (rest == "mixes" && request.method == "POST")
            return addMixOf (request, id);

        if (rest == "notes")
            return tellNotes (request, link->second);

        if (rest.startsWith ("notes/"))
            return changeNote (request, link->second, rest.fromFirstOccurrenceOf ("/", false, false));

        if (request.method == "PUT")
            return takeSound (id, link->second);

        if (request.method == "DELETE")
        {
            const auto number = rest.fromLastOccurrenceOf ("/", false, false).getIntValue(); // 0: the whole link

            if (std::erase_if (link->second.mixes, [number] (const Mix& mix) { return number == 0 || mix.number == number; }) == 0)
                return refuse (404, "not_found");

            if (link->second.mixes.empty())
                links.erase (link);

            return { .status = 204 };
        }

        return say (200, describe (id, link->second));
    }

public:
    // The last of all, so that its thread, which reads the rest, has ended before that goes.
    ChatServer server { [this] (const ChatServer::Request& request) { return answer (request); } };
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
